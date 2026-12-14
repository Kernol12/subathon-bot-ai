// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/patreon/link.hpp>

#include <QtEndian>
#include <algorithm>
#include <limits>
#include <sodium.h>

namespace subathon::server::patreon {
namespace {
constexpr qsizetype max_record = 65536;
bool valid_ref(const QByteArray &ref) { return !ref.isEmpty() && ref.size() <= 4096; }

bool valid_scopes(const Scopes &scopes) {
    if (scopes.empty() || scopes.size() > 64)
        return false;
    qsizetype remaining = 4096;
    for (const auto &scope : scopes) {
        if (scope.isEmpty() || scope.size() > remaining || !std::ranges::all_of(scope, [](char c) {
                return c >= '!' && c <= '~' && c != '"' && c != '\\';
            }))
            return false;
        remaining -= scope.size() + 1;
    }
    return true;
}

bool valid_policy(const Policy &p) {
    return valid_ref(p.installation) && valid_ref(p.connector) && valid_ref(p.expected.account) &&
           valid_ref(p.expected.campaign) && valid_scopes(p.required) &&
           p.required.contains("identity") && p.required.contains("campaigns") &&
           p.required.contains("campaigns.members");
}

CredentialScope scope(const Policy &p) {
    return {p.installation, ConnectorProvider::patreon, p.connector,
            AccountSubject{p.expected.account}, "patreon.grant"};
}

// Private authenticated payload: PGR1, u64 grant revision, u16 binding size,
// binding and opaque grant bytes. Empty tail is a disconnect tombstone.
// #270 authenticates installation, connector and account via the exact scope.
// The binding retains only scopes needed and verified at installation.
template <typename T> void append_number(QByteArray &out, T value) {
    const auto big = qToBigEndian(value);
    out.append(reinterpret_cast<const char *>(&big), sizeof big);
}

QByteArray binding(const Policy &p) {
    QByteArray out;
    append_number(out, p.setup_revision);
    append_number(out, p.authority_epoch);
    append_number(out, quint16(p.expected.campaign.size()));
    out.append(p.expected.campaign);
    for (const auto &scope_name : p.required) {
        append_number(out, quint16(scope_name.size()));
        out.append(scope_name);
    }
    return out;
}

struct Stored {
    quint64 revision = 0;
    bool active = false;
};

std::optional<Stored> inspect(const CredentialRepository &repo, const Policy &p) {
    auto loaded = repo.load(scope(p));
    if (std::holds_alternative<CredentialMissing>(loaded))
        return Stored{};
    const auto *value = std::get_if<CredentialValue>(&loaded);
    if (!value)
        return {};
    const auto bytes = value->bytes();
    const QByteArrayView record(bytes.data(), qsizetype(bytes.size()));
    constexpr qsizetype header = 14;
    if (record.size() < header || !record.startsWith("PGR1"))
        return {};
    const auto revision = qFromBigEndian<quint64>(record.data() + 4);
    const auto length = qFromBigEndian<quint16>(record.data() + 12);
    if (!revision || !length || length > record.size() - header)
        return {};
    const bool matches = record.sliced(header, length) == binding(p);
    return Stored{revision, matches && record.size() > header + length && !p.revoked};
}

Result write(const CredentialRepository &repo, const Policy &p, quint64 previous,
             QByteArrayView material) {
    if (previous == std::numeric_limits<quint64>::max())
        return Result::unavailable;
    const auto metadata = binding(p);
    QByteArray prefix("PGR1");
    append_number(prefix, previous + 1);
    append_number(prefix, quint16(metadata.size()));
    prefix.append(metadata);
    if (material.size() > max_record - prefix.size())
        return Result::too_large;
    const auto size = size_t(prefix.size() + material.size());
    std::unique_ptr<unsigned char, decltype(&sodium_free)> buffer(
        static_cast<unsigned char *>(sodium_malloc(size)), sodium_free);
    if (!buffer || sodium_mlock(buffer.get(), size) != 0)
        return Result::unavailable;
    std::copy(prefix.cbegin(), prefix.cend(), buffer.get());
    if (!material.isEmpty())
        std::copy(material.begin(), material.end(), buffer.get() + prefix.size());
    const auto staged = repo.stage_put(scope(p), {buffer.get(), size});
    if (!std::holds_alternative<CredentialStaged>(staged))
        return Result::unavailable;
    return material.isEmpty() ? Result::disconnected : Result::linked;
}

Result check(const Attempt &attempt, const Policy &current, const Evidence *proof) {
    const auto &captured = attempt.policy;
    if (proof && (current.revoked || captured.revoked))
        return Result::revoked;
    if (current.installation != captured.installation || current.connector != captured.connector ||
        current.setup_revision != captured.setup_revision ||
        current.expected != captured.expected ||
        current.authority_epoch != captured.authority_epoch || current.revoked != captured.revoked)
        return Result::stale;
    if (proof) {
        const auto verified = verify_evidence(*proof, current);
        if (verified != Result::ready)
            return verified;
    }
    return current.required == captured.required ? Result::ready : Result::stale;
}
} // namespace

Result verify_evidence(const Evidence &proof, const Policy &policy) {
    if (!proof.owner || *proof.owner != policy.expected)
        return Result::unverified_source;
    if (!proof.granted || !valid_scopes(*proof.granted) ||
        !std::ranges::includes(*proof.granted, policy.required))
        return Result::insufficient_scope;
    if (proof.grant_material.isEmpty())
        return Result::unavailable;
    return proof.grant_material.size() > max_record ? Result::too_large : Result::ready;
}

Result publication(const SqliteWorkResult &work, Result provisional) {
    if (work.transaction == TransactionOutcome::outcome_unknown ||
        work.error == WorkError::uncertain_outcome)
        return Result::uncertain;
    if (work.transaction != TransactionOutcome::committed || work.error != WorkError::none ||
        !work.value)
        return Result::unavailable;
    return provisional;
}

GrantWriter::GrantWriter(SqliteWriter &writer, const CredentialKey &key, Authority &authority)
    : writer_(writer), key_(key), authority_(authority) {}

// Installation guidance requires its own authorization, independent of any
// selected source, scopes, account consent or readable credential record.
Result GrantWriter::authorize_setup(const Initiator &who, const QByteArray &installation,
                                    const QByteArray &connector, quint64 revision) {
    if (!valid_ref(who.principal) || !valid_ref(who.session) || !valid_ref(installation) ||
        !valid_ref(connector))
        return Result::forbidden;
    Result decision = Result::forbidden;
    const auto work = writer_.run_idle_owner_work([&](SqliteWorkContext context) {
        const auto unit = context.begin();
        if (auto policy = authority_.current(unit, who, Operation::setup)) {
            const bool matches = policy->installation == installation &&
                                 policy->connector == connector &&
                                 policy->setup_revision == revision;
            decision = matches ? Result::ready : Result::stale;
        }
        unit.commit();
        return QVariant(true);
    });
    return publication(work, decision);
}

Snapshot GrantWriter::read(const Initiator &who, Operation op) {
    Snapshot result{Result::forbidden, {}, ConnectorConsent::unknown};
    if (!valid_ref(who.principal) || !valid_ref(who.session))
        return result;
    const auto work = writer_.run_idle_owner_work([&](SqliteWorkContext context) {
        const auto unit = context.begin();
        if (auto policy = authority_.current(unit, who, op)) {
            result.result = Result::setup_required;
            if (valid_policy(*policy)) {
                const auto stored = inspect(CredentialRepository(unit, key_), *policy);
                result.result = Result::unavailable;
                if (stored) {
                    result.result = policy->revoked ? Result::revoked : Result::ready;
                    result.attempt = Attempt{who, std::move(*policy), stored->revision};
                    result.attempt->initiator.principal.detach();
                    result.attempt->initiator.session.detach();
                    result.consent =
                        stored->active ? ConnectorConsent::granted : ConnectorConsent::missing;
                }
            }
        }
        unit.commit();
        return QVariant(true);
    });
    const auto outcome = publication(work, result.result);
    if (outcome != result.result)
        return {outcome, {}, ConnectorConsent::unknown};
    return result;
}

Result GrantWriter::change(const Attempt &attempt, const Evidence *proof) {
    const auto &who = attempt.initiator;
    if (!valid_ref(who.principal) || !valid_ref(who.session))
        return Result::forbidden;
    const auto op = proof ? Operation::callback : Operation::disconnect;
    Result provisional = Result::forbidden;
    const auto work = writer_.run_idle_owner_work([&](SqliteWorkContext context) {
        const auto unit = context.begin();
        if (auto current = authority_.current(unit, who, op)) {
            provisional =
                valid_policy(*current) ? check(attempt, *current, proof) : Result::setup_required;
            if (provisional == Result::ready) {
                const CredentialRepository repo(unit, key_);
                const auto stored = inspect(repo, *current);
                if (!stored)
                    provisional = Result::unavailable;
                else if (stored->revision != attempt.grant_revision)
                    provisional = Result::stale;
                else
                    provisional =
                        write(repo, *current, stored->revision,
                              proof ? QByteArrayView(proof->grant_material) : QByteArrayView{});
            }
        }
        unit.commit();
        return QVariant(true);
    });
    return publication(work, provisional);
}

Result GrantWriter::install(const Attempt &attempt, const Evidence &proof) {
    return change(attempt, &proof);
}
Result GrantWriter::disconnect(const Attempt &attempt) { return change(attempt, nullptr); }
} // namespace subathon::server::patreon
