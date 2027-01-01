// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 (#333) tests PR4 (advisors 333.29 P1, 333.35, 333.36): the #270-backed GrantStore
// on real SQLite. State §3 l.68-82 (units, loads), l.83-95 (authority), l.96-105 (writer
// outcomes); clarifications C333-STAGE, C333-ADM, C333-ADAPTER, C333-ORDER, C333-AEAD, C333-PUT;
// writer-transactions-v1.md l.76-85 (admission). Expected values come from those texts and the
// records contract vectors; landed bytes are read back through an independent #270 unit.
#include "audit_rows.hpp"
#include "sqlite_store_fixture.hpp"
#include <QSqlDatabase>
#include <QSqlQuery>

using namespace twitch_sql;

namespace {
constexpr std::size_t missing = 1, unreadable = 2; // SlotValue alternatives
const Bytes v1 = from_hex(v1_hex);                 // application
const Bytes v3 = from_hex(v3_hex);                 // bot `01`@3
const Bytes v4 = from_hex(v4_hex);                 // broadcaster `02`@1
const Bytes v11 = from_hex(v11_hex);               // broadcaster `03`@2
Bytes bot_at(std::uint64_t generation) {
    auto g = v3_fields();
    g.generation = generation;
    return grant_bytes(g);
}
Bytes flipped(Bytes b) {
    b.back() ^= 0x01;
    return b;
}
bool refused(const LoadResult &r, LoadFailure f) {
    const auto *got = std::get_if<LoadFailure>(&r);
    return got && *got == f;
}
} // namespace

class TwitchSqliteStore : public QObject {
    Q_OBJECT
    QTemporaryDir templates;
    QString migrated;
    QString head; // #963: the production fresh-store entry at its head (audit_fixture.hpp)

    // A committed service unit through the adapter: the setup step of every row whose own
    // expected value is writer_terminal (the stub answers writer_terminal to everything).
    static bool adapter_commits(Store &s) {
        return s.stage({guard(Slot::bot, nullptr)}, {put(Slot::bot, v3)}).result ==
               StageResult::committed;
    }

  private slots:
    // The production manifest (provider-credentials-v1, v16), migrated once and copied per row.
    void initTestCase() {
        migrated = templates.filePath("migrated.sqlite");
        srv::StorageLimits limits;
        limits.statements_per_batch = 16384;
        limits.statement_utf8_bytes = 4194304;
        limits.bound_value_bytes = 33554432;
        limits.result_rows = 65536;
        limits.result_value_bytes = 33554432;
        srv::SqliteWriter writer;
        QCOMPARE(writer.open(migrated, limits), srv::StorageError::none);
        srv::MigrationLimits budget;
        budget.manifest_utf8_bytes = 2 * 1024 * 1024;
        auto done = std::make_shared<std::optional<srv::MigrationResult>>();
        QCOMPARE(srv::SqliteMigrationRunner::enqueue(
                     writer,
                     {srv::MigrationMode::advance,
                      srv::provider_credentials_repository_manifest(),
                      budget,
                      {}},
                     [done](auto result) { done->emplace(std::move(result)); })
                     .error,
                 srv::StorageError::none);
        QVERIFY(QTest::qWaitFor([done] { return done->has_value(); }, 120000));
        QVERIFY((*done)->report && (*done)->report->version == 16);
        auto stopped = std::make_shared<bool>(false);
        QCOMPARE(writer.shutdown([stopped] { *stopped = true; }), srv::StorageError::none);
        QVERIFY(QTest::qWaitFor([stopped] { return *stopped; }, timeout));
#ifndef SUBATHON_OLD_STORE_CASES // Only the rows on the shipped list use this store.
        head = templates.filePath("head.sqlite");
        (void)twitch_audit::fresh_head(head);
#endif
    }

#ifdef SUBATHON_OLD_STORE_CASES
  private slots:
#else
  private:
#endif
    // Control: the copy, key and #270 repository round-trip a value under the contract scope.
    void C1_ctrl_repository_round_trip() {
        Store s(migrated);
        s.seed(Slot::application, v1);
        const auto got = s.peek(Slot::application);
        QCOMPARE(got.kind, 0);
        QCOMPARE(got.bytes, v1);
        QCOMPARE(s.peek(Slot::bot).kind, 1);
    }
    // Control: the worker runner leaves the owner thread, and the fake sees a live session.
    void C2_ctrl_worker_and_fake_authority() {
        Store s(migrated);
        const auto *owner = QThread::currentThread();
        const auto other = off_owner([] { return QThread::currentThread(); });
        QVERIFY(other && *other != owner);
        auto &a = s.authority;
        s.unit([&a](const srv::SqliteWorkSession &session) {
            (void)a.in_unit(session, binding(), Operation::link_grant, GrantRole::bot, false);
        });
        QCOMPARE(a.in_unit_calls.load(), 1);
        QVERIFY(a.live_session);
    }

    // S1 (l.70-76; C333-STAGE, R333-P3): a committed management unit lands exactly its write and
    // returns the in-unit decision, not the pre-check's.
    void S1_committed_management_unit() {
        Store s(migrated);
        const auto out = s.stage({guard(Slot::application, nullptr)}, {put(Slot::application, v1)},
                                 unit_authority(Operation::configure_application, {}, true));
        QCOMPARE(out.result, StageResult::committed);
        QVERIFY(out.decision);
        QCOMPARE(out.decision->decision_ref, std::string("in-1"));
        const auto got = s.peek(Slot::application);
        QCOMPARE(got.kind, 0);
        QCOMPARE(got.bytes, v1);
        QCOMPARE(s.peek(Slot::broadcaster).kind, 1);
        QCOMPARE(s.peek(Slot::bot).kind, 1);
    }
    // S2, S3 (l.70 "exact bytes, or missing", l.72): a guard that differs by one byte, says
    // missing for a stored slot, or holds bytes for a missing slot (R333P4-4) is stale.
    void S2_S3_stale_guard_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("one_byte_differs") << 0;
        QTest::newRow("missing_but_stored") << 1;
        QTest::newRow("bytes_but_missing") << 2; // never seeded: the table stays empty
    }
    void S2_S3_stale_guard() {
        QFETCH(int, variant);
        Store s(migrated);
        if (variant != 2)
            s.seed(Slot::application, v1);
        const auto before = s.table();
        const auto other = flipped(v1);
        const auto *held = variant == 0 ? &other : variant == 1 ? nullptr : &v1;
        const auto out = s.stage({guard(Slot::application, held)},
                                 {put(Slot::application, application_bytes("cid-B", "sec-2"))},
                                 unit_authority(Operation::configure_application, {}, true));
        QCOMPARE(out.result, StageResult::stale);
        QVERIFY(!out.decision);
        QCOMPARE(s.table(), before);
    }
    // S4 (l.71-72, l.88, l.91; ex. 4): matching guards, in-unit denial (freshness lapsed after
    // the pre-check): denied, nothing written; require_fresh reached the in-unit check.
    void S4_in_unit_denied() {
        Store s(migrated);
        s.authority.unit.reset();
        const auto out = s.stage({guard(Slot::application, nullptr)}, {put(Slot::application, v1)},
                                 unit_authority(Operation::configure_application, {}, true));
        QCOMPARE(out.result, StageResult::denied);
        QVERIFY(!out.decision);
        QVERIFY(s.authority.seen_fresh); // folded in from the removed A2 (review)
        QVERIFY(s.table().empty());
    }
    // S5 (l.73-76): a guard-only slot keeps its bytes; the written slot holds the write.
    void S5_guard_only_slot_unchanged() {
        Store s(migrated);
        s.seed(Slot::broadcaster, v4);
        s.seed(Slot::bot, v3);
        const auto next = bot_at(4);
        const auto out =
            s.stage({guard(Slot::broadcaster, &v4), guard(Slot::bot, &v3)}, {put(Slot::bot, next)},
                    unit_authority(Operation::link_grant, GrantRole::bot, false));
        QCOMPARE(out.result, StageResult::committed);
        QCOMPARE(s.peek(Slot::bot).bytes, next);
        QCOMPARE(s.peek(Slot::broadcaster).bytes, v4);
    }
    // S6 (l.68-73; C333-ORDER last sentence): one stale guard in a two-write service unit:
    // stale, and neither slot changes.
    void S6_atomic_two_writes() {
        Store s(migrated);
        s.seed(Slot::broadcaster, v4);
        s.seed(Slot::bot, v3);
        const auto before = s.table();
        const auto other = flipped(v3);
        const auto out = s.stage({guard(Slot::broadcaster, &v4), guard(Slot::bot, &other)},
                                 {put(Slot::broadcaster, v11), put(Slot::bot, bot_at(4))});
        QCOMPARE(out.result, StageResult::stale);
        QCOMPARE(s.table(), before);
    }
    // S7 (l.71; C333-STAGE): a unit without authority commits with no decision and no in_unit.
    void S7_service_unit() {
        Store s(migrated);
        const auto out = s.stage({guard(Slot::bot, nullptr)}, {put(Slot::bot, v3)});
        QCOMPARE(out.result, StageResult::committed);
        QVERIFY(!out.decision);
        QCOMPARE(s.authority.in_unit_calls.load(), 0);
        QCOMPARE(s.peek(Slot::bot).bytes, v3);
    }
    // S8 (C333-ORDER): a differing guard and a failed authority check: the check still runs,
    // and denied wins.
    void S8_denied_over_stale() {
        Store s(migrated);
        s.seed(Slot::application, v1);
        const auto before = s.table();
        s.authority.unit.reset();
        const auto other = flipped(v1);
        const auto out = s.stage({guard(Slot::application, &other)}, {put(Slot::application, v1)},
                                 unit_authority(Operation::configure_application, {}, true));
        QCOMPARE(out.result, StageResult::denied);
        QCOMPARE(s.authority.in_unit_calls.load(), 1);
        QCOMPARE(s.table(), before);
    }
    // S9 (C333-AEAD): a guarded slot whose ciphertext fails #270 authentication "cannot be shown
    // equal to its guard", whether the guard holds its bytes or says missing (R333P4-1): stale,
    // no writes, record preserved; a load of it stays SlotUnreadable (records l.101; ex. 36).
    void S9_unreadable_guard_is_stale_data() {
        QTest::addColumn<bool>("missing_guard");
        QTest::newRow("byte_guard") << false;
        QTest::newRow("missing_guard") << true;
    }
    void S9_unreadable_guard_is_stale() {
        QFETCH(bool, missing_guard);
        Store s(migrated);
        s.seed(Slot::bot, v3);
        s.corrupt_only_record();
        const auto before = s.table();
        const auto out =
            s.stage({guard(Slot::bot, missing_guard ? nullptr : &v3)}, {put(Slot::bot, bot_at(4))});
        QCOMPARE(out.result, StageResult::stale);
        QCOMPARE(s.table(), before);
        const auto got = s.load({Slot::bot});
        QVERIFY(holds_exactly(got, {Slot::bot}));
        QVERIFY(loaded_as(got, Slot::bot, unreadable));
    }

    // A1 (l.86-90; PR #960 l.108-111): in_unit runs once, inside the unit, with the unit's
    // binding, operation, role and freshness.
    void A1_in_unit_inside_the_unit() {
        Store s(migrated);
        s.authority.unit = decided("in-7", Operation::link_grant, GrantRole::bot);
        const auto out = s.stage({guard(Slot::bot, nullptr)}, {put(Slot::bot, v3)},
                                 unit_authority(Operation::link_grant, GrantRole::bot, false));
        QCOMPARE(out.result, StageResult::committed);
        QVERIFY(out.decision);
        QCOMPARE(out.decision->decision_ref, std::string("in-7"));
        const auto &a = s.authority;
        QCOMPARE(a.in_unit_calls.load(), 1);
        QVERIFY(a.live_session);
        QCOMPARE(a.seen.installation_ref, binding().installation_ref);
        QVERIFY(a.seen.digest == binding().digest);
        QCOMPARE(a.seen.session_ref, binding().session_ref);
        QCOMPARE(a.seen.account_ref, binding().account_ref);
        QCOMPARE(a.seen_operation, Operation::link_grant);
        QVERIFY(a.seen_role == GrantRole::bot);
        QVERIFY(!a.seen_fresh);
    }
    // A3 (l.104; ex. 43): a work exception inside the unit: writer_terminal, nothing landed.
    void A3_in_unit_throws() {
        Store s(migrated);
        QVERIFY(adapter_commits(s));
        const auto before = s.table();
        s.authority.throw_in_unit = true;
        const auto out = s.stage({guard(Slot::application, nullptr)}, {put(Slot::application, v1)},
                                 unit_authority(Operation::configure_application, {}, true));
        QCOMPARE(out.result, StageResult::writer_terminal);
        QVERIFY(!out.decision);
        QCOMPARE(s.authority.in_unit_calls.load(), 1); // the throw came from inside the unit
        QVERIFY(s.authority.live_session);             // (V1097-1; C333-ADAPTER, l.83-95)
        QCOMPARE(s.table(), before);
    }

    // L1 (l.78-79): stored slots load as their bytes, an unwritten slot as SlotMissing, each
    // requested slot exactly once (order not asserted).
    void L1_clean_load() {
        Store s(migrated);
        s.seed(Slot::application, v1);
        s.seed(Slot::bot, v3);
        const auto got = s.load({Slot::application, Slot::broadcaster, Slot::bot});
        QVERIFY(std::get_if<std::vector<LoadedSlot>>(&got));
        QCOMPARE(std::get<std::vector<LoadedSlot>>(got).size(), 3u);
        QVERIFY(loaded_as(got, Slot::broadcaster, missing));
        QVERIFY(value_of(got, Slot::application) && value_of(got, Slot::bot));
        QCOMPARE(bytes_of(value_of(got, Slot::application)->bytes()), v1);
        QCOMPARE(bytes_of(value_of(got, Slot::bot)->bytes()), v3);
    }
    // L2 (records l.101; ex. 36; C333-AEAD last sentence): a record failing #270 AEAD loads
    // as SlotUnreadable, the other slots as stored; the record is preserved.
    void L2_unreadable_slot() {
        Store s(migrated);
        s.seed(Slot::bot, v3);
        s.corrupt_only_record();
        s.seed(Slot::application, v1);
        const auto before = s.table();
        const auto got = s.load({Slot::application, Slot::bot});
        QVERIFY(holds_exactly(got, {Slot::application, Slot::bot}));
        QVERIFY(loaded_as(got, Slot::bot, unreadable));
        QVERIFY(value_of(got, Slot::application));
        QCOMPARE(bytes_of(value_of(got, Slot::application)->bytes()), v1);
        QCOMPARE(s.table(), before);
    }
    // L3 (l.80, l.104, l.134; ex. 43): a load whose commit acknowledgement is lost releases
    // no credential: writer_terminal.
    void L3_no_release_without_clean_commit() {
        Store s(migrated);
        s.seed(Slot::application, v1);
        QVERIFY(value_of(s.load({Slot::application}), Slot::application));
        QCOMPARE(srv::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                     *s.writer, srv::testing::WorkControlFault::lose_next_commit_ack),
                 srv::StorageError::none);
        QVERIFY(refused(s.load({Slot::application}), LoadFailure::writer_terminal));
    }
    // L4 (l.104, l.136-137; ex. 43): a stage whose commit landed but whose acknowledgement was
    // lost is writer_terminal; after a restart the landed record is read back.
    void L4_landed_commit_read_back() {
        Store s(migrated);
        QCOMPARE(srv::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                     *s.writer, srv::testing::WorkControlFault::lose_next_commit_ack),
                 srv::StorageError::none);
        QCOMPARE(s.stage({guard(Slot::application, nullptr)}, {put(Slot::application, v1)}).result,
                 StageResult::writer_terminal);
        s.restart();
        const auto got = s.load({Slot::application});
        QVERIFY(holds_exactly(got, {Slot::application}));
        QVERIFY(value_of(got, Slot::application));
        QCOMPARE(bytes_of(value_of(got, Slot::application)->bytes()), v1);
    }

    // W1 (l.102): another connection holds the write lock: not_started / load_failed.
    void W1_busy() {
        Store s(migrated);
        const auto name = QStringLiteral("twitch-001-w1-lock");
        {
            auto lock = QSqlDatabase::addDatabase("QSQLITE", name);
            lock.setDatabaseName(s.path);
            QVERIFY(lock.open());
            QSqlQuery begin(lock);
            QVERIFY(begin.exec("BEGIN IMMEDIATE"));
            QCOMPARE(s.stage({guard(Slot::bot, nullptr)}, {put(Slot::bot, v3)}).result,
                     StageResult::not_started);
            QVERIFY(refused(s.load({Slot::bot}), LoadFailure::load_failed));
            QVERIFY(begin.exec("ROLLBACK"));
            lock.close();
        }
        QSqlDatabase::removeDatabase(name);
        QVERIFY(s.table().empty());
    }
    // W2 (l.103; C333-PUT): a stage_put over the writer's bound budget: rolled_back.
    void W2_put_over_budget() {
        srv::StorageLimits limits;
        limits.bound_value_bytes = 2048;
        Store s(migrated, limits);
        auto big = v3_fields();
        big.state = 2;
        big.access = std::string(4000, 'a');
        const auto out = s.stage({guard(Slot::bot, nullptr)}, {put(Slot::bot, grant_bytes(big))});
        QCOMPARE(out.result, StageResult::rolled_back);
        QVERIFY(s.table().empty());
    }
    // W3 (l.103, l.80-81): a load over the writer's result budget: load_failed, not missing.
    void W3_load_over_budget() {
        Store s(migrated);
        auto big = v3_fields();
        big.state = 2;
        big.access = std::string(4000, 'a');
        s.seed(Slot::bot, grant_bytes(big));
        srv::StorageLimits limits;
        limits.result_value_bytes = 2048;
        s.reopen(limits);
        QVERIFY(refused(s.load({Slot::bot}), LoadFailure::load_failed));
    }
    // W4 (C333-ADM not_open): a writer that was never opened: writer_unavailable.
    void W4_never_opened() {
        Store s(migrated, {}, false);
        QCOMPARE(s.stage({guard(Slot::bot, nullptr)}, {put(Slot::bot, v3)}).result,
                 StageResult::writer_unavailable);
        QVERIFY(refused(s.load({Slot::bot}), LoadFailure::writer_unavailable));
    }
    // W5 (WT09 l.278, l.79-80; C333-ADM shutting_down): after a lost commit acknowledgement the
    // writer is fail-closed, so later calls are writer_terminal. The writer itself refuses a
    // direct admission, and the faulted write landed (l.136-137; V1097-2).
    void W5_after_fail_close() {
        Store s(migrated);
        QVERIFY(adapter_commits(s));
        QCOMPARE(srv::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                     *s.writer, srv::testing::WorkControlFault::lose_next_commit_ack),
                 srv::StorageError::none);
        QCOMPARE(s.stage({guard(Slot::application, nullptr)}, {put(Slot::application, v1)}).result,
                 StageResult::writer_terminal);
        QCOMPARE(s.writer->enqueue_work([](srv::SqliteWorkContext) { return QVariant(1); },
                                        [](srv::SqliteWorkResult) {}),
                 srv::StorageError::shutting_down);
        QCOMPARE(s.stage({guard(Slot::broadcaster, nullptr)}, {put(Slot::broadcaster, v4)}).result,
                 StageResult::writer_terminal);
        QVERIFY(refused(s.load({Slot::bot}), LoadFailure::writer_terminal));
        s.restart();
        QCOMPARE(s.peek(Slot::application).bytes, v1);
    }
    // W6 (l.79-80; C333-ADM shutting_down): a call after shutdown() was requested.
    void W6_shutting_down() {
        Store s(migrated);
        QVERIFY(adapter_commits(s));
        auto stopped = std::make_shared<bool>(false);
        QCOMPARE(s.writer->shutdown([stopped] { *stopped = true; }), srv::StorageError::none);
        QCOMPARE(s.stage({guard(Slot::application, nullptr)}, {put(Slot::application, v1)}).result,
                 StageResult::writer_terminal);
        QVERIFY(refused(s.load({Slot::bot}), LoadFailure::writer_terminal));
        QVERIFY(QTest::qWaitFor([stopped] { return *stopped; }, timeout));
        s.writer_open = false;
    }
    // W7 (l.76-85; C333-ADM queue_full): pending_batches 1, kept full by a completion chain (a
    // completion may enqueue at capacity 1): not_started / load_failed, not retried.
    void W7_queue_full() {
        srv::StorageLimits limits;
        limits.pending_batches = 1;
        Store s(migrated, limits);
        QVERIFY(adapter_commits(s));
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
        const auto staged =
            s.stage({guard(Slot::application, nullptr)}, {put(Slot::application, v1)});
        const auto loaded = s.load({Slot::bot});
        *keep = false;
        QVERIFY(QTest::qWaitFor([drained] { return *drained; }, timeout));
        *chain = {}; // the last completion has run: breaks the cycle
        QCOMPARE(staged.result, StageResult::not_started);
        QVERIFY(refused(loaded, LoadFailure::load_failed));
        QCOMPARE(s.peek(Slot::application).kind, 1);
    }
    // W8 (C333-ADAPTER): a call on the writer's owner thread admits no unit: writer_terminal.
    void W8_owner_thread_call() {
        Store s(migrated);
        QVERIFY(adapter_commits(s));
        const auto before = s.table();
        const std::vector<SlotGuard> guards{guard(Slot::application, nullptr)};
        const std::vector<SlotWrite> writes{put(Slot::application, v1)};
        QCOMPARE(s.adapter->stage(guards, writes, std::nullopt).result,
                 StageResult::writer_terminal);
        QVERIFY(
            refused(s.adapter->load(std::vector<Slot>{Slot::bot}), LoadFailure::writer_terminal));
        QCOMPARE(s.table(), before);
    }
    // W9 (C333-PUT second sentence; C1097-1): an unguarded put over a prior bot record that fails
    // #270 authentication. stage_put must authenticate the prior record first (storage contract
    // `stage_put`), so it returns a CredentialError that is not a budget refusal: writer_terminal,
    // and the table is unchanged.
    void W9_put_over_unauthenticated_prior() {
        Store s(migrated);
        s.seed(Slot::bot, v3);
        s.corrupt_only_record();
        QCOMPARE(s.stage({guard(Slot::application, nullptr)}, {put(Slot::application, v1)}).result,
                 StageResult::committed); // a committed precondition through the adapter
        const auto before = s.table();
        QCOMPARE(s.stage({}, {put(Slot::bot, bot_at(4))}).result, StageResult::writer_terminal);
        QCOMPARE(s.table(), before);
    }

    // #963 rows (twitch-management-audit-v1.md; bodies and their row comments in audit_rows.hpp).
    void AU_m6_below_head() { twitch_audit_rows::m6_below_head(migrated); }
    void AU_m6_composed_below_head() { twitch_audit_rows::m6_composed_below_head(migrated); }
#ifdef SUBATHON_OLD_STORE_CASES
  private:
#else
  private slots:
#endif
    void AU_x1_session_configure() { twitch_audit_rows::x1_session_configure(head); }
    void AU_x5_session_grant_rows_data() { twitch_audit_rows::x5_session_grant_rows_data(); }
    void AU_x5_session_grant_rows() { twitch_audit_rows::x5_session_grant_rows(head); }
    void AU_x11_console_rows_data() { twitch_audit_rows::x11_console_rows_data(); }
    void AU_x11_console_rows() { twitch_audit_rows::x11_console_rows(head); }
    void AU_x9_equal_units_and_scopes() { twitch_audit_rows::x9_equal_units_and_scopes(head); }
    void AU_x16_ordinal_edges_data() { twitch_audit_rows::x16_ordinal_edges_data(); }
    void AU_x16_ordinal_edges() { twitch_audit_rows::x16_ordinal_edges(head); }
    void AU_x17_insert_failure_data() { twitch_audit_rows::x17_insert_failure_data(); }
    void AU_x17_insert_failure() { twitch_audit_rows::x17_insert_failure(head); }
    void AU_b13_put_budget() { twitch_audit_rows::b13_put_budget(head); }
    void AU_b16_lost_acknowledgements_data() {
        twitch_audit_rows::b16_lost_acknowledgements_data();
    }
    void AU_b16_lost_acknowledgements() { twitch_audit_rows::b16_lost_acknowledgements(head); }
    void AU_b12_refusals_data() { twitch_audit_rows::b12_refusals_data(); }
    void AU_b12_refusals() { twitch_audit_rows::b12_refusals(head); }
    void AU_b12_queue_full() { twitch_audit_rows::b12_queue_full(head); }
    void AU_b11_stale_and_denied_data() { twitch_audit_rows::b11_stale_and_denied_data(); }
    void AU_b11_stale_and_denied() { twitch_audit_rows::b11_stale_and_denied(head); }
    void AU_b19_decision_shape_data() { twitch_audit_rows::b19_decision_shape_data(); }
    void AU_b19_decision_shape() { twitch_audit_rows::b19_decision_shape(head); }
    void AU_b19_decision_bounds_accepted_data() {
        twitch_audit_rows::b19_decision_bounds_accepted_data();
    }
    void AU_b19_decision_bounds_accepted() {
        twitch_audit_rows::b19_decision_bounds_accepted(head);
    }
    void AU_b19_adapter_refs_data() { twitch_audit_rows::b19_adapter_refs_data(); }
    void AU_b19_adapter_refs() { twitch_audit_rows::b19_adapter_refs(head); }
    void AU_sweep_context_shape_data() { twitch_audit_rows::sweep_context_shape_data(); }
    void AU_sweep_context_shape() { twitch_audit_rows::sweep_context_shape(head); }
    void AU_m5_relation_checks_data() { twitch_audit_rows::m5_relation_checks_data(); }
    void AU_m5_relation_checks() { twitch_audit_rows::m5_relation_checks(head); }
    void AU_m5_duplicate_key() { twitch_audit_rows::m5_duplicate_key(head); }
    void AU_a1_composed_first_setup() { twitch_audit_rows::a1_composed_first_setup(head); }
    void AU_a4_composed_change_data() { twitch_audit_rows::a4_composed_change_data(); }
    void AU_a4_composed_change() { twitch_audit_rows::a4_composed_change(head); }
    void AU_a5_composed_zero_rows_data() { twitch_audit_rows::a5_composed_zero_rows_data(); }
    void AU_a5_composed_zero_rows() { twitch_audit_rows::a5_composed_zero_rows(head); }
    void AU_a7_composed_link_data() { twitch_audit_rows::a7_composed_link_data(); }
    void AU_a7_composed_link() { twitch_audit_rows::a7_composed_link(head); }
    void AU_a9_composed_link_zero_data() { twitch_audit_rows::a9_composed_link_zero_data(); }
    void AU_a9_composed_link_zero() { twitch_audit_rows::a9_composed_link_zero(head); }
    void AU_a11_composed_disconnect_data() { twitch_audit_rows::a11_composed_disconnect_data(); }
    void AU_a11_composed_disconnect() { twitch_audit_rows::a11_composed_disconnect(head); }
    void AU_a12_composed_two_disconnects() {
        twitch_audit_rows::a12_composed_two_disconnects(head);
    }
    void AU_a13_composed_disconnect_refused() {
        twitch_audit_rows::a13_composed_disconnect_refused(head);
    }
    void AU_a14_composed_lost_commit() { twitch_audit_rows::a14_composed_lost_commit(head); }
    void AU_a17_composed_service_no_row() { twitch_audit_rows::a17_composed_service_no_row(head); }
    void AU_b17_canaries() { twitch_audit_rows::b17_canaries(head); }
};

QTEST_GUILESS_MAIN(TwitchSqliteStore)
#include "sqlite_store_tests.moc"
