// SPDX-License-Identifier: GPL-3.0-or-later
#include "overlay_grants.hpp"
#include "sqlite_migration_inspection.hpp"

#include <QElapsedTimer>
#include <QScopeGuard>
#include <QtEndian>
#include <limits>
#include <sodium.h>

namespace subathon::server::overlay {
namespace {
bool valid(Projection p) { return p == Projection::timer || p == Projection::progress; }
bool ready(const Sources &sources, const std::string &id) {
    return !id.empty() && id.size() <= 4096 && (!sources.crypto_ready || sources.crypto_ready()) &&
           sodium_init() >= 0;
}

struct Secret {
    Bytes bytes{};
    ~Secret() { sodium_memzero(bytes.data(), bytes.size()); }
};

bool derive(const std::string &id, Projection p, const Bytes &raw, Bytes &out) {
    static constexpr char domain[] = "subathon.overlay-grant.v1";
    const auto length = qToBigEndian(static_cast<quint32>(id.size()));
    crypto_generichash_state state;
    const auto wipe = qScopeGuard([&] { sodium_memzero(&state, sizeof state); });
    auto add = [&](const void *data, std::size_t n) {
        return crypto_generichash_update(&state, static_cast<const unsigned char *>(data), n) == 0;
    };
    return crypto_generichash_init(&state, nullptr, 0, out.size()) == 0 &&
           add(domain, sizeof domain) && add(&length, sizeof length) && add(id.data(), id.size()) &&
           add(&p, 1) && add(raw.data(), raw.size()) &&
           crypto_generichash_final(&state, out.data(), out.size()) == 0;
}

struct Current {
    qlonglong generation = 0;
    QByteArray digest;
};

// Zero is reserved for a sound, empty pair. Keep malformed values out of the result.
std::optional<Current> current(const SqliteWorkSession &s, const QByteArray &id, int tag) {
    if ((!detail::CatalogWriterAccess::verified_v31(s) &&
         !detail::CatalogWriterAccess::verified_v32(s) &&
         !detail::CatalogWriterAccess::verified_v33(s) &&
         !detail::CatalogWriterAccess::verified_v34(s)) ||
        s.execute({"SELECT 1 FROM subathon_account_installation WHERE singleton=1 AND "
                   "installation_ref=?",
                   {id}})
                .size() != 1)
        return {};
    const auto row =
        s.execute({"SELECT CASE WHEN typeof(generation)='integer' THEN generation END,"
                   "CASE WHEN typeof(digest)='blob' AND length(digest)=32 THEN digest END "
                   "FROM subathon_overlay_grants WHERE installation_ref=? AND projection=?",
                   {id, tag}});
    const auto audit = s.execute(
        {"SELECT CASE WHEN typeof(generation)='integer' AND actor_kind='local-console' AND "
         "operation=CASE WHEN generation=1 THEN 'create' ELSE 'replace' END AND "
         "typeof(utc_ms)='integer' THEN generation END FROM subathon_overlay_grant_audit "
         "WHERE installation_ref=? AND projection=? ORDER BY generation DESC LIMIT 1",
         {id, tag}});
    if (row.empty() && audit.empty())
        return Current{};
    if (row.size() != 1 || audit.size() != 1)
        return {};
    Current result{row[0][0].toLongLong(), row[0][1].toByteArray()};
    if (result.generation <= 0 || result.digest.size() != 32 ||
        result.generation != audit[0][0].toLongLong())
        return {};
    return result;
}

bool stage(const SqliteWorkSession &s, const QByteArray &id, int tag, qlonglong previous,
           const Bytes &hash, qlonglong utc) {
    const QByteArray digest =
        QByteArray::fromRawData(reinterpret_cast<const char *>(hash.data()), 32);
    const auto next = previous + 1;
    auto changed = [&] { return s.execute({"SELECT changes()", {}}) == SqlRows{{1}}; };
    if (previous)
        (void)s.execute({"UPDATE subathon_overlay_grants SET generation=?,digest=? "
                         "WHERE installation_ref=? AND projection=? AND generation=?",
                         {next, digest, id, tag, previous}});
    else
        (void)s.execute(
            {"INSERT INTO subathon_overlay_grants VALUES(?,?,?,?)", {id, tag, next, digest}});
    if (!changed())
        return false;
    (void)s.execute({"INSERT INTO subathon_overlay_grant_audit "
                     "VALUES(?,?,?,'local-console',?,?)",
                     {id, tag, next, previous ? "replace" : "create", utc}});
    return changed();
}

// A receipt is unique to the request and carries no credential material.
struct Receipt {};
using Ticket = std::shared_ptr<Receipt>;
bool acknowledged(const SqliteWorkResult &r, const Ticket &ticket) {
    return r.transaction == TransactionOutcome::committed && r.error == WorkError::none &&
           r.value && r.value->value<Ticket>() == ticket;
}
} // namespace

Grants::Grants(std::string installation, Submit submit, Sources sources)
    : installation_(std::move(installation)), submit_(std::move(submit)),
      sources_(std::move(sources)) {}

Prepared Grants::prepare(Projection p, std::string_view input) const {
    if (!valid(p) || input.size() != 68 || !input.starts_with("ov1.") ||
        input.find_first_not_of("0123456789abcdef", 4) != std::string_view::npos)
        return Answer::deny;
    if (!ready(sources_, installation_))
        return Answer::unavailable;
    Secret raw;
    Presentation result{p, {}};
    const auto wipe =
        qScopeGuard([&] { sodium_memzero(result.digest.data(), result.digest.size()); });
    if (sodium_hex2bin(raw.bytes.data(), raw.bytes.size(), input.data() + 4, 64, nullptr, nullptr,
                       nullptr) != 0 ||
        !derive(installation_, p, raw.bytes, result.digest))
        return Answer::unavailable;
    return result;
}

void Grants::check(Projection p, const Presentation &saved, Reply reply) {
    if (!valid(p) || p != saved.projection)
        return reply(Answer::deny);
    auto request = std::make_shared<Secret>();
    request->bytes = saved.digest;
    auto ticket = std::make_shared<Receipt>();
    auto answer = std::make_shared<Answer>(Answer::unavailable);
    auto work = [this, p, request, answer, ticket](SqliteWorkContext ctx) -> QVariant {
        if (!ready(sources_, installation_))
            return {};
        auto s = ctx.begin();
        const auto row = current(s, QByteArray::fromStdString(installation_), int(p));
        if (!row) {
            s.rollback();
            return {};
        }
        *answer = row->generation &&
                          sodium_memcmp(row->digest.constData(), request->bytes.data(), 32) == 0
                      ? Answer::permit
                      : Answer::deny;
        s.commit();
        return QVariant::fromValue(ticket);
    };
    auto done = [ticket, answer, reply](SqliteWorkResult r) {
        reply(acknowledged(r, ticket) ? *answer : Answer::unavailable);
    };
    if (submit_(std::move(work), std::move(done)) != StorageError::none)
        reply(Answer::unavailable);
}

void Grants::issue(Projection p, Deliver deliver) {
    if (!valid(p))
        return deliver({});
    auto raw = std::make_shared<Secret>();
    auto ticket = std::make_shared<Receipt>();
    // GE D2. Queue entry and staging share the original admission time.
    QElapsedTimer age;
    age.start();
    auto work = [this, p, raw, ticket, age](SqliteWorkContext ctx) -> QVariant {
        if (age.elapsed() >= 5000 || !ready(sources_, installation_))
            return {};
        const auto id = QByteArray::fromStdString(installation_);
        auto s = ctx.begin();
        const auto row = current(s, id, int(p));
        const auto utc = sources_.utc(ctx);
        if (!row || row->generation == std::numeric_limits<qlonglong>::max() || !utc ||
            age.elapsed() >= 10000) {
            s.rollback();
            return {};
        }
        Secret digest;
        if (!sources_.random)
            randombytes_buf(raw->bytes.data(), raw->bytes.size());
        if ((sources_.random && !sources_.random(raw->bytes)) ||
            !derive(installation_, p, raw->bytes, digest.bytes) || age.elapsed() >= 10000 ||
            !stage(s, id, int(p), row->generation, digest.bytes, *utc) || age.elapsed() >= 10000) {
            s.rollback();
            return {};
        }
        s.commit();
        return QVariant::fromValue(ticket);
    };
    auto done = [ticket, raw, deliver, age](SqliteWorkResult r) {
        const auto wipe =
            qScopeGuard([&] { sodium_memzero(raw->bytes.data(), raw->bytes.size()); });
        if (age.elapsed() >= 12000 || !acknowledged(r, ticket))
            return deliver({});
        char token[69] = "ov1.";
        const auto clear = qScopeGuard([&] { sodium_memzero(token, sizeof token); });
        sodium_bin2hex(token + 4, 65, raw->bytes.data(), raw->bytes.size());
        deliver({token, 68});
    };
    if (submit_(std::move(work), std::move(done)) != StorageError::none)
        deliver({});
}

// Stubs of the tests commit (#1649): unavailable, nothing written.
std::optional<Link> Grants::link(const SqliteWorkSession &, Projection) const { return {}; }
Change Grants::issue(SqliteWorkContext &, const SqliteWorkSession &, const Action &,
                     Bytes &) const {
    return Change::unavailable;
}
Change Grants::revoke(SqliteWorkContext &, const SqliteWorkSession &, const Action &) const {
    return Change::unavailable;
}
} // namespace subathon::server::overlay
