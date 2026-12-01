// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 PR1: the writer-outcome table (state contract §3, r11) through the internal seam.
// Intended red until the implementation. The TWA1 codec rows are PR2 rows (800-line cap).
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
    // (writer-transactions-v1.md) plus the shutting_down admission refusal. Each row is checked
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
    void M13_admission_shutting_down() {
        auto got = detail::classify_admission_refusal(StorageError::shutting_down);
        QCOMPARE(int(got.stage), int(StageResult::writer_terminal));
        QCOMPARE(got.load ? int(*got.load) : -1, int(LoadFailure::writer_terminal));
        QVERIFY(got.store_unavailable);
    }
};

QTEST_GUILESS_MAIN(TwitchStoreOutcome)
#include "store_outcome_tests.moc"
