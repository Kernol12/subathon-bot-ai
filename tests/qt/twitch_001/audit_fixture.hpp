// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #963 (docs/contracts/twitch-management-audit-v1.md) AU fixture: the PR4 Store (real writer,
// real #270 key, FakeUnitAuthority, SqliteGrantStore) on a copy of a store that the production
// fresh-store entry took to its head, an independent raw reader of the audit relation and the
// credential table, and an Authorization composed over the real adapter with the TWITCH-001 fake
// HTTP, clock and state ports. Every adapter and Authorization call runs off the owner thread.
// Synthetic values only (scope report §6).
#include "sqlite_store_fixture.hpp"
#include "sqlite_successor_catalog.hpp"
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QUuid>

namespace twitch_audit {
using namespace twitch_sql;

// The production fresh-store entry on the empty file `path` under the setup writer profile
// (storage_003/structural_fixture.hpp setup_profile), then a clean shutdown so that a plain file
// copy holds the whole store. Returns the head it reached; the head itself is pinned by the
// catalog rows (api_882 M1/M2), not here.
inline qint64 fresh_head(const QString &path) {
    constexpr srv::StorageLimits setup{64, 4096, 65536, 1048576, 8192, 16777216};
    srv::SqliteWriter writer;
    require(writer.open(path, setup) == srv::StorageError::none, "Writer opens the empty file");
    auto done = std::make_shared<std::optional<srv::MigrationResult>>();
    require(srv::detail::enqueue_fresh_store(
                writer, {},
                [done](auto r) {
                    done->emplace(std::move(r));
                }).error == srv::StorageError::none,
            "The fresh-store entry is admitted");
    require(QTest::qWaitFor([done] { return done->has_value(); }, 120000), "Fresh store runs");
    require((*done)->reason == srv::MigrationReason::none && (*done)->report,
            "The fresh-store entry succeeds");
    auto stopped = std::make_shared<bool>(false);
    require(writer.shutdown([stopped] { *stopped = true; }) == srv::StorageError::none &&
                QTest::qWaitFor([stopped] { return *stopped; }, timeout),
            "The writer stops cleanly");
    return (*done)->report->version;
}

// An independent reader: a plain QSQLITE connection, no production code. Each cell is SQLite's
// quote() token, so a value and its storage class compare whole (X'..' blob, '..' text, NULL,
// integer). nullopt when the query fails (for example, the relation is absent).
inline std::optional<QList<QStringList>> raw_rows(const QString &path, const QString &sql) {
    const auto name = QUuid::createUuid().toString();
    std::optional<QList<QStringList>> out;
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(path);
        if (db.open()) {
            QSqlQuery q(db);
            if (q.exec(sql)) {
                out.emplace();
                while (q.next()) {
                    QStringList row;
                    for (int i = 0; i < q.record().count(); ++i)
                        row << q.value(i).toString();
                    out->append(row);
                }
            }
        }
    }
    QSqlDatabase::removeDatabase(name);
    return out;
}
inline bool raw_exec(const QString &path, const QString &sql) {
    const auto name = QUuid::createUuid().toString();
    bool ok = false;
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(path);
        ok = db.open() && QSqlQuery(db).exec(sql);
    }
    QSqlDatabase::removeDatabase(name);
    return ok;
}
// Every audit row, all eight columns in §2 order, ordered by the key.
inline std::optional<QList<QStringList>> audit_rows(const QString &path) {
    return raw_rows(path, "SELECT quote(installation_ref),quote(connector_ref),quote(ordinal),"
                          "quote(operation),quote(principal_ref),quote(decision_ref),quote(role),"
                          "quote(outcome) FROM main.subathon_twitch_management_audit "
                          "ORDER BY installation_ref,connector_ref,ordinal");
}
// Every credential record, scope and record bytes (a credential change shows here).
inline QList<QStringList> credential_rows(const QString &path) {
    auto rows = raw_rows(path, "SELECT quote(scope),quote(record) FROM "
                               "main.subathon_provider_credentials ORDER BY scope");
    require(rows.has_value(), "The credential table reads");
    return *rows;
}

inline QString blob(std::string_view bytes) {
    return "X'" +
           QString::fromLatin1(
               QByteArray(bytes.data(), qsizetype(bytes.size())).toHex().toUpper()) +
           "'";
}
inline QString text(std::string_view tag) {
    return "'" + QString::fromLatin1(tag.data(), qsizetype(tag.size())) + "'";
}
// One expected row (§2, §3): tags as the contract's fixed strings, references as exact bytes.
struct Row {
    std::string inst, conn;
    qint64 ordinal = 1;
    std::string_view operation;
    std::string principal, decision;
    std::optional<std::string_view> role;
    std::string_view outcome;
};
inline QStringList tokens(const Row &r) {
    return {blob(r.inst),
            blob(r.conn),
            QString::number(r.ordinal),
            text(r.operation),
            blob(r.principal),
            blob(r.decision),
            r.role ? text(*r.role) : QStringLiteral("NULL"),
            text(r.outcome)};
}
inline QList<QStringList> expected(std::initializer_list<Row> rows) {
    QList<QStringList> out;
    for (const auto &r : rows)
        out << tokens(r);
    return out;
}
inline Row session_row(std::string_view operation, std::optional<std::string_view> role,
                       std::string_view outcome, qint64 ordinal = 1,
                       std::string decision = "in-1") {
    return {std::string(installation),
            std::string(connector),
            ordinal,
            operation,
            "acct-1",
            std::move(decision),
            role,
            outcome};
}
inline Row console_row(std::string_view operation, std::optional<std::string_view> role,
                       std::string_view outcome) {
    return {std::string(installation),
            std::string(connector),
            1,
            operation,
            std::string(console_principal_ref),
            std::string(console_decision_ref),
            role,
            outcome};
}

inline ManagementContext session_ctx(Operation op, std::optional<GrantRole> role, bool fresh,
                                     std::optional<AuthorizationIntent> intent = std::nullopt) {
    return {unit_authority(op, role, fresh), intent};
}
inline ManagementContext console_ctx(Operation op, std::optional<GrantRole> role,
                                     std::optional<AuthorizationIntent> intent = std::nullopt) {
    return {ConsoleUnit{op, role}, intent};
}
// stage_management on `adapter` off the owner thread.
inline StageOutcome manage(SqliteGrantStore &adapter, const std::vector<SlotGuard> &guards,
                           const std::vector<SlotWrite> &writes, const ManagementContext &context) {
    auto out = off_owner([&] { return adapter.stage_management(guards, writes, context); });
    require(out.has_value(), "stage_management returns");
    return std::move(*out);
}
inline StageOutcome manage(Store &s, const std::vector<SlotGuard> &guards,
                           const std::vector<SlotWrite> &writes, const ManagementContext &context) {
    return manage(*s.adapter, guards, writes, context);
}

// Authorization over the real adapter of `store`; `call` runs one service call off the owner
// thread. The fakes are the TWITCH-001 ones (fixture.hpp); the authority is the store's.
struct Composed {
    explicit Composed(Store &s) : store(s) { make(); }
    void make() {
        auth.reset();
        auth = std::make_unique<Authorization>(http, clock, states, *store.adapter, store.authority,
                                               observer, audit);
    }
    template <class Call> auto call(Call c) {
        auto out = off_owner([&] { return c(*auth); });
        require(out.has_value(), "Authorization call returns");
        return std::move(*out);
    }
    // A clean app-token probe of `client` (state §4 Probe).
    void probe(const std::string &client = "cid-A") {
        http.reply(Endpoint::token, 200, json({{"access_token", "\"app-1\""}}));
        http.reply(Endpoint::validate, 200,
                   json({{"client_id", "\"" + client + "\""},
                         {"login", "null"},
                         {"scopes", "[]"},
                         {"user_id", "null"},
                         {"expires_in", "5011271"}}));
    }
    // A stored `02` grant validated as stored when start() runs (Harness::start_healthy).
    void healthy(Slot slot, const GrantFields &g) {
        store.seed(slot, grant_bytes(g));
        http.validate_by_token[g.access] = HttpResponse{200,
                                                        {},
                                                        json({{"client_id", "\"cid-A\""},
                                                              {"login", "\"" + g.login + "\""},
                                                              {"scopes", "[]"},
                                                              {"user_id", "\"" + g.user_id + "\""},
                                                              {"expires_in", "5011271"}})};
    }
    Outcome<ApplicationGuidance> submit(std::string client = "cid-A",
                                        std::string secret = "sec-1") {
        return call([&](Authorization &a) {
            return a.submit_application(binding(), client, bytes_of(secret), context());
        });
    }
    Store &store;
    FakeHttp http;
    FakeClock clock;
    FakeStateSource states;
    RecordingObserver observer;
    RecordingAudit audit;
    std::unique_ptr<Authorization> auth;
};

inline bool same_fact(const AuditFact &f, Operation op, std::string_view principal,
                      std::string_view decision, std::optional<GrantRole> role,
                      AuditOutcome outcome) {
    return f.operation == op && f.principal_ref == principal && f.decision_ref == decision &&
           f.role == role && f.outcome == outcome;
}
} // namespace twitch_audit
