// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 PR1: the TWA1 codec (records contract "Vectors") and the writer-outcome table
// (state contract §3) through the internal seam. Intended red until the implementation.
// Refusal rows first decode their base vector, so a codec that refuses everything fails them.
#include "vectors.hpp"
#include <subathon/server/detail/twitch_store_outcome.hpp>

using namespace twitch_test;
using subathon::server::SqliteWorkResult;
using subathon::server::StorageError;
using subathon::server::TransactionOutcome;
using subathon::server::WorkError;
namespace detail = subathon::server::twitch::detail;

namespace {
GrantRecord to_record(const GrantFields &f) {
    GrantRecord r;
    r.role = static_cast<GrantRole>(f.role);
    r.state = static_cast<GrantRecordState>(f.state);
    r.reason = static_cast<RecordReason>(f.reason);
    r.generation = f.generation;
    r.client_id = f.client_id;
    r.user_id = f.user_id;
    r.login = f.login;
    r.access_token = SecretBytes::copy_of(bytes_of(f.access));
    r.refresh_token = SecretBytes::copy_of(bytes_of(f.refresh));
    r.expires_utc_ms = f.expires;
    r.scopes.values = f.scopes;
    return r;
}
bool accepted(Slot slot, const Bytes &bytes) {
    return !std::holds_alternative<RecordUnreadable>(decode_record(slot, bytes));
}
bool refused(Slot slot, const Bytes &bytes) {
    return std::holds_alternative<RecordUnreadable>(decode_record(slot, bytes));
}
// decode(bytes) equals the fields, and encode(decode(bytes)) == bytes.
void check_grant_round_trip(Slot slot, const Bytes &bytes, const GrantFields &f) {
    auto decoded = decode_record(slot, bytes);
    auto *g = std::get_if<GrantRecord>(&decoded);
    QVERIFY(g);
    QCOMPARE(static_cast<unsigned>(g->role), f.role);
    QCOMPARE(static_cast<unsigned>(g->state), f.state);
    QCOMPARE(static_cast<unsigned>(g->reason), f.reason);
    QCOMPARE(g->generation, f.generation);
    QCOMPARE(g->client_id, f.client_id);
    QCOMPARE(g->user_id, f.user_id);
    QCOMPARE(g->login, f.login);
    QCOMPARE(text_of(g->access_token.bytes()), f.access);
    QCOMPARE(text_of(g->refresh_token.bytes()), f.refresh);
    QCOMPARE(g->expires_utc_ms, f.expires);
    QCOMPARE(g->scopes.values, f.scopes);
    QCOMPARE(bytes_of(encode_record(*g).bytes()), bytes);
}
Bytes with_byte(Bytes bytes, std::size_t at, unsigned char value) {
    bytes.at(at) = value;
    return bytes;
}
} // namespace

class TwitchRecords : public QObject {
    Q_OBJECT
  private slots:
    void V01_application_validated() {
        auto v1 = from_hex(v1_hex);
        QCOMPARE(bytes_of(encode_record(
                              ApplicationRecord{"cid-A", SecretBytes::copy_of(bytes_of("sec-1"))})
                              .bytes()),
                 v1);
        auto decoded = decode_record(Slot::application, v1);
        auto *app = std::get_if<ApplicationRecord>(&decoded);
        QVERIFY(app);
        QCOMPARE(app->client_id, std::string("cid-A"));
        QCOMPARE(text_of(app->client_secret.bytes()), std::string("sec-1"));
        QCOMPARE(bytes_of(encode_record(*app).bytes()), v1);
    }
    void V03_bot_absent_generation_3() {
        QCOMPARE(bytes_of(encode_record(to_record(v3_fields())).bytes()), from_hex(v3_hex));
        check_grant_round_trip(Slot::bot, from_hex(v3_hex), v3_fields());
    }
    void V04_broadcaster_active() {
        QCOMPARE(bytes_of(encode_record(to_record(v4_fields())).bytes()), from_hex(v4_hex));
        check_grant_round_trip(Slot::broadcaster, from_hex(v4_hex), v4_fields());
    }
    void V05_unsorted_scopes_refused() {
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        auto f = v4_fields();
        f.scopes = {"chat:read", "bot:x"};
        QVERIFY(refused(Slot::broadcaster, grant_bytes(f)));
    }
    void V06_role_slot_mismatch_refused() {
        QVERIFY(accepted(Slot::bot, from_hex(v3_hex)));
        QVERIFY(refused(Slot::broadcaster, from_hex(v3_hex)));
    }
    void V07_trailing_and_truncated_refused() {
        auto v1 = from_hex(v1_hex);
        QVERIFY(accepted(Slot::application, v1));
        auto trailing = v1;
        trailing.push_back(0x00);
        QVERIFY(refused(Slot::application, trailing));
        QVERIFY(refused(Slot::application, Bytes(v1.begin(), v1.end() - 1)));
    }
    void V08_grant_rule_violations_refused() {
        QVERIFY(accepted(Slot::bot, from_hex(v3_hex)));
        auto absent_with_token = v3_fields();
        absent_with_token.access = "A"; // access token 0001 41
        QVERIFY(refused(Slot::bot, grant_bytes(absent_with_token)));
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        QVERIFY(refused(Slot::broadcaster,
                        with_byte(from_hex(v4_hex), 7, 0x01))); // reason 01 on active
    }
    void V09_unknown_tags_refused() {
        auto v1 = from_hex(v1_hex), v4 = from_hex(v4_hex);
        QVERIFY(accepted(Slot::application, v1));
        QVERIFY(accepted(Slot::broadcaster, v4));
        QVERIFY(refused(Slot::broadcaster, with_byte(v4, 3, 0x02))); // version 02
        QVERIFY(refused(Slot::broadcaster, with_byte(v4, 6, 0x06))); // state 06
        QVERIFY(refused(Slot::application, with_byte(v1, 5, 0x02))); // application state 02
        QVERIFY(refused(Slot::application, with_byte(v1, 4, 0x02))); // kind 02
        QVERIFY(refused(Slot::broadcaster, with_byte(v4, 4, 0x02)));
    }
    void V10_refresh_in_flight_accepted() {
        auto f = v4_fields();
        f.state = 4;
        check_grant_round_trip(Slot::broadcaster, with_byte(from_hex(v4_hex), 6, 0x04), f);
    }
    void V11_canonical_rewrite_of_v10() {
        QCOMPARE(bytes_of(encode_record(to_record(v11_fields())).bytes()), from_hex(v11_hex));
        check_grant_round_trip(Slot::broadcaster, from_hex(v11_hex), v11_fields());
    }
    void V13_removed_state_05_refused() {
        QVERIFY(accepted(Slot::broadcaster, from_hex(v4_hex)));
        QVERIFY(refused(Slot::broadcaster, with_byte(from_hex(v4_hex), 6, 0x05)));
    }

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
        row("M08_rolled_back_commit_error_busy", T::rolled_back, E::busy, rolled_back, failed,
            false);
        row("M09_committed_work_exception", T::committed, E::work_exception, wt, terminal, true);
        row("M10_protocol_error:committed", T::committed, E::protocol_error, wt, terminal, true);
        row("M10_protocol_error:not_started", T::not_started, E::protocol_error, wt, terminal,
            true);
        row("M10_protocol_error:rolled_back", T::rolled_back, E::protocol_error, wt, terminal,
            true);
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

QTEST_GUILESS_MAIN(TwitchRecords)
#include "records_tests.moc"
