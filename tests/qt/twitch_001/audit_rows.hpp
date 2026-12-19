// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #963 rows on real SQLite (case-table-draft.md A, B, M; twitch-management-audit-v1.md §2-§5,
// §9 X1-X20; advisor 963.4, 963.5). Each function is the body of one TwitchSqliteStore slot
// (sqlite_store_tests.cpp); `head` is a copy template that the production fresh-store entry took
// to its head, `v16` the #333 v16 template (below the audit head). Expected rows come from the
// contract's tables, never from code. "No row" reads the relation and finds it empty; "no
// credential change" compares the whole credential table read by the independent reader.
#include "audit_fixture.hpp"
#include "flows.hpp"
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace twitch_audit_rows {
using namespace twitch_audit;
namespace wf = subathon::server::testing;

inline const Bytes app_v1 = application_bytes("cid-A", "sec-1");
inline const Bytes broadcaster_02 = grant_bytes(v4_fields());
inline Bytes bot_01(std::uint64_t generation = 3) {
    auto g = v3_fields();
    g.generation = generation;
    return grant_bytes(g);
}
inline const QList<QStringList> none{};
inline std::optional<GrantRole> role_of(int r) {
    return r == 0 ? std::nullopt : std::optional(static_cast<GrantRole>(r));
}
inline std::optional<AuthorizationIntent> intent_of(int i) {
    return i < 0 ? std::nullopt : std::optional(static_cast<AuthorizationIntent>(i));
}
inline std::string_view operation_tag(Operation op) {
    return op == Operation::configure_application ? "configure_application"
           : op == Operation::link_grant          ? "link_grant"
                                                  : "disconnect_grant";
}
inline std::optional<std::string_view> role_tag(std::optional<GrantRole> role) {
    if (!role)
        return std::nullopt;
    return *role == GrantRole::broadcaster ? "broadcaster" : "bot";
}
inline Slot slot_of(std::optional<GrantRole> role) {
    return !role                             ? Slot::application
           : *role == GrantRole::broadcaster ? Slot::broadcaster
                                             : Slot::bot;
}
// A raw unit through the writer: one audit row (the M5 ordinal seeds). False when it did not
// commit (for example, the relation is absent); the row then fails on its own seed check.
inline bool seed_row(Store &s, std::string_view conn, qint64 ordinal) {
    const auto sql = QString("INSERT INTO main.subathon_twitch_management_audit VALUES "
                             "(%1,%2,%3,'disconnect_grant',%4,%5,'bot','grant_disconnected')")
                         .arg(blob(installation), blob(conn), QString::number(ordinal),
                              blob("acct-1"), blob("seed-1"));
    const auto work =
        s.unit([sql](const srv::SqliteWorkSession &session) { (void)session.execute({sql, {}}); });
    return work.transaction == srv::TransactionOutcome::committed;
}
inline QStringList seeded(std::string_view conn, qint64 ordinal) {
    return tokens({std::string(installation), std::string(conn), ordinal, "disconnect_grant",
                   "acct-1", "seed-1", "bot", "grant_disconnected"});
}

// X1 (A1 store part, M5): a session configure unit lands its write and exactly the §2 row with
// the in-unit decision's references; the reopened store holds both.
inline void x1_session_configure(const QString &head) {
    Store s(head);
    const auto out =
        manage(s, {guard(Slot::application, nullptr)}, {put(Slot::application, app_v1)},
               session_ctx(Operation::configure_application, std::nullopt, true));
    QCOMPARE(out.result, StageResult::committed);
    QVERIFY(out.decision && out.decision->decision_ref == "in-1");
    QCOMPARE(s.authority.in_unit_calls.load(), 1);
    QCOMPARE(s.authority.seen_operation, Operation::configure_application);
    QVERIFY(s.authority.seen_fresh);
    const auto want =
        expected({session_row("configure_application", std::nullopt, "application_configured")});
    QVERIFY(audit_rows(s.path) == want);
    s.reopen();
    QVERIFY(audit_rows(s.path) == want);
    QCOMPARE(s.peek(Slot::application).bytes, app_v1);
}

// X5, X6, X8 (§3 table, §4 steps 3-9): link, replace and disconnect rows per role; the
// recorded intent selects grant_linked or grant_replaced.
inline void x5_session_grant_rows_data() {
    QTest::addColumn<int>("op");
    QTest::addColumn<int>("role");
    QTest::addColumn<int>("intent");
    QTest::addColumn<QString>("outcome");
    QTest::newRow("link_broadcaster") << 1 << 1 << 0 << "grant_linked";
    QTest::newRow("link_bot") << 1 << 2 << 0 << "grant_linked";
    QTest::newRow("replace_broadcaster") << 1 << 1 << 1 << "grant_replaced";
    QTest::newRow("replace_bot") << 1 << 2 << 1 << "grant_replaced";
    QTest::newRow("disconnect_broadcaster") << 2 << 1 << -1 << "grant_disconnected";
    QTest::newRow("disconnect_bot") << 2 << 2 << -1 << "grant_disconnected";
}
inline void x5_session_grant_rows(const QString &head) {
    QFETCH(int, op);
    QFETCH(int, role);
    QFETCH(int, intent);
    QFETCH(QString, outcome);
    const auto operation = static_cast<Operation>(op);
    Store s(head);
    s.authority.unit = decided("in-1", operation, role_of(role));
    const auto slot = slot_of(role_of(role));
    const auto value = role == 2 ? bot_01() : broadcaster_02;
    const auto out = manage(s, {guard(slot, nullptr)}, {put(slot, value)},
                            session_ctx(operation, role_of(role), false, intent_of(intent)));
    QCOMPARE(out.result, StageResult::committed);
    QVERIFY(out.decision && out.decision->decision_ref == "in-1");
    QVERIFY(!s.authority.seen_fresh);
    const auto tag = outcome.toStdString();
    QVERIFY(audit_rows(s.path) ==
            expected({session_row(operation_tag(operation), role_tag(role_of(role)), tag)}));
    QCOMPARE(s.peek(slot).bytes, value);
}

// X11, A15 (§3 "Provenance", §4 step 3): a console unit makes no authority call, carries no
// decision and records the two console constants.
inline void x11_console_rows_data() {
    QTest::addColumn<int>("op");
    QTest::addColumn<int>("role");
    QTest::addColumn<int>("intent");
    QTest::addColumn<QString>("outcome");
    QTest::newRow("configure") << 0 << 0 << -1 << "application_configured";
    QTest::newRow("link_broadcaster") << 1 << 1 << 0 << "grant_linked";
    QTest::newRow("replace_broadcaster") << 1 << 1 << 1 << "grant_replaced";
}
inline void x11_console_rows(const QString &head) {
    QFETCH(int, op);
    QFETCH(int, role);
    QFETCH(int, intent);
    QFETCH(QString, outcome);
    const auto operation = static_cast<Operation>(op);
    Store s(head);
    const auto slot = slot_of(role_of(role));
    const auto out = manage(s, {guard(slot, nullptr)}, {put(slot, app_v1)},
                            console_ctx(operation, role_of(role), intent_of(intent)));
    QCOMPARE(out.result, StageResult::committed);
    QVERIFY(!out.decision);
    QCOMPARE(s.authority.in_unit_calls.load(), 0);
    const auto tag = outcome.toStdString();
    QVERIFY(audit_rows(s.path) ==
            expected({console_row(operation_tag(operation), role_tag(role_of(role)), tag)}));
}

// X9, A12, B18 (§2 "Key"): two accepted units with equal facts are two rows; a restart replays
// nothing; another connector scope of the same installation starts at ordinal 1.
inline void x9_equal_units_and_scopes(const QString &head) {
    Store s(head);
    s.authority.unit = decided("in-1", Operation::disconnect_grant, GrantRole::bot);
    const auto ctx = session_ctx(Operation::disconnect_grant, GrantRole::bot, false);
    const auto first = bot_01();
    QCOMPARE(manage(s, {guard(Slot::bot, nullptr)}, {put(Slot::bot, first)}, ctx).result,
             StageResult::committed);
    QCOMPARE(manage(s, {guard(Slot::bot, &first)}, {put(Slot::bot, bot_01(4))}, ctx).result,
             StageResult::committed);
    auto want = expected({session_row("disconnect_grant", "bot", "grant_disconnected", 1),
                          session_row("disconnect_grant", "bot", "grant_disconnected", 2)});
    QVERIFY(audit_rows(s.path) == want);
    s.reopen();
    QVERIFY(audit_rows(s.path) == want);
    SqliteGrantStore other(*s.writer, *s.key, std::string(installation), "twitch-alt", s.authority);
    QCOMPARE(manage(other, {guard(Slot::bot, nullptr)}, {put(Slot::bot, first)}, ctx).result,
             StageResult::committed);
    auto alt = session_row("disconnect_grant", "bot", "grant_disconnected", 1);
    alt.conn = "twitch-alt";
    want.prepend(tokens(alt)); // "twitch-alt" sorts before "twitch-main"
    QVERIFY(audit_rows(s.path) == want);
}

// X16, M5 (§4 step 6): the next ordinal is the scope's highest plus one; at the maximum the unit
// rolls back with no write and no row, and another scope is unaffected.
inline void x16_ordinal_edges_data() {
    QTest::addColumn<qint64>("highest");
    QTest::newRow("after_gap") << qint64(5);
    QTest::newRow("at_maximum") << qint64(9223372036854775807);
}
inline void x16_ordinal_edges(const QString &head) {
    QFETCH(qint64, highest);
    Store s(head);
    QVERIFY2(seed_row(s, connector, highest), "The seed row commits");
    const auto before = credential_rows(s.path);
    const auto ctx = session_ctx(Operation::configure_application, std::nullopt, true);
    const auto out =
        manage(s, {guard(Slot::application, nullptr)}, {put(Slot::application, app_v1)}, ctx);
    if (highest != 9223372036854775807) {
        QCOMPARE(out.result, StageResult::committed);
        QVERIFY(audit_rows(s.path) ==
                (QList<QStringList>{seeded(connector, highest),
                                    tokens(session_row("configure_application", std::nullopt,
                                                       "application_configured", highest + 1))}));
        return;
    }
    QCOMPARE(out.result, StageResult::rolled_back);
    QCOMPARE(credential_rows(s.path), before);
    QVERIFY(audit_rows(s.path) == QList<QStringList>{seeded(connector, highest)});
    SqliteGrantStore other(*s.writer, *s.key, std::string(installation), "twitch-alt", s.authority);
    QCOMPARE(
        manage(other, {guard(Slot::application, nullptr)}, {put(Slot::application, app_v1)}, ctx)
            .result,
        StageResult::committed);
    auto alt = session_row("configure_application", std::nullopt, "application_configured", 1);
    alt.conn = "twitch-alt";
    QVERIFY(audit_rows(s.path) == (QList<QStringList>{tokens(alt), seeded(connector, highest)}));
}

// X17, A6, M5, B13 (§5 constraint error of the row insert; 963.4 points 2 and 3): a trigger
// created only in this disposable copy makes the row insert fail, before it or after it. The
// unit rolls back: neither the credential nor the row.
inline void x17_insert_failure_data() {
    QTest::addColumn<QString>("when");
    QTest::newRow("before_insert") << "BEFORE";
    QTest::newRow("after_insert") << "AFTER";
}
inline void x17_insert_failure(const QString &head) {
    QFETCH(QString, when);
    Store s(head);
    const auto before = credential_rows(s.path);
    QVERIFY2(raw_exec(s.path, "CREATE TRIGGER main.t963_insert_fails " + when +
                                  " INSERT ON subathon_twitch_management_audit BEGIN "
                                  "SELECT RAISE(ABORT,'synthetic insert failure'); END"),
             "Trigger created in the disposable copy only");
    const auto out =
        manage(s, {guard(Slot::application, nullptr)}, {put(Slot::application, app_v1)},
               session_ctx(Operation::configure_application, std::nullopt, true));
    QCOMPARE(out.result, StageResult::rolled_back);
    QCOMPARE(credential_rows(s.path), before);
    QVERIFY(audit_rows(s.path) == none);
}

// B13 (§5 budget refusal of stage_put): rolled_back, neither the credential nor a row.
inline void b13_put_budget(const QString &head) {
    srv::StorageLimits limits;
    limits.bound_value_bytes = 2048;
    Store s(head, limits);
    auto big = v3_fields();
    big.state = 2;
    big.access = std::string(4000, 'a');
    s.authority.unit = decided("in-1", Operation::link_grant, GrantRole::bot);
    const auto out = manage(
        s, {guard(Slot::bot, nullptr)}, {put(Slot::bot, grant_bytes(big))},
        session_ctx(Operation::link_grant, GrantRole::bot, false, AuthorizationIntent::link));
    QCOMPARE(out.result, StageResult::rolled_back);
    QVERIFY(credential_rows(s.path).isEmpty());
    QVERIFY(audit_rows(s.path) == none);
}

// B16, X12 (C1; 963.4 point 3): a management unit whose COMMIT landed but whose acknowledgement
// was lost is writer_terminal, and the restarted store holds both the credential and its one
// row; a lost ROLLBACK acknowledgement of a rolled-back unit holds neither.
inline void b16_lost_acknowledgements_data() {
    QTest::addColumn<bool>("commit");
    QTest::newRow("commit_landed") << true;
    QTest::newRow("rollback_landed") << false;
}
inline void b16_lost_acknowledgements(const QString &head) {
    QFETCH(bool, commit);
    srv::StorageLimits limits;
    if (!commit)
        limits.bound_value_bytes = 2048;
    Store s(head, limits);
    QCOMPARE(wf::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                 *s.writer, commit ? wf::WorkControlFault::lose_next_commit_ack
                                   : wf::WorkControlFault::lose_next_rollback_ack),
             srv::StorageError::none);
    auto value = app_v1;
    if (!commit)
        value = application_bytes("cid-A", std::string(4000, 's'));
    const auto out = manage(s, {guard(Slot::application, nullptr)}, {put(Slot::application, value)},
                            session_ctx(Operation::configure_application, std::nullopt, true));
    QCOMPARE(out.result, StageResult::writer_terminal);
    s.restart();
    if (commit) {
        QCOMPARE(s.peek(Slot::application).bytes, app_v1);
        QVERIFY(audit_rows(s.path) == expected({session_row("configure_application", std::nullopt,
                                                            "application_configured")}));
    } else {
        QCOMPARE(s.peek(Slot::application).kind, 1);
        QVERIFY(audit_rows(s.path) == none);
    }
}

// B12, B14, B15 (§4 step 0, §5): stage()'s refusals before any unit (owner thread, unnamed
// slot, empty write) are writer_terminal; a writer that was never opened is writer_unavailable
// (§5 "as the matrix, C333-ADM"; W4); a throwing in-unit authority is writer_terminal. No row,
// no credential change.
inline void b12_refusals_data() {
    QTest::addColumn<QString>("variant");
    for (const auto *v :
         {"owner_thread", "unnamed_slot", "empty_write", "never_opened", "throwing_authority"})
        QTest::newRow(v) << v;
}
inline void b12_refusals(const QString &head) {
    QFETCH(QString, variant);
    Store s(head, {}, variant != "never_opened");
    const auto before = credential_rows(s.path);
    auto writes = std::vector<SlotWrite>{put(Slot::application, app_v1)};
    const Bytes empty;
    if (variant == "unnamed_slot")
        writes = {put(Slot::app_token, app_v1)};
    if (variant == "empty_write")
        writes = {put(Slot::application, empty)};
    s.authority.throw_in_unit = variant == "throwing_authority";
    const auto ctx = session_ctx(Operation::configure_application, std::nullopt, true);
    StageResult expected_result = StageResult::writer_terminal;
    StageResult got{};
    if (variant == "owner_thread") {
        got = s.adapter->stage_management({}, writes, ctx).result;
    } else if (variant == "never_opened") {
        expected_result = StageResult::writer_unavailable;
        got = manage(s, {}, writes, ctx).result;
    } else {
        got = manage(s, {}, writes, ctx).result;
    }
    QCOMPARE(got, expected_result);
    if (variant != "throwing_authority")
        QCOMPARE(s.authority.in_unit_calls.load(), 0);
    QCOMPARE(credential_rows(s.path), before);
    QVERIFY(audit_rows(s.path) == none);
}

// B12 (§5 "admission refusals ... as the matrix, C333-ADM"; W7): with pending_batches 1 kept
// full by a completion chain, a management call never starts: not_started, no authority call, no
// write, no row; once the queue drains the same call commits with its one row.
inline void b12_queue_full(const QString &head) {
    srv::StorageLimits limits;
    limits.pending_batches = 1;
    Store s(head, limits);
    auto keep = std::make_shared<bool>(true), drained = std::make_shared<bool>(false);
    auto chain = std::make_shared<std::function<void()>>();
    auto *writer = s.writer.get();
    *chain = [writer, keep, drained, chain] {
        if (!*keep)
            *drained = true;
        else
            QVERIFY(writer->enqueue_work([](srv::SqliteWorkContext) { return QVariant(1); },
                                         [chain](srv::SqliteWorkResult) { (*chain)(); }) ==
                    srv::StorageError::none);
    };
    (*chain)();
    const auto before = credential_rows(s.path);
    const auto ctx = session_ctx(Operation::configure_application, std::nullopt, true);
    const auto refused =
        manage(s, {guard(Slot::application, nullptr)}, {put(Slot::application, app_v1)}, ctx);
    *keep = false;
    QVERIFY(QTest::qWaitFor([drained] { return *drained; }, timeout));
    *chain = {}; // the last completion has run: breaks the cycle
    QCOMPARE(refused.result, StageResult::not_started);
    QCOMPARE(s.authority.in_unit_calls.load(), 0);
    QCOMPARE(credential_rows(s.path), before);
    QVERIFY(audit_rows(s.path) == none);
    QCOMPARE(manage(s, {guard(Slot::application, nullptr)}, {put(Slot::application, app_v1)}, ctx)
                 .result,
             StageResult::committed);
    QVERIFY(audit_rows(s.path) == expected({session_row("configure_application", std::nullopt,
                                                        "application_configured")}));
}

// B11 (§4 steps 3, 5; C333-ORDER): a differing guard is stale, a denied in-unit check denied,
// and denied wins over stale. No row, no credential change.
inline void b11_stale_and_denied_data() {
    QTest::addColumn<bool>("differs");
    QTest::addColumn<bool>("denies");
    QTest::newRow("stale") << true << false;
    QTest::newRow("denied") << false << true;
    QTest::newRow("denied_and_stale") << true << true;
}
inline void b11_stale_and_denied(const QString &head) {
    QFETCH(bool, differs);
    QFETCH(bool, denies);
    Store s(head);
    s.seed(Slot::application, app_v1);
    const auto before = credential_rows(s.path);
    if (denies)
        s.authority.unit.reset();
    const auto out = manage(s, {guard(Slot::application, differs ? nullptr : &app_v1)},
                            {put(Slot::application, application_bytes("cid-A", "sec-2"))},
                            session_ctx(Operation::configure_application, std::nullopt, true));
    QCOMPARE(out.result, denies ? StageResult::denied : StageResult::stale);
    QCOMPARE(credential_rows(s.path), before);
    QVERIFY(audit_rows(s.path) == none);
}

// B19, X14 (§4 step 4, §2 bound, §3 collision rule; refusal sweep 963.5): one invalid field of
// the in-unit decision per row, everything else valid. writer_terminal before any write.
inline void b19_decision_shape_data() {
    QTest::addColumn<QByteArray>("account");         // binding and decision account_ref
    QTest::addColumn<QByteArray>("decided_account"); // decision account_ref
    QTest::addColumn<QByteArray>("session");         // decision session_ref
    QTest::addColumn<int>("op");                     // decision operation
    QTest::addColumn<int>("role");                   // decision role
    QTest::addColumn<QByteArray>("decision");        // decision_ref
    const QByteArray a("acct-1"), s1("S1"), in1("in-1");
    QTest::newRow("other_account") << a << QByteArray("acct-2") << s1 << 0 << 0 << in1;
    QTest::newRow("other_session") << a << a << QByteArray("S2") << 0 << 0 << in1;
    QTest::newRow("other_operation") << a << a << s1 << 1 << 0 << in1;
    QTest::newRow("other_role") << a << a << s1 << 0 << 2 << in1;
    QTest::newRow("decision_ref_empty") << a << a << s1 << 0 << 0 << QByteArray();
    QTest::newRow("decision_ref_4097") << a << a << s1 << 0 << 0 << QByteArray(4097, 'd');
    QTest::newRow("account_ref_empty") << QByteArray() << QByteArray() << s1 << 0 << 0 << in1;
    QTest::newRow("account_ref_4097")
        << QByteArray(4097, 'a') << QByteArray(4097, 'a') << s1 << 0 << 0 << in1;
    QTest::newRow("account_ref_console_operator")
        << QByteArray("console-operator") << QByteArray("console-operator") << s1 << 0 << 0 << in1;
    QTest::newRow("account_ref_console_entitlement")
        << QByteArray("console-entitlement") << QByteArray("console-entitlement") << s1 << 0 << 0
        << in1;
    QTest::newRow("decision_ref_console_operator")
        << a << a << s1 << 0 << 0 << QByteArray("console-operator");
    QTest::newRow("decision_ref_console_entitlement")
        << a << a << s1 << 0 << 0 << QByteArray("console-entitlement");
}
inline void b19_decision_shape(const QString &head) {
    QFETCH(QByteArray, account);
    QFETCH(QByteArray, decided_account);
    QFETCH(QByteArray, session);
    QFETCH(int, op);
    QFETCH(int, role);
    QFETCH(QByteArray, decision);
    Store s(head);
    const auto before = credential_rows(s.path);
    s.authority.unit =
        ManagementDecision{static_cast<Operation>(op), role_of(role), decided_account.toStdString(),
                           session.toStdString(), decision.toStdString()};
    auto ctx = session_ctx(Operation::configure_application, std::nullopt, true);
    std::get<UnitAuthority>(ctx.unit).binding.account_ref = account.toStdString();
    const auto out =
        manage(s, {guard(Slot::application, nullptr)}, {put(Slot::application, app_v1)}, ctx);
    QCOMPARE(out.result, StageResult::writer_terminal);
    QCOMPARE(credential_rows(s.path), before);
    QVERIFY(audit_rows(s.path) == none);
}

// X15, B19 accepted controls: in-unit references of 1 and 4096 bytes are stored as exact bytes.
inline void b19_decision_bounds_accepted_data() {
    QTest::addColumn<QByteArray>("account");
    QTest::addColumn<QByteArray>("decision");
    QTest::newRow("account_1") << QByteArray("a") << QByteArray("in-1");
    QTest::newRow("account_4096") << QByteArray(4096, 'a') << QByteArray("in-1");
    QTest::newRow("decision_1") << QByteArray("acct-1") << QByteArray("d");
    QTest::newRow("decision_4096") << QByteArray("acct-1") << QByteArray(4096, 'd');
}
inline void b19_decision_bounds_accepted(const QString &head) {
    QFETCH(QByteArray, account);
    QFETCH(QByteArray, decision);
    Store s(head);
    s.authority.unit = ManagementDecision{Operation::configure_application, std::nullopt,
                                          account.toStdString(), "S1", decision.toStdString()};
    auto ctx = session_ctx(Operation::configure_application, std::nullopt, true);
    std::get<UnitAuthority>(ctx.unit).binding.account_ref = account.toStdString();
    const auto out =
        manage(s, {guard(Slot::application, nullptr)}, {put(Slot::application, app_v1)}, ctx);
    QCOMPARE(out.result, StageResult::committed);
    auto row = session_row("configure_application", std::nullopt, "application_configured", 1,
                           decision.toStdString());
    row.principal = account.toStdString();
    QVERIFY(audit_rows(s.path) == expected({row}));
}

// X15, B19 (§4 step 0, §2 bound): the adapter's installation_ref and connector_ref. Empty or
// 4097 bytes: writer_terminal before any unit; 1 and 4096 bytes: stored as exact bytes.
inline void b19_adapter_refs_data() {
    QTest::addColumn<QByteArray>("inst");
    QTest::addColumn<QByteArray>("conn");
    QTest::addColumn<bool>("accepted");
    const QByteArray i("inst-1"), c("twitch-main");
    QTest::newRow("installation_empty") << QByteArray() << c << false;
    QTest::newRow("installation_4097") << QByteArray(4097, 'i') << c << false;
    QTest::newRow("connector_empty") << i << QByteArray() << false;
    QTest::newRow("connector_4097") << i << QByteArray(4097, 'c') << false;
    QTest::newRow("installation_1") << QByteArray("i") << c << true;
    QTest::newRow("installation_4096") << QByteArray(4096, 'i') << c << true;
    QTest::newRow("connector_1") << i << QByteArray("c") << true;
    QTest::newRow("connector_4096") << i << QByteArray(4096, 'c') << true;
}
inline void b19_adapter_refs(const QString &head) {
    QFETCH(QByteArray, inst);
    QFETCH(QByteArray, conn);
    QFETCH(bool, accepted);
    Store s(head);
    const auto before = credential_rows(s.path);
    SqliteGrantStore adapter(*s.writer, *s.key, inst.toStdString(), conn.toStdString(),
                             s.authority);
    const auto out =
        manage(adapter, {guard(Slot::application, nullptr)}, {put(Slot::application, app_v1)},
               session_ctx(Operation::configure_application, std::nullopt, true));
    if (!accepted) {
        QCOMPARE(out.result, StageResult::writer_terminal);
        QCOMPARE(s.authority.in_unit_calls.load(), 0);
        QCOMPARE(credential_rows(s.path), before);
        QVERIFY(audit_rows(s.path) == none);
        return;
    }
    QCOMPARE(out.result, StageResult::committed);
    auto row = session_row("configure_application", std::nullopt, "application_configured");
    row.inst = inst.toStdString();
    row.conn = conn.toStdString();
    QVERIFY(audit_rows(s.path) == expected({row}));
}

// Refusal sweep (963.5; §3 table and console rule, §4 step 0): one context field out of shape
// per row. writer_terminal before any unit: no authority call, no row, no credential change.
// kind 0 = UnitAuthority, 1 = ConsoleUnit; role 0 = none, 1 broadcaster, 2 bot, other values
// outside the enumerators; intent -1 = absent, 0 link, 1 replace_account.
inline void sweep_context_shape_data() {
    QTest::addColumn<int>("kind");
    QTest::addColumn<int>("op");
    QTest::addColumn<int>("role");
    QTest::addColumn<int>("intent");
    struct R {
        const char *name;
        int kind, op, role, intent;
    };
    for (const auto &r : std::initializer_list<R>{{"session_configure_broadcaster", 0, 0, 1, -1},
                                                  {"session_configure_bot", 0, 0, 2, -1},
                                                  {"session_configure_intent_link", 0, 0, 0, 0},
                                                  {"session_configure_intent_replace", 0, 0, 0, 1},
                                                  {"session_link_no_role", 0, 1, 0, 0},
                                                  {"session_link_no_intent", 0, 1, 1, -1},
                                                  {"session_link_role_0", 0, 1, -100, 0},
                                                  {"session_link_role_3", 0, 1, 3, 0},
                                                  {"session_disconnect_no_role", 0, 2, 0, -1},
                                                  {"session_disconnect_intent_link", 0, 2, 2, 0},
                                                  {"session_disconnect_intent_replace", 0, 2, 2, 1},
                                                  {"session_operation_3", 0, 3, 0, -1},
                                                  {"console_configure_broadcaster", 1, 0, 1, -1},
                                                  {"console_configure_bot", 1, 0, 2, -1},
                                                  {"console_configure_intent_link", 1, 0, 0, 0},
                                                  {"console_link_no_role", 1, 1, 0, 0},
                                                  {"console_link_bot", 1, 1, 2, 0},
                                                  {"console_link_no_intent", 1, 1, 1, -1},
                                                  {"console_disconnect_no_role", 1, 2, 0, -1},
                                                  {"console_disconnect_broadcaster", 1, 2, 1, -1},
                                                  {"console_disconnect_bot", 1, 2, 2, -1},
                                                  {"console_operation_3", 1, 3, 0, -1}})
        QTest::newRow(r.name) << r.kind << r.op << r.role << r.intent;
}
inline void sweep_context_shape(const QString &head) {
    QFETCH(int, kind);
    QFETCH(int, op);
    QFETCH(int, role);
    QFETCH(int, intent);
    // role -100 is the raw value 0 of GrantRole, which no enumerator names.
    const std::optional<GrantRole> r =
        role == -100 ? std::optional(static_cast<GrantRole>(0)) : role_of(role);
    const auto operation = static_cast<Operation>(op);
    Store s(head);
    const auto before = credential_rows(s.path);
    const auto ctx = kind == 0 ? session_ctx(operation, r, false, intent_of(intent))
                               : console_ctx(operation, r, intent_of(intent));
    const auto out = manage(s, {guard(Slot::broadcaster, nullptr)},
                            {put(Slot::broadcaster, broadcaster_02)}, ctx);
    QCOMPARE(out.result, StageResult::writer_terminal);
    QCOMPARE(s.authority.in_unit_calls.load(), 0);
    QCOMPARE(credential_rows(s.path), before);
    QVERIFY(audit_rows(s.path) == none);
}

// M5 (§7 C4 DDL, CAT relation checks): through the independent connection, a valid row inserts;
// each row below changes exactly one column (or, for the tuple rows, the operation/role/outcome
// combination) and is rejected, leaving the relation as it was; a second row with the same key
// is rejected. The accepted rows are the bounds 1 and 4096, the maximum ordinal and a null role
// for configure_application.
inline QString audit_insert(const QStringList &values) {
    return "INSERT INTO main.subathon_twitch_management_audit VALUES(" + values.join(',') + ")";
}
inline QStringList valid_values() {
    return {blob("inst-1"), blob("twitch-main"), "1",         text("disconnect_grant"),
            blob("acct-1"), blob("in-1"),        text("bot"), text("grant_disconnected")};
}
inline QString blob_of(qsizetype n) { return blob(std::string(std::size_t(n), 'r')); }
inline void m5_relation_checks_data() {
    QTest::addColumn<int>("column"); // -1: the whole operation/role/outcome tuple
    QTest::addColumn<QString>("value");
    QTest::addColumn<bool>("accepted");
    const QStringList refs{"installation_ref", "connector_ref", "", "",
                           "principal_ref",    "decision_ref"};
    for (const int c : {0, 1, 4, 5}) {
        const auto name = refs[c].toLatin1();
        QTest::newRow((name + "_empty").constData()) << c << "X''" << false;
        QTest::newRow((name + "_4097").constData()) << c << blob_of(4097) << false;
        QTest::newRow((name + "_text").constData()) << c << "'r'" << false;
        QTest::newRow((name + "_null").constData()) << c << "NULL" << false;
        QTest::newRow((name + "_integer").constData()) << c << "7" << false;
        QTest::newRow((name + "_1").constData()) << c << blob_of(1) << true;
        QTest::newRow((name + "_4096").constData()) << c << blob_of(4096) << true;
    }
    QTest::newRow("ordinal_0") << 2 << "0" << false;
    QTest::newRow("ordinal_negative") << 2 << "-1" << false;
    QTest::newRow("ordinal_text") << 2 << "'1'" << false;
    QTest::newRow("ordinal_real") << 2 << "1.5" << false;
    QTest::newRow("ordinal_null") << 2 << "NULL" << false;
    QTest::newRow("ordinal_maximum") << 2 << "9223372036854775807" << true;
    QTest::newRow("operation_other") << 3 << text("revoke_grant") << false;
    QTest::newRow("operation_blob") << 3 << blob("disconnect_grant") << false;
    QTest::newRow("operation_null") << 3 << "NULL" << false;
    QTest::newRow("role_other") << 6 << text("owner") << false;
    QTest::newRow("role_blob") << 6 << blob("bot") << false;
    QTest::newRow("role_broadcaster") << 6 << text("broadcaster") << true;
    QTest::newRow("outcome_other") << 7 << text("grant_revoked") << false;
    QTest::newRow("outcome_blob") << 7 << blob("grant_disconnected") << false;
    QTest::newRow("outcome_null") << 7 << "NULL" << false;
    // Tuples: "operation|role|outcome".
    QTest::newRow("configure_with_role")
        << -1 << "'configure_application'|'bot'|'application_configured'" << false;
    QTest::newRow("configure_grant_linked")
        << -1 << "'configure_application'|NULL|'grant_linked'" << false;
    QTest::newRow("configure_null_role")
        << -1 << "'configure_application'|NULL|'application_configured'" << true;
    QTest::newRow("link_null_role") << -1 << "'link_grant'|NULL|'grant_linked'" << false;
    QTest::newRow("link_application_configured")
        << -1 << "'link_grant'|'bot'|'application_configured'" << false;
    QTest::newRow("link_grant_disconnected")
        << -1 << "'link_grant'|'bot'|'grant_disconnected'" << false;
    QTest::newRow("link_grant_replaced") << -1 << "'link_grant'|'bot'|'grant_replaced'" << true;
    QTest::newRow("disconnect_null_role")
        << -1 << "'disconnect_grant'|NULL|'grant_disconnected'" << false;
    QTest::newRow("disconnect_grant_linked")
        << -1 << "'disconnect_grant'|'bot'|'grant_linked'" << false;
}
inline void m5_relation_checks(const QString &head) {
    QFETCH(int, column);
    QFETCH(QString, value);
    QFETCH(bool, accepted);
    Store s(head);
    auto values = valid_values();
    QVERIFY2(raw_exec(s.path, audit_insert(values)), "The valid control row inserts");
    const auto before = audit_rows(s.path);
    values[2] = "2";
    if (column >= 0) {
        values[column] = value;
    } else {
        const auto tuple = value.split('|');
        values[3] = tuple[0], values[6] = tuple[1], values[7] = tuple[2];
    }
    QCOMPARE(raw_exec(s.path, audit_insert(values)), accepted);
    if (!accepted)
        QVERIFY(audit_rows(s.path) == before);
    else
        QCOMPARE(audit_rows(s.path)->size(), 2);
}
// M5 (§2 "Key"): a second row with the key of an existing row is rejected and changes nothing.
inline void m5_duplicate_key(const QString &head) {
    Store s(head);
    const auto values = valid_values();
    QVERIFY2(raw_exec(s.path, audit_insert(values)), "The valid control row inserts");
    const auto before = audit_rows(s.path);
    auto again = values;
    again[4] = blob("acct-2");
    QVERIFY(!raw_exec(s.path, audit_insert(again)));
    QVERIFY(audit_rows(s.path) == before);
}

// M6, X13 (§4 step 1, §5; 963.4 accepted choice): below the audit head (the #333 v16 template)
// a management unit rolls back with no write; a service unit still commits there.
inline void m6_below_head(const QString &v16) {
    Store s(v16);
    const auto out =
        manage(s, {guard(Slot::application, nullptr)}, {put(Slot::application, app_v1)},
               session_ctx(Operation::configure_application, std::nullopt, true));
    QCOMPARE(out.result, StageResult::rolled_back);
    QCOMPARE(s.peek(Slot::application).kind, 1);
    QCOMPARE(s.stage({guard(Slot::bot, nullptr)}, {put(Slot::bot, bot_01())}).result,
             StageResult::committed);
}

// ---- Authorization over the real store (C1, C2; §4 "Authorization builds the context") ----

inline std::string state_of(const Outcome<std::string> &url) {
    const auto *u = std::get_if<std::string>(&url);
    if (!u || u->find('?') == std::string::npos)
        return {};
    return param(decode_params(std::string_view(*u).substr(u->find('?') + 1)), "state")
        .value_or("");
}
inline void link_replies(Composed &c, const std::string &user, const std::string &login,
                         const std::string &access = "at-1", const std::string &refresh = "rt-1") {
    c.http.reply(
        Endpoint::token, 200,
        json({{"access_token", "\"" + access + "\""}, {"refresh_token", "\"" + refresh + "\""}}));
    c.http.reply(Endpoint::validate, 200,
                 json({{"client_id", "\"cid-A\""},
                       {"login", "\"" + login + "\""},
                       {"scopes", "[]"},
                       {"user_id", "\"" + user + "\""},
                       {"expires_in", "5011271"}}));
}
inline void decide(Store &s, Operation op, std::optional<GrantRole> role) {
    s.authority.pre = decided("pre-1", op, role);
    s.authority.unit = decided("in-1", op, role);
}

// A1, X1: first setup through Authorization: the row holds the in-unit decision's references
// (in-1, never the pre-check's pre-1) and the one fact equals it.
inline void a1_composed_first_setup(const QString &head) {
    Store s(head);
    Composed c(s);
    c.call([](Authorization &a) { return (a.start(), 0); });
    c.probe();
    QVERIFY(std::holds_alternative<ApplicationGuidance>(c.submit()));
    const auto rows = audit_rows(s.path);
    QVERIFY(rows == expected({session_row("configure_application", std::nullopt,
                                          "application_configured")}));
    QCOMPARE(c.audit.facts.size(), 1u);
    QVERIFY(same_fact(c.audit.facts[0], Operation::configure_application, "acct-1", "in-1",
                      std::nullopt, AuditOutcome::application_configured));
    for (const auto &cell : rows->front())
        QVERIFY(!cell.contains(blob("pre-1").mid(2).chopped(1)));
}

// A4, X2: a credential change that rewrites both grants is one unit and one row.
inline void a4_composed_change_data() {
    QTest::addColumn<QString>("client");
    QTest::addColumn<QString>("secret");
    QTest::newRow("new_secret") << "cid-A" << "sec-2";
    QTest::newRow("new_client_id") << "cid-B" << "sec-1";
}
inline void a4_composed_change(const QString &head) {
    QFETCH(QString, client);
    QFETCH(QString, secret);
    Store s(head);
    s.seed(Slot::application, app_v1);
    Composed c(s);
    c.healthy(Slot::broadcaster, broadcaster_u100);
    c.healthy(Slot::bot, bot_u200);
    c.call([](Authorization &a) { return (a.start(), 0); });
    c.probe(client.toStdString());
    QVERIFY(std::holds_alternative<ApplicationGuidance>(
        c.submit(client.toStdString(), secret.toStdString())));
    QVERIFY(audit_rows(s.path) == expected({session_row("configure_application", std::nullopt,
                                                        "application_configured")}));
    QCOMPARE(c.audit.facts.size(), 1u);
    for (const auto slot : {Slot::broadcaster, Slot::bot}) {
        const auto grant = parse_grant(s.peek(slot).bytes);
        QVERIFY(grant && grant->state == 3 && grant->generation == 2);
    }
}

// A2, A3, A5 (X3, X4): refused setup or change and the identical pair leave no row and no fact.
inline void a5_composed_zero_rows_data() {
    QTest::addColumn<QString>("variant");
    for (const auto *v : {"identical_pair", "precheck_denied", "in_unit_denied", "probe_failed"})
        QTest::newRow(v) << v;
}
inline void a5_composed_zero_rows(const QString &head) {
    QFETCH(QString, variant);
    Store s(head);
    if (variant == "identical_pair")
        s.seed(Slot::application, app_v1);
    if (variant == "precheck_denied")
        s.authority.pre.reset();
    if (variant == "in_unit_denied")
        s.authority.unit.reset();
    Composed c(s);
    c.call([](Authorization &a) { return (a.start(), 0); });
    if (variant != "probe_failed")
        c.probe();
    (void)c.submit();
    QVERIFY(audit_rows(s.path) == none);
    QVERIFY(c.audit.facts.empty());
}

// A7, A8 (X5, X6): begin, then a callback under the recorded intent: one row with the recorded
// binding's in-unit references; replace_account gives grant_replaced for the same user and for a
// different one.
inline void a7_composed_link_data() {
    QTest::addColumn<int>("role");
    QTest::addColumn<int>("intent");
    QTest::addColumn<QString>("outcome");
    QTest::addColumn<QString>("user");
    QTest::newRow("link_broadcaster") << 1 << 0 << "grant_linked" << "u-100";
    QTest::newRow("link_bot") << 2 << 0 << "grant_linked" << "u-200";
    QTest::newRow("replace_broadcaster_same_user") << 1 << 1 << "grant_replaced" << "u-100";
    QTest::newRow("replace_broadcaster_other_user") << 1 << 1 << "grant_replaced" << "u-101";
}
inline void a7_composed_link(const QString &head) {
    QFETCH(int, role);
    QFETCH(int, intent);
    QFETCH(QString, outcome);
    QFETCH(QString, user);
    const auto r = *role_of(role);
    Store s(head);
    s.seed(Slot::application, app_v1);
    decide(s, Operation::link_grant, r);
    Composed c(s);
    if (intent == 1)
        c.healthy(Slot::broadcaster, broadcaster_u100);
    c.call([](Authorization &a) { return (a.start(), 0); });
    const auto state = state_of(c.call([&](Authorization &a) {
        return a.begin_authorization(binding(), r, static_cast<AuthorizationIntent>(intent),
                                     context());
    }));
    QVERIFY(!state.empty());
    QVERIFY(audit_rows(s.path) == none); // begin stages nothing
    link_replies(c, user.toStdString(), r == GrantRole::bot ? "botty" : "caster");
    QVERIFY(std::holds_alternative<GrantHealth>(c.call(
        [&](Authorization &a) { return a.complete_callback({"code=c-1&state=" + state}); })));
    const auto tag = outcome.toStdString();
    QVERIFY(audit_rows(s.path) == expected({session_row("link_grant", role_tag(r), tag)}));
    QCOMPARE(c.audit.facts.size(), 1u);
}

// A9, A10 (X7): a link denied in the unit after the exchange, or whose exchange fails, leaves
// no row.
inline void a9_composed_link_zero_data() {
    QTest::addColumn<bool>("exchange_fails");
    QTest::newRow("in_unit_denied") << false;
    QTest::newRow("exchange_fails") << true;
}
inline void a9_composed_link_zero(const QString &head) {
    QFETCH(bool, exchange_fails);
    Store s(head);
    s.seed(Slot::application, app_v1);
    decide(s, Operation::link_grant, GrantRole::broadcaster);
    if (!exchange_fails)
        s.authority.unit.reset();
    Composed c(s);
    c.call([](Authorization &a) { return (a.start(), 0); });
    const auto state = state_of(c.call([](Authorization &a) {
        return a.begin_authorization(binding(), GrantRole::broadcaster, AuthorizationIntent::link,
                                     context());
    }));
    if (exchange_fails)
        c.http.reply(Endpoint::token, 400, "{}");
    else
        link_replies(c, "u-100", "caster");
    QVERIFY(std::holds_alternative<Refusal>(c.call(
        [&](Authorization &a) { return a.complete_callback({"code=c-1&state=" + state}); })));
    QVERIFY(audit_rows(s.path) == none);
    QVERIFY(c.audit.facts.empty());
}

// A11, X8: disconnect of a `02` grant commits its row before the revoke request; the revoke
// result (200, 400, 404, outcome_unknown) does not change it.
inline void a11_composed_disconnect_data() {
    QTest::addColumn<int>("status"); // 0: transport outcome_unknown
    for (const int status : {200, 400, 404, 0})
        QTest::newRow(QByteArray::number(status).constData()) << status;
}
inline void a11_composed_disconnect(const QString &head) {
    QFETCH(int, status);
    Store s(head);
    s.seed(Slot::application, app_v1);
    decide(s, Operation::disconnect_grant, GrantRole::bot);
    Composed c(s);
    c.healthy(Slot::bot, bot_u200);
    c.call([](Authorization &a) { return (a.start(), 0); });
    if (status)
        c.http.reply(Endpoint::revoke, status, "{}");
    else
        c.http.fail(Endpoint::revoke, TransportFailure::outcome_unknown);
    auto at_revoke = std::make_shared<std::optional<QList<QStringList>>>();
    const auto path = s.path;
    c.http.on_exchange = [at_revoke, path](const HttpRequest &request) {
        if (endpoint_of(request.url) == Endpoint::revoke)
            *at_revoke = audit_rows(path);
    };
    QVERIFY(std::holds_alternative<DisconnectReport>(
        c.call([](Authorization &a) { return a.disconnect(binding(), GrantRole::bot); })));
    const auto want = expected({session_row("disconnect_grant", "bot", "grant_disconnected")});
    QVERIFY(*at_revoke == want);
    QVERIFY(audit_rows(s.path) == want);
    QCOMPARE(c.audit.facts.size(), 1u);
}

// A12, X9: two accepted disconnects of a `03` grant (no token held) are two rows with equal
// facts at ordinals 1 and 2; neither sends a revoke.
inline void a12_composed_two_disconnects(const QString &head) {
    Store s(head);
    s.seed(Slot::application, app_v1);
    s.seed(Slot::bot, grant_bytes({2, 3, 3, 2, "cid-A", "u-200", "botty", "", "", 0, {}}));
    decide(s, Operation::disconnect_grant, GrantRole::bot);
    Composed c(s);
    c.call([](Authorization &a) { return (a.start(), 0); });
    for (int i = 0; i < 2; ++i)
        QVERIFY(std::holds_alternative<DisconnectReport>(
            c.call([](Authorization &a) { return a.disconnect(binding(), GrantRole::bot); })));
    QVERIFY(audit_rows(s.path) ==
            expected({session_row("disconnect_grant", "bot", "grant_disconnected", 1),
                      session_row("disconnect_grant", "bot", "grant_disconnected", 2)}));
    QCOMPARE(c.http.count(Endpoint::revoke), 0);
}

// A13, X10: a disconnect refused at the pre-check leaves no row and sends no revoke.
inline void a13_composed_disconnect_refused(const QString &head) {
    Store s(head);
    s.seed(Slot::application, app_v1);
    decide(s, Operation::disconnect_grant, GrantRole::bot);
    s.authority.pre.reset();
    Composed c(s);
    c.healthy(Slot::bot, bot_u200);
    c.call([](Authorization &a) { return (a.start(), 0); });
    QVERIFY(std::holds_alternative<Refusal>(
        c.call([](Authorization &a) { return a.disconnect(binding(), GrantRole::bot); })));
    QVERIFY(audit_rows(s.path) == none);
    QCOMPARE(c.http.count(Endpoint::revoke), 0);
}

// A14, B16, X12 (C1): the disconnect's COMMIT lands but its acknowledgement is lost: no fact,
// no revoke; after a restart the absence and the one row are both there, with no second row.
inline void a14_composed_lost_commit(const QString &head) {
    Store s(head);
    s.seed(Slot::application, app_v1);
    decide(s, Operation::disconnect_grant, GrantRole::bot);
    Composed c(s);
    c.healthy(Slot::bot, bot_u200);
    c.call([](Authorization &a) { return (a.start(), 0); });
    QCOMPARE(wf::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                 *s.writer, wf::WorkControlFault::lose_next_commit_ack),
             srv::StorageError::none);
    QVERIFY(std::holds_alternative<Refusal>(
        c.call([](Authorization &a) { return a.disconnect(binding(), GrantRole::bot); })));
    QVERIFY(c.audit.facts.empty());
    QCOMPARE(c.http.count(Endpoint::revoke), 0);
    c.auth.reset();
    s.restart();
    const auto grant = parse_grant(s.peek(Slot::bot).bytes);
    QVERIFY(grant && grant->state == 1 && grant->generation == 2);
    QVERIFY(audit_rows(s.path) ==
            expected({session_row("disconnect_grant", "bot", "grant_disconnected")}));
}

// A17, X18: begin, maintenance turns and loads write no row.
inline void a17_composed_service_no_row(const QString &head) {
    Store s(head);
    s.seed(Slot::application, app_v1);
    Composed c(s);
    c.healthy(Slot::bot, bot_u200);
    c.call([](Authorization &a) { return (a.start(), 0); });
    (void)c.call([](Authorization &a) {
        return a.begin_authorization(binding(), GrantRole::broadcaster, AuthorizationIntent::link,
                                     context());
    });
    for (int i = 0; i < 3; ++i)
        c.call([](Authorization &a) { return (a.maintain(), 0); });
    QVERIFY(audit_rows(s.path) == none);
    QVERIFY(c.audit.facts.empty());
}

// B17, X19 (§6): canaries on accepted and refused paths reach no row byte, raw or as hex,
// Base64 or base64url; the detector finds a planted canary (positive control).
inline bool holds_canary(const QList<QStringList> &rows, const QByteArray &canary) {
    const QByteArray forms[]{
        canary, canary.toHex(), canary.toHex().toUpper(), canary.toBase64(),
        canary.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)};
    for (const auto &row : rows)
        for (const auto &cell : row) {
            QByteArray value = cell.toLatin1();
            if (cell.startsWith("X'"))
                value += QByteArray::fromHex(cell.mid(2).chopped(1).toLatin1());
            for (const auto &form : forms)
                if (value.contains(form))
                    return true;
        }
    return false;
}
inline void b17_canaries(const QString &head) {
    const QList<QByteArray> canaries{
        "cnry-secret-a7",   "cnry-secret-b8",         "cnry-app-token",
        "cnry-access",      "cnry-refresh",           "cnry-code",
        "cnry-session",     QByteArray(state_fe_url), "https://cnry.invalid/cb",
        QByteArray(32, 'q')};
    QVERIFY(holds_canary({{blob("x-cnry-code-y")}}, "cnry-code")); // positive control
    Store s(head);
    s.authority.pre = ManagementDecision{Operation::configure_application, std::nullopt, "acct-1",
                                         "cnry-session", "pre-1"};
    s.authority.unit = ManagementDecision{Operation::configure_application, std::nullopt, "acct-1",
                                          "cnry-session", "in-1"};
    Composed c(s);
    SessionBinding b = binding();
    b.session_ref = "cnry-session";
    b.digest.fill(0x71); // the digest canary: 32 x 'q'

    subathon::server::ConnectorSetupContext ctx;
    ctx.installation_callback_url = "https://cnry.invalid/cb";
    c.call([](Authorization &a) { return (a.start(), 0); });
    c.http.reply(Endpoint::token, 200, json({{"access_token", "\"cnry-app-token\""}}));
    c.http.reply(Endpoint::validate, 200,
                 json({{"client_id", "\"cid-A\""},
                       {"login", "null"},
                       {"scopes", "[]"},
                       {"user_id", "null"},
                       {"expires_in", "5011271"}}));
    QVERIFY(std::holds_alternative<ApplicationGuidance>(c.call([&](Authorization &a) {
        return a.submit_application(b, "cid-A", bytes_of("cnry-secret-a7"), ctx);
    })));
    c.http.reply(Endpoint::token, 401, "{\"message\":\"cnry-secret-b8\"}"); // a refused change
    QVERIFY(std::holds_alternative<Refusal>(c.call([&](Authorization &a) {
        return a.submit_application(b, "cid-A", bytes_of("cnry-secret-b8"), ctx);
    })));
    for (auto *d : {&s.authority.pre, &s.authority.unit}) {
        (*d)->operation = Operation::link_grant;
        (*d)->role = GrantRole::broadcaster;
    }
    const auto state = state_of(c.call([&](Authorization &a) {
        return a.begin_authorization(b, GrantRole::broadcaster, AuthorizationIntent::link, ctx);
    }));
    link_replies(c, "u-100", "caster", "cnry-access", "cnry-refresh");
    QVERIFY(std::holds_alternative<GrantHealth>(c.call(
        [&](Authorization &a) { return a.complete_callback({"code=cnry-code&state=" + state}); })));
    const auto rows = audit_rows(s.path);
    QVERIFY(rows && rows->size() == 2);
    for (const auto &canary : canaries)
        QVERIFY2(!holds_canary(*rows, canary), "A canary reached an audit row");
}

// M6, X13 (§5 "below the audit head"): Authorization over the v16 template: the setup unit
// rolls back and the service fails closed with store_failed, no write and no fact.
inline void m6_composed_below_head(const QString &v16) {
    Store s(v16);
    Composed c(s);
    c.call([](Authorization &a) { return (a.start(), 0); });
    c.probe();
    const auto out = c.submit();
    QVERIFY(refused_with(out, Refusal::store_failed));
    QCOMPARE(s.peek(Slot::application).kind, 1);
    QVERIFY(c.audit.facts.empty());
}
} // namespace twitch_audit_rows
