// SPDX-License-Identifier: GPL-3.0-or-later
#include "overlay_grants.hpp"
#include "sqlite_migration_inspection.hpp"

#include <QElapsedTimer>
#include <QScopeGuard>
#include <QtEndian>
#include <algorithm>
#include <charconv>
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
    bool revoked = false;
    qlonglong utc_ms = 0; // of the row that decides
};

constexpr auto created = "overlay_link_created", replaced = "overlay_link_replaced",
               revoked = "overlay_link_revoked";
QByteArray target(int tag) { return tag == int(Projection::timer) ? "timer" : "progress"; }

// §4: the grant row against the newest console row and the newest account row. Zero is reserved
// for a link that was never made. Keep malformed values out of the result.
std::optional<Current> current(const SqliteWorkSession &s, const QByteArray &id, int tag) {
    if ((!detail::CatalogWriterAccess::verified_release(s) &&
         !detail::CatalogWriterAccess::verified_v31(s) &&
         !detail::CatalogWriterAccess::verified_v32(s) &&
         !detail::CatalogWriterAccess::verified_v33(s) &&
         !detail::CatalogWriterAccess::verified_v34(s) &&
         !detail::CatalogWriterAccess::verified_v35(s) &&
         !detail::CatalogWriterAccess::verified_v36(s) &&
         !detail::CatalogWriterAccess::verified_v37(s) &&
         !detail::CatalogWriterAccess::verified_v38(s)) ||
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
         "typeof(utc_ms)='integer' THEN generation END,utc_ms FROM subathon_overlay_grant_audit "
         "WHERE installation_ref=? AND projection=? ORDER BY generation DESC LIMIT 1",
         {id, tag}});
    const auto account =
        s.execute({"SELECT CASE WHEN typeof(subject_ref)='blob' AND length(subject_ref)<=19 AND "
                   "typeof(utc_ms)='integer' THEN subject_ref END,utc_ms,category "
                   "FROM subathon_identity_security_audit WHERE installation_ref=? AND "
                   "target_ref=? AND category IN (?,?,?) ORDER BY ordinal DESC LIMIT 1",
                   {id, target(tag), created, replaced, revoked}});
    if (row.empty() && audit.empty() && account.empty())
        return Current{};
    if (row.size() != 1)
        return {};
    qlonglong console = 0, http = 0;
    if (!audit.empty() && (console = audit[0][0].toLongLong()) <= 0)
        return {};
    if (!account.empty() &&
        (http = decimal(account[0][0].toByteArray().toStdString()).value_or(0)) <= 0)
        return {};
    Current result{row[0][0].toLongLong(), row[0][1].toByteArray()};
    if (console == http || result.generation != std::max(console, http) ||
        result.digest.size() != 32)
        return {};
    const auto &last = http > console ? account[0] : audit[0];
    result.utc_ms = last[1].toLongLong();
    result.revoked = http > console && last[2].toString() == revoked;
    if (result.revoked != (result.digest == QByteArray(32, '\0')))
        return {};
    return result;
}

bool changed(const SqliteWorkSession &s) {
    return s.execute({"SELECT changes()", {}}) == SqlRows{{1}};
}

// The grant row of the next generation. The caller has checked `previous` against the maximum.
bool put(const SqliteWorkSession &s, const QByteArray &id, int tag, qlonglong previous,
         const Bytes &hash) {
    const QByteArray digest =
        QByteArray::fromRawData(reinterpret_cast<const char *>(hash.data()), 32);
    const auto next = previous + 1;
    if (previous)
        (void)s.execute({"UPDATE subathon_overlay_grants SET generation=?,digest=? "
                         "WHERE installation_ref=? AND projection=? AND generation=?",
                         {next, digest, id, tag, previous}});
    else
        (void)s.execute(
            {"INSERT INTO subathon_overlay_grants VALUES(?,?,?,?)", {id, tag, next, digest}});
    return changed(s);
}

// The console's change. Above generation 1 its table allows only "replace", also after a revoke.
bool stage(const SqliteWorkSession &s, const QByteArray &id, int tag, qlonglong previous,
           const Bytes &hash, qlonglong utc) {
    if (!put(s, id, tag, previous, hash))
        return false;
    (void)s.execute({"INSERT INTO subathon_overlay_grant_audit "
                     "VALUES(?,?,?,'local-console',?,?)",
                     {id, tag, previous + 1, previous ? "replace" : "create", utc}});
    return changed(s);
}

// §5: the account row. false: no room for its ordinal.
bool record(const SqliteWorkSession &s, const QByteArray &id, const Action &a, const char *category,
            qlonglong utc) {
    const auto last = s.execute({"SELECT max(ordinal) FROM subathon_identity_security_audit "
                                 "WHERE installation_ref=?",
                                 {id}})
                          .front()[0]
                          .toLongLong();
    if (last == std::numeric_limits<qlonglong>::max())
        return false;
    (void)s.execute({"INSERT INTO subathon_identity_security_audit VALUES(?,?,?,?,?,?,?,?)",
                     {id, last + 1, category, QByteArray::fromStdString(a.operation),
                      QByteArray::fromStdString(a.account), target(int(a.projection)),
                      QByteArray::number(qlonglong(a.expected + 1)), utc}});
    return changed(s);
}

// A receipt is unique to the request and carries no credential material.
struct Receipt {};
using Ticket = std::shared_ptr<Receipt>;
bool acknowledged(const SqliteWorkResult &r, const Ticket &ticket) {
    return r.transaction == TransactionOutcome::committed && r.error == WorkError::none &&
           r.value && r.value->value<Ticket>() == ticket;
}
} // namespace

std::optional<std::int64_t> decimal(std::string_view text) noexcept {
    std::int64_t value = 0;
    if (text.empty() || text.find_first_not_of("0123456789") != std::string_view::npos ||
        (text.size() > 1 && text.front() == '0') ||
        std::from_chars(text.data(), text.data() + text.size(), value).ec != std::errc{})
        return {};
    return value;
}

void write_token(const Bytes &raw, char (&out)[69]) {
    std::ranges::copy(std::string_view("ov1."), out);
    sodium_bin2hex(out + 4, 65, raw.data(), raw.size());
}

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
        *answer = row->generation && !row->revoked &&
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
        char token[69];
        const auto clear = qScopeGuard([&] { sodium_memzero(token, sizeof token); });
        write_token(raw->bytes, token);
        deliver({token, 68});
    };
    if (submit_(std::move(work), std::move(done)) != StorageError::none)
        deliver({});
}

std::optional<Link> Grants::link(const SqliteWorkSession &s, Projection p) const {
    const auto row = current(s, QByteArray::fromStdString(installation_), int(p));
    if (!row)
        return {};
    if (!row->generation)
        return Link{};
    return Link{row->revoked ? State::revoked : State::active, row->generation, row->utc_ms};
}

Change Grants::act(SqliteWorkContext &ctx, const SqliteWorkSession &s, const Action &a,
                   Bytes *raw) const {
    const auto id = QByteArray::fromStdString(installation_);
    const auto row = current(s, id, int(a.projection));
    if (!row)
        return Change::unavailable;
    if (row->generation != a.expected)
        return Change::conflict;
    const bool active = row->generation && !row->revoked;
    if (!raw && !active)
        return Change::unchanged;
    const auto utc = sources_.utc(ctx);
    if (!utc || a.expected == std::numeric_limits<std::int64_t>::max())
        return Change::unavailable;
    Secret digest; // zero for a revoke
    if (raw) {
        if (!ready(sources_, installation_))
            return Change::unavailable;
        if (!sources_.random)
            randombytes_buf(raw->data(), raw->size());
        if ((sources_.random && !sources_.random(*raw)) ||
            !derive(installation_, a.projection, *raw, digest.bytes))
            return Change::unavailable;
    }
    const auto *category = !raw ? revoked : active ? replaced : created;
    return put(s, id, int(a.projection), a.expected, digest.bytes) &&
                   record(s, id, a, category, *utc)
               ? Change::written
               : Change::unavailable;
}
Change Grants::issue(SqliteWorkContext &ctx, const SqliteWorkSession &s, const Action &a,
                     Bytes &raw) const {
    return act(ctx, s, a, &raw);
}
Change Grants::revoke(SqliteWorkContext &ctx, const SqliteWorkSession &s, const Action &a) const {
    return act(ctx, s, a, nullptr);
}
} // namespace subathon::server::overlay
