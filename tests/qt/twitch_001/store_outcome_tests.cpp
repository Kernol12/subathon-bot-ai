// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001: the writer-outcome table (state contract §3, r11, with C333-WB and C333-ADM)
// through the internal seam. Intended red until the implementation.
#include "fixture.hpp"
#include <subathon/server/detail/twitch_store_outcome.hpp>

using namespace twitch_test;
using subathon::server::SqliteWorkResult;
using subathon::server::StorageError;
using subathon::server::TransactionOutcome;
using subathon::server::WorkError;
namespace detail = subathon::server::twitch::detail;

class TwitchStoreOutcome : public QObject {
    Q_OBJECT
  private slots:
    // State §3 "Writer outcomes", one data row per writer completion-matrix row
    // (writer-transactions-v1.md), with C333-WB's two M03 tags; the admission refusals are M13
    // below (state §3 and C333-ADM). Each row is checked
    // for all three logical unit results: committed/none returns the logical result
    // (stage -1 below); every other row must not depend on it.
    void M_writer_outcome_table_data() {
        QTest::addColumn<int>("transaction");
        QTest::addColumn<int>("error");
        QTest::addColumn<int>("stage"); // -1: the unit's logical result
        QTest::addColumn<int>("load");  // -1: the records
        QTest::addColumn<bool>("unavailable");
        using T = TransactionOutcome;
        using E = WorkError;
        auto row = [](const char *tag, T t, E e, int stage, int load, bool unavailable) {
            QTest::newRow(tag) << int(t) << int(e) << stage << load << unavailable;
        };
        const int not_started = int(StageResult::not_started),
                  rolled_back = int(StageResult::rolled_back),
                  wt = int(StageResult::writer_terminal);
        const int failed = int(LoadFailure::load_failed),
                  terminal = int(LoadFailure::writer_terminal);
        row("M01_committed_none", T::committed, E::none, -1, -1, false);
        row("M02_not_started_work_exception", T::not_started, E::work_exception, not_started,
            failed, false);
        row("M03_not_started_busy", T::not_started, E::busy, not_started, failed, false);
        // C333-WB: a failing non-busy BEGIN is the "unit never began" row.
        row("M03_not_started_begin_failure:sql_failure", T::not_started, E::sql_failure,
            not_started, failed, false);
        row("M03_not_started_begin_failure:result_limit", T::not_started, E::result_limit,
            not_started, failed, false);
        row("M04_not_started_missing_transaction", T::not_started, E::missing_transaction,
            not_started, failed, false);
        row("M05_rolled_back_not_committed", T::rolled_back, E::not_committed, rolled_back, failed,
            false);
        row("M06_rolled_back_uncommitted", T::rolled_back, E::uncommitted, rolled_back, failed,
            false);
        row("M06_rolled_back_work_exception", T::rolled_back, E::work_exception, wt, terminal,
            true);
        row("M07_rolled_back_statement:sql_failure", T::rolled_back, E::sql_failure, rolled_back,
            failed, false);
        row("M07_rolled_back_statement:resource_limit", T::rolled_back, E::resource_limit,
            rolled_back, failed, false);
        row("M07_rolled_back_statement:result_limit", T::rolled_back, E::result_limit, rolled_back,
            failed, false);
        row("M07_rolled_back_statement:invalid_statement", T::rolled_back, E::invalid_statement,
            rolled_back, failed, false);
        row("M08_rolled_back_commit_error_busy", T::rolled_back, E::busy, rolled_back, failed,
            false);
        row("M09_committed_work_exception", T::committed, E::work_exception, wt, terminal, true);
        row("M10_protocol_error:committed", T::committed, E::protocol_error, wt, terminal, true);
        row("M10_protocol_error:not_started", T::not_started, E::protocol_error, wt, terminal,
            true);
        row("M10_protocol_error:rolled_back", T::rolled_back, E::protocol_error, wt, terminal,
            true);
        // session_closed: terminal-session use in the body, "a protocol failure"
        // (sqlite_writer.hpp).
        row("M10_protocol_error:session_closed_committed", T::committed, E::session_closed, wt,
            terminal, true);
        row("M10_protocol_error:session_closed_rolled_back", T::rolled_back, E::session_closed, wt,
            terminal, true);
        row("M10_protocol_error:session_closed_not_started", T::not_started, E::session_closed, wt,
            terminal, true);
        row("M11_outcome_unknown", T::outcome_unknown, E::uncertain_outcome, wt, terminal, true);
        row("M12_not_started_writer_unavailable", T::not_started, E::writer_unavailable,
            int(StageResult::writer_unavailable), int(LoadFailure::writer_unavailable), true);
    }
    void M_writer_outcome_table() {
        QFETCH(int, transaction);
        QFETCH(int, error);
        QFETCH(int, stage);
        QFETCH(int, load);
        QFETCH(bool, unavailable);
        SqliteWorkResult completion{
            static_cast<TransactionOutcome>(transaction), static_cast<WorkError>(error), {}};
        const std::pair<detail::UnitLogical, StageResult> logical[] = {
            {detail::UnitLogical::committed, StageResult::committed},
            {detail::UnitLogical::stale, StageResult::stale},
            {detail::UnitLogical::denied, StageResult::denied}};
        for (auto [unit, as_stage] : logical) {
            auto got = detail::classify_completion(completion, unit);
            QCOMPARE(int(got.stage), stage < 0 ? int(as_stage) : stage);
            QCOMPARE(got.load ? int(*got.load) : -1, load);
            QCOMPARE(got.store_unavailable, unavailable);
        }
    }
    // Writer admission refusals: state §3 (shutting_down), C333-ADM, and C333-FENCE (advisors
    // 333.38, 333.39 Q2): a fenced writer's busy maps like queue_full, and every value neither
    // names maps to writer_terminal.
    void M13_admission_refusal_data() {
        QTest::addColumn<int>("refusal");
        QTest::addColumn<int>("stage");
        QTest::addColumn<int>("load");
        QTest::addColumn<bool>("unavailable");
        using S = StorageError;
        const int wt = int(StageResult::writer_terminal),
                  terminal = int(LoadFailure::writer_terminal);
        QTest::newRow("shutting_down") << int(S::shutting_down) << wt << terminal << true;
        QTest::newRow("queue_full") << int(S::queue_full) << int(StageResult::not_started)
                                    << int(LoadFailure::load_failed) << false;
        QTest::newRow("not_open") << int(S::not_open) << int(StageResult::writer_unavailable)
                                  << int(LoadFailure::writer_unavailable) << true;
        QTest::newRow("wrong_thread") << int(S::wrong_thread) << wt << terminal << true;
        QTest::newRow("invalid_work") << int(S::invalid_work) << wt << terminal << true;
        QTest::newRow("fence_busy") << int(S::busy) << int(StageResult::not_started)
                                    << int(LoadFailure::load_failed) << false;
        // Every StorageError value that C333-ADM and C333-FENCE leave unnamed.
        const std::pair<const char *, S> unnamed[] = {
            {"unnamed_none", S::none},
            {"unnamed_feature_not_implemented", S::feature_not_implemented},
            {"unnamed_invalid_options", S::invalid_options},
            {"unnamed_open_failed", S::open_failed},
            {"unnamed_writer_already_open", S::writer_already_open},
            {"unnamed_invalid_batch", S::invalid_batch},
            {"unnamed_sql_failure", S::sql_failure},
            {"unnamed_result_limit", S::result_limit},
            {"unnamed_restart_required", S::restart_required}};
        for (const auto &[name, value] : unnamed)
            QTest::newRow(name) << int(value) << wt << terminal << true;
    }
    void M13_admission_refusal() {
        QFETCH(int, refusal);
        QFETCH(int, stage);
        QFETCH(int, load);
        QFETCH(bool, unavailable);
        auto got = detail::classify_admission_refusal(static_cast<StorageError>(refusal));
        QCOMPARE(int(got.stage), stage);
        QCOMPARE(got.load ? int(*got.load) : -1, load);
        QCOMPARE(got.store_unavailable, unavailable);
    }
    // V333I1-3 (I1 Codex fix round 1): a clean commit whose logical result no UnitLogical value
    // names is the full terminal outcome, never records for a load (state §3; the C333-FENCE rule
    // that every unnamed value maps to writer_terminal).
    void M14_unnamed_logical_terminal() {
        const SqliteWorkResult clean{TransactionOutcome::committed, WorkError::none, {}};
        const auto got = detail::classify_completion(clean, static_cast<detail::UnitLogical>(3));
        QCOMPARE(int(got.stage), int(StageResult::writer_terminal));
        QCOMPARE(got.load ? int(*got.load) : -1, int(LoadFailure::writer_terminal));
        QVERIFY(got.store_unavailable);
    }
};

QTEST_GUILESS_MAIN(TwitchStoreOutcome)
#include "store_outcome_tests.moc"
