// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001b (#1401) and ACCESS-001c (#1409): the SQL producers of the v27 identity tables; the
// contract is the header.
#include "identity_store.hpp"

#include "combined_permissions_internal.hpp"
#include "identity_enrollment.hpp"
#include "sqlite_migration_inspection.hpp"

#include <subathon/core/enrollment_policy.hpp>
#include <subathon/server/sqlite_permission_graph.hpp>

#include <array>
#include <cstring>
#include <set>
#include <sodium.h>
#include <stdexcept>

namespace subathon::server::identity {
namespace {
constexpr auto unavailable = AccountSessionReadFailure::unavailable;
constexpr auto invalid_data = AccountSessionReadFailure::invalid_data;
using LW = LifecycleWriteResult;

QByteArray blob(std::string_view s) { return {s.data(), qsizetype(s.size())}; }
std::string text(const QVariant &v) { return v.toByteArray().toStdString(); }

// IS D7/D8: 32 bytes of the system random source as 64 lowercase hex characters.
std::string ref64() {
    if (sodium_init() < 0)
        throw std::runtime_error("libsodium unavailable");
    std::array<std::uint8_t, 32> b{};
    randombytes_buf(b.data(), b.size());
    static constexpr char x[] = "0123456789abcdef";
    std::string out;
    for (const auto c : b) {
        out += x[c >> 4];
        out += x[c & 0xF];
    }
    return out;
}
// The permission store's typed source failures, unchanged in kind (IE O1: never "no owner").
AccountSessionReadFailure failure(PermissionGraphFailure f) {
    switch (f) {
    case PermissionGraphFailure::missing:
        return AccountSessionReadFailure::missing;
    case PermissionGraphFailure::invalid_data:
        return invalid_data;
    case PermissionGraphFailure::resource_limit:
        return AccountSessionReadFailure::resource_limit;
    case PermissionGraphFailure::unavailable:
        break;
    }
    return unavailable;
}
auth::PortWrite wrote(LW r) { return {r, {}}; }
QVariant or_null(std::string_view s) { return s.empty() ? QVariant() : QVariant(blob(s)); }
constexpr std::size_t initial_codes = 8; // IE V4
} // namespace

// The session and clock of the body that bound the producers; empty while unbound.
struct SqlIdentityProducers::Impl {
    Impl() = default;
    explicit Impl(const PermissionGraphTrust &deployed) : trust(deployed) {
        if (trust.catalog.revision != detail::combined_revision)
            throw std::invalid_argument("Expected combined permission catalog");
    }
    std::optional<SqliteWorkSession> session;
    std::shared_ptr<CurrentSessionClock> clock;
    std::string operation; // P14: the bound execution's one operation reference, once drawn
    const PermissionGraphTrust reference = reference_permission_graph_trust();
    const PermissionGraphTrust trust = reference;
    // The bound session carries the v27 tables at heads 27 through 38. Return nullptr
    // while unbound or below v27. CatalogWriterAccess throws on a
    // stale ticket (propagated, GE G11).
    const SqliteWorkSession *v27() const {
        return session && (detail::CatalogWriterAccess::verified_release(*session) ||
                           detail::CatalogWriterAccess::verified_v27(*session) ||
                           detail::CatalogWriterAccess::verified_v28(*session) ||
                           detail::CatalogWriterAccess::verified_v29(*session) ||
                           detail::CatalogWriterAccess::verified_v30(*session) ||
                           detail::CatalogWriterAccess::verified_v31(*session) ||
                           detail::CatalogWriterAccess::verified_v32(*session) ||
                           detail::CatalogWriterAccess::verified_v33(*session) ||
                           detail::CatalogWriterAccess::verified_v34(*session) ||
                           detail::CatalogWriterAccess::verified_v35(*session) ||
                           detail::CatalogWriterAccess::verified_v36(*session) ||
                           detail::CatalogWriterAccess::verified_v37(*session) ||
                           detail::CatalogWriterAccess::verified_v38(*session))
                   ? &*session
                   : nullptr;
    }
    // P8's image (IE O1, O3): load() and T2, both in the bound transaction. Only a stored catalog
    // of another revision is `unavailable` here; issue_setup's producer then tries the reference.
    auth::PortRead<auth::EnrollmentControl> control(const SqliteWorkSession &s,
                                                    std::string_view installation) const {
        auto head = SqlitePermissionGraphUnit(s, installation, trust).load();
        const auto *f = std::get_if<PermissionGraphFailure>(&head);
        if (f && *f == PermissionGraphFailure::unavailable &&
            trust.catalog.revision == detail::combined_revision) {
            head = SqlitePermissionGraphUnit(s, installation, reference).load();
            f = std::get_if<PermissionGraphFailure>(&head);
        }
        if (f && *f != PermissionGraphFailure::missing)
            return failure(*f);
        const auto rows = s.execute({"SELECT revision_ref,bootstrap,code_digest,code_issued_utc_ms,"
                                     "code_expires_utc_ms FROM "
                                     "main.subathon_identity_enrollment_control "
                                     "WHERE installation_ref=?",
                                     {blob(installation)}});
        ControlFacts facts{!f, false, std::nullopt};
        std::string revision;
        if (!rows.isEmpty()) {
            const auto &r = rows.front();
            revision = text(r[0]);
            facts.closed = r[1].toLongLong() == 1;
            if (!r[2].isNull()) {
                const auto d = r[2].toByteArray();
                CurrentCode code{{}, r[3].toLongLong(), r[4].toLongLong()};
                if (d.size() != qsizetype(code.digest.size()))
                    return invalid_data;
                std::memcpy(code.digest.data(), d.constData(), code.digest.size());
                facts.code = code;
            }
        }
        facts.owner_exists = facts.owner_exists || facts.closed;
        return auth::EnrollmentControl{std::string(installation), revision, encode(facts)};
    }
    // P12's image for enrollment (IE O5): whether the installation holds any T3 set.
    auth::RecoveryControl recovery(const SqliteWorkSession &s,
                                   std::string_view installation) const {
        const bool present = !s.execute({"SELECT 1 FROM main.subathon_identity_recovery_sets "
                                         "WHERE installation_ref=? LIMIT 1",
                                         {blob(installation)}})
                                  .isEmpty();
        return {std::string(installation), "", "", encode(RecoveryFacts{present})};
    }
};

SqlIdentityProducers::SqlIdentityProducers() : impl_(std::make_unique<Impl>()) {}
SqlIdentityProducers::SqlIdentityProducers(const PermissionGraphTrust &deployed)
    : impl_(std::make_unique<Impl>(deployed)) {}
SqlIdentityProducers::~SqlIdentityProducers() = default;
void SqlIdentityProducers::bind(const SqliteWorkSession &s,
                                std::shared_ptr<CurrentSessionClock> clock) noexcept {
    impl_->session = s;
    impl_->clock = std::move(clock);
    impl_->operation.clear();
}
void SqlIdentityProducers::revoke() noexcept {
    impl_->session.reset();
    impl_->clock.reset();
    impl_->operation.clear();
}
bool SqlIdentityProducers::bound() const noexcept { return impl_->session.has_value(); }
std::optional<std::int64_t> SqlIdentityProducers::stage_utc() const {
    if (!impl_->session || !impl_->clock)
        return std::nullopt;
    const auto sample = impl_->clock->sample_current();
    const auto *s = std::get_if<SessionClockSample>(&sample);
    return s ? std::optional{s->now_utc_ms} : std::nullopt;
}

auth::DirectoryAnswer SqlIdentityProducers::resolve(std::string_view installation,
                                                    std::string_view selection) {
    if (!impl_->session)
        return unavailable;
    const auto key = core::enrollment::username_key(selection); // U1, U2 first (1401.5)
    if (!key)
        return invalid_data; // 1401.3 Q3
    const auto *s = impl_->v27();
    if (!s)
        return unavailable;
    const auto rows = s->execute(
        {"SELECT account_ref,binding_ref,revision_ref FROM main.subathon_identity_directory "
         "WHERE installation_ref=? AND username_key=? AND normalization=1",
         {blob(installation), blob(*key)}});
    if (rows.isEmpty())
        return AccountSessionReadFailure::missing;
    const auto &r = rows.front();
    return auth::DirectoryEntry{text(r[0]), text(r[1]), text(r[2])};
}

auth::PortRead<auth::PortWrite>
SqlIdentityProducers::compare_exchange_binding(const std::optional<auth::BindingFacts> &expected,
                                               const auth::BindingFacts &replacement) {
    if (!impl_->session)
        return unavailable;
    const auto key = core::enrollment::username_key(replacement.original_key);
    if (!key)
        return invalid_data;
    // IE T1 names only the first binding: no rebinding image, revision or detail.
    if (expected || !replacement.revision_ref.empty() || !replacement.detail.empty())
        return unavailable;
    const auto *s = impl_->v27();
    if (!s)
        return unavailable;
    const auto i = blob(replacement.installation_ref), a = blob(replacement.account_ref);
    if (!s->execute({"SELECT 1 FROM main.subathon_identity_directory WHERE installation_ref=? "
                     "AND (username_key=? OR account_ref=?) LIMIT 1",
                     {i, blob(*key), a}})
             .isEmpty())
        return auth::PortWrite{LW::collision, {}};    // IS D1: one key, one key per account
    const auto binding = ref64(), revision = ref64(); // IS D8: drawn separately
    (void)s->execute({"INSERT INTO main.subathon_identity_directory(installation_ref,"
                      "username_key,normalization,account_ref,binding_ref,revision_ref) "
                      "VALUES(?,?,1,?,?,?)",
                      {i, blob(*key), a, blob(binding), blob(revision)}});
    return auth::PortWrite{LW::staged, {}};
}

// P8-P14: ACCESS-001c (#1409); the outcomes are the header's.
auth::PortRead<auth::EnrollmentControl>
SqlIdentityProducers::read_enrollment_control(std::string_view installation, std::string_view) {
    if (!impl_->session)
        return unavailable;
    const auto *s = impl_->v27();
    if (!s)
        return unavailable;
    return impl_->control(*s, installation);
}
auth::PortRead<auth::PortWrite>
SqlIdentityProducers::compare_exchange_enrollment_control(const auth::EnrollmentControl &expected,
                                                          const auth::ControlTransition &t) {
    if (!impl_->session)
        return unavailable;
    const auto change = decode_change(t.detail); // IE O4: the named transitions only
    if (!change)
        return unavailable;
    const auto *s = impl_->v27();
    if (!s)
        return unavailable;
    const auto read = impl_->control(*s, t.installation_ref);
    const auto *now = std::get_if<auth::EnrollmentControl>(&read);
    if (!now)
        return std::get<AccountSessionReadFailure>(read);
    if (now->installation_ref != expected.installation_ref ||
        now->revision_ref != expected.revision_ref || now->detail != expected.detail)
        return wrote(LW::stale);
    const auto facts = decode_control(now->detail);
    if (!facts)
        return invalid_data;
    if (facts->owner_exists) // GE P9: only while no owner
        return wrote(LW::collision);
    const auto i = blob(t.installation_ref);
    if (const auto *issue = std::get_if<IssueCode>(&*change)) {
        const auto &c = issue->code; // replaces any current code (IE T2)
        (void)s->execute({"INSERT OR REPLACE INTO main.subathon_identity_enrollment_control "
                          "VALUES(?,?,0,?,?,?)",
                          {i, blob(ref64()),
                           QByteArray(reinterpret_cast<const char *>(c.digest.data()),
                                      qsizetype(c.digest.size())),
                           qint64(c.issued_utc_ms), qint64(c.expires_utc_ms)}});
        return wrote(LW::staged);
    }
    const auto &d = std::get<ConsumeAndClose>(*change).digest;
    if (!facts->code || sodium_memcmp(facts->code->digest.data(), d.data(), d.size()) != 0)
        return wrote(LW::stale); // not the current code (IE E04, E06)
    (void)s->execute({"INSERT OR REPLACE INTO main.subathon_identity_enrollment_control "
                      "VALUES(?,?,1,NULL,NULL,NULL)",
                      {i, blob(ref64())}});
    return wrote(LW::staged);
}
auth::PortRead<auth::AccessFacts> SqlIdentityProducers::read_access(std::string_view installation,
                                                                    std::string_view target,
                                                                    std::string_view actor) {
    if (!impl_->session || target.empty() || !actor.empty())
        return unavailable;
    const auto *s = impl_->v27();
    if (!s)
        return unavailable;
    const auto head = SqlitePermissionGraphUnit(*s, installation, impl_->trust).load();
    const auto *f = std::get_if<PermissionGraphFailure>(&head);
    if (!f)
        return unavailable; // a present head: no M1 witness (1401.3 Q1 (a))
    if (*f != PermissionGraphFailure::missing)
        return failure(*f);
    const auth::AccessAbsence witness{std::string(installation), std::string(target), "0"};
    return auth::AccessFacts{witness.installation_ref, witness.account_ref, "0", "", witness};
}
auth::PortRead<auth::PortWrite>
SqlIdentityProducers::install_access(const auth::AccessAbsence &expected,
                                     const auth::InitialAccess &access) {
    if (impl_->trust.catalog.revision == detail::combined_revision)
        return unavailable;
    if (!impl_->session || access.detail != protected_owner)
        return unavailable;
    const auto *s = impl_->v27();
    if (!s)
        return unavailable;
    if (expected.installation_ref != access.installation_ref ||
        expected.account_ref != access.account_ref || expected.revision_ref != "0")
        return wrote(LW::stale);
    // IE O5: bootstrap(owner, empty USE, empty GRANT); the store requires the full roster.
    core::PermissionEditableState roster{core::PermissionFactsState::complete, {}, {}};
    for (const auto &r : s->execute({"SELECT account_ref FROM main.subathon_accounts "
                                     "WHERE installation_ref=? ORDER BY account_ref",
                                     {blob(access.installation_ref)}}))
        roster.accounts.push_back({text(r[0]), {}, {}});
    try {
        const auto w = SqlitePermissionGraphUnit(*s, access.installation_ref, impl_->trust)
                           .bootstrap(access.account_ref, roster, roster);
        return wrote(w == PermissionGraphWrite::staged  ? LW::staged
                     : w == PermissionGraphWrite::stale ? LW::stale
                                                        : LW::collision);
    } catch (const PermissionGraphStorageFailure &e) {
        return failure(e.code());
    }
}
auth::PortRead<auth::RecoveryControl>
SqlIdentityProducers::read_recovery_control(std::string_view installation, std::string_view) {
    if (!impl_->session)
        return unavailable;
    const auto *s = impl_->v27();
    if (!s)
        return unavailable;
    return impl_->recovery(*s, installation);
}
auth::PortRead<auth::PortWrite>
SqlIdentityProducers::compare_exchange_recovery_control(const auth::RecoveryControl &expected,
                                                        const auth::RecoveryTransition &t) {
    if (!impl_->session)
        return unavailable;
    const auto set = decode_set(t.detail);
    if (!set || set->codes.size() != initial_codes || t.target_account_ref.empty() ||
        !t.actor_account_ref.empty())
        return unavailable;
    const auto *s = impl_->v27();
    if (!s)
        return unavailable;
    const auto now = impl_->recovery(*s, t.installation_ref);
    if (now.installation_ref != expected.installation_ref ||
        now.target_account_ref != expected.target_account_ref ||
        now.revision_ref != expected.revision_ref || now.detail != expected.detail)
        return wrote(LW::stale);
    std::set<std::string> selectors;
    for (const auto &c : set->codes)
        selectors.insert(c.selector);
    if (now.detail != encode(RecoveryFacts{false}) || selectors.size() != initial_codes)
        return wrote(LW::collision); // GE L6: no redraw; the whole batch is refused
    const auto i = blob(t.installation_ref), a = blob(t.target_account_ref);
    (void)s->execute({"INSERT INTO main.subathon_identity_recovery_sets VALUES(?,?,1,?)",
                      {i, a, blob(ref64())}});
    for (const auto &c : set->codes)
        (void)s->execute({"INSERT INTO main.subathon_identity_recovery_codes VALUES(?,?,?,1,?,0)",
                          {i, blob(c.selector), a, blob(c.verifier)}});
    return wrote(LW::staged);
}
auth::PortRead<auth::PortWrite> SqlIdentityProducers::append_audit(const auth::AuditEvent &e) {
    if (!impl_->session)
        return unavailable;
    const bool named = (e.detail == setup_code_issued && e.target_account_ref.empty()) ||
                       (e.detail == initial_owner_enrolled && !e.target_account_ref.empty());
    const auto utc = stage_utc(); // 1401.3 Q2 (a): the stage clock the seam bound
    if (!named || !e.owner_ref.empty() || !e.inviter_ref.empty() || !utc)
        return unavailable;
    const auto *s = impl_->v27();
    if (!s)
        return unavailable;
    const auto i = blob(e.installation_ref);
    const auto last = s->execute({"SELECT max(ordinal) FROM main.subathon_identity_security_audit "
                                  "WHERE installation_ref=?",
                                  {i}});
    if (impl_->operation.empty())
        impl_->operation = ref64();
    (void)s->execute(
        {"INSERT INTO main.subathon_identity_security_audit VALUES(?,?,?,?,?,?,?,?)",
         {i, qint64(last.front()[0].toLongLong() + 1), QString::fromStdString(e.detail),
          blob(impl_->operation), or_null(e.actor_account_ref), or_null(e.target_account_ref),
          or_null(e.subject_ref), qint64(*utc)}});
    return wrote(LW::staged);
}

} // namespace subathon::server::identity
