// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 (#750) tests stage PR2a: financial refund rows. Every row keeps main's
// outcome (750.7): the Refusals table gives financial values over their bound
// invalid_stored_data, C3 sends fixed-width and in-bound bytes(8) cells to the
// decoder as on main, and the over-allowance table keeps result_limit. Row IDs (F1...)
// and anchors are in the PR body.
// fixture.hpp first: its intake helpers name core::ContributionReview, which the live
// fixture's contribution_review.hpp would make ambiguous.
#include "fixture.hpp"

#include "../support/sqlite_financial_refunds_fixture.hpp"
#include "../support/sqlite_live_financial_refunds_fixture.hpp"
#include "sqlite_selected_record_read.hpp"
#include <QTest>

using namespace storage_025;
namespace fr = financial_refund_fixture;
namespace lf = live_financial_refund_fixture;
namespace d = subathon::server::detail;
using fr::CK;
using fr::D;
using fr::Number;

namespace {
// W5's designated statements by main's whole FROM-to-end text (PR body, I750T-W5): the
// financial journal read (sqlite_financial_refunds.cpp:528) and the selected metadata reads
// (sqlite_selected_metadata_p.hpp:390, :405).
// :405 shares its tail with the metadata pass (:50, P), so it is pinned by its ref entry.
const QList<Observed::Site> w5_financial_sites{
    {"FROM main.subathon_financial_refunds WHERE operation_scope=? AND operation_ref=?", "document",
     d::GuardKind::document},
    {"FROM main.subathon_app_components WHERE operation_scope=? AND operation_ref=? AND "
     "request_ordinal=? AND target_ref IS NOT NULL LIMIT 4"},
    {"FROM main.subathon_app_reversals WHERE operation_scope=? AND operation_ref=? LIMIT ?",
     "original_scope", d::GuardKind::ref}};
// Entitlement literals of the existing financial suite's first quarter refund of 5.00 of
// 20.00 (sqlite_financial_refunds_tests.cpp first_quarter), reproduced as data.
FinancialEntitlement first_quarter() {
    FinancialEntitlement p{fr::fraction(0),
                           fr::fraction(5),
                           fr::fraction(1, 4),
                           false,
                           GroupedRefundEntitlement{{fr::original, 1, CK::main_delta},
                                                    1,
                                                    0,
                                                    {},
                                                    {75000, 0},
                                                    fr::fraction(75000),
                                                    fr::fraction(0),
                                                    -75000,
                                                    0},
                           {}};
    p.components.push_back({2,
                            {fr::original, 2, CK::score},
                            0,
                            0,
                            10000000,
                            -10000000,
                            fr::fraction(1, 4),
                            fr::fraction(10000000),
                            fr::fraction(0),
                            false});
    p.components.push_back({3,
                            {fr::original, 3, CK::whole_count},
                            0,
                            0,
                            0,
                            0,
                            fr::fraction(1, 4),
                            fr::fraction(7, 4),
                            fr::fraction(7, 4),
                            false});
    return p;
}
// One accepted refund "r1"; with `milestone` it is held for a deficit (a timer hold).
FinancialRefundCommand accepted(fr::File &f, fr::Effects &effects, bool milestone) {
    auto c =
        f.command("r1", f.refund("r1-delivery", subathon::core::ReceiptMoney{"5.00", "EUR"}), 0);
    if (milestone) {
        f.move_main("elapsed-to-50000", 50000);
        c.expected_state_token = f.head().token;
        effects.milestone = true;
    } else {
        effects.apply(-75000, 0, {75000});
    }
    (void)f.accept(c, first_quarter(), effects);
    return c;
}
Outcome lookup(fr::File &f, const ApplicationOperationKey &key,
               std::optional<FinancialRefundRecord> *found = nullptr) {
    return attempt(*f.writer, [&key, found](SqliteWorkContext c) {
        const auto s = c.begin();
        auto r = SqliteFinancialRefundStore(s).lookup(key);
        require(r.has_value(), "the refund operation is found");
        if (found)
            *found = std::move(r);
        s.commit();
    });
}
// Writes one cell of refund r1's journal row; the bound value keeps its storage class.
void set_cell(fr::File &f, const QString &assignment, const QVariant &value) {
    Side side(f.path);
    require(side.open() && side.exec("PRAGMA ignore_check_constraints=ON") &&
                side.exec("UPDATE main.subathon_financial_refunds SET " + assignment +
                              " WHERE operation_scope=X'74657374' AND operation_ref=X'7231'",
                          {value}),
            "side update of refund r1");
}
// An authorized target edit that lowers milestone A from 2,000 to 600, below the committed
// score 1,100 of the live fixture, so it completes A; occurrence "a-edit" joins the prefix
// as an edit-origin member (origin 1).
struct AddTargetAuthority final : MilestoneEditAuthority {
    std::optional<MilestoneEditFacts> select(const SqliteWorkSession &s, const MilestoneEditActor &,
                                             const MilestoneEditIntent &) override {
        const auto head = SqliteApplicationBundleStore(s).read_state();
        require(head.has_value(), "the live head exists");
        return MilestoneEditFacts{
            head->configuration_ref,
            "captures",
            "grant",
            {"edit-lifecycle", head->timer, head->time_debt_ms, {}, {}, {}, true, true},
            true,
            true,
            true,
            "edited-definition",
            "edited-prefix",
            {{"A", {"a-edit"}, {}, {}, {}}}};
    }
};
// The live suite's score credit (400 + 700 other = 1,100), track A at 2,000, then the edit.
std::unique_ptr<lf::Fixture> live_store_with_edit_member() {
    auto f = std::make_unique<lf::Fixture>(
        fr::OriginalCredit{
            .amount = "400", .requested = 0, .main = 0, .cap_tail = 0, .score = 400, .count = 8000},
        fr::FileSeed{.main_before = 15, .other_score = 700, .omit_time = true}, false);
    f->file.write([](const auto &s) {
        require(initialize_milestone_track(s, {lf::track,
                                               "cfg",
                                               "initial-definition",
                                               "initial-prefix",
                                               {{"A", 2000}},
                                               std::vector<MilestoneTrackSeed::Member>{}}),
                "track with A above the score");
    });
    AddTargetAuthority authority;
    const MilestoneEditActor who{"tester", "edit-session"};
    const MilestoneEditIntent intent{{lf::track, "add-a"},
                                     {"tester", "decision-add-a"},
                                     {{"A", 600}},
                                     {{{"a-edit"}, MilestoneActionChoice::run}}};
    std::shared_ptr<const MilestoneEditBinding> binding;
    f->file.write([&](const auto &s) {
        binding = preview_milestone_target_edit(s, authority, who, intent).confirmation;
        require(binding != nullptr, "the edit is eligible");
    });
    f->file.write([&](const auto &s) {
        const auto r = confirm_milestone_target_edit(s, authority, who, intent, *binding);
        require(r.result && r.result->achievements.size() == 1, "the edit completes A");
    });
    require(f->file.rows("SELECT m.origin FROM subathon_milestone_prefix_members m JOIN "
                         "subathon_milestone_prefix_heads h "
                         "USING(installation_ref,track_ref,prefix_revision)") == SqlRows{{1}},
            "the current prefix holds one edit-origin member");
    return f;
}
// F5b store (750.41 row 5c): the same live original and scores, a second committed
// application test/member-app, and a track whose completed prefix (A at 600) has that
// application as its origin, through its released milestone group (v19: a terminal-
// partition catalog, so ms::prefix verifies the origin, track_read.hpp:56-57).
std::unique_ptr<lf::Fixture> live_store_with_application_member() {
    auto f = std::make_unique<lf::Fixture>(
        fr::OriginalCredit{
            .amount = "400", .requested = 0, .main = 0, .cap_tail = 0, .score = 400, .count = 8000},
        fr::FileSeed{.main_before = 15, .other_score = 700, .omit_time = true}, false);
    f->move("member-app", f->file.head().timer);
    f->file.write([](const auto &s) {
        (void)s.execute({"INSERT INTO main.subathon_milestone_groups VALUES(?,?,?,1,?,?,600,700,?,"
                         "NULL,NULL,1)",
                         {QByteArray("occ-app"), QByteArray("test"), QByteArray("member-app"),
                          QByteArray("A"), QByteArray("member-definition"), QByteArray("ctx")}});
        require(initialize_milestone_track(s, {lf::track,
                                               "cfg",
                                               "initial-definition",
                                               "initial-prefix",
                                               {{"A", 600}},
                                               std::vector<MilestoneTrackSeed::Member>{
                                                   {{"A", "member-definition", 600, 700, "ctx"},
                                                    {"test", "member-app"},
                                                    {"occ-app"}}}}),
                "track whose prefix origin is test/member-app");
    });
    return f;
}
// The live suite's non-crossing score refund of 100 of 400 (l7 "current-target-equality").
FinancialEntitlement reverse_100() {
    const auto r = fr::fraction(100, 400);
    return lf::quote(0, 1000, 4000, false, {},
                     {lf::link(CK::score, 1, 1, 0, 0, 100, r, 100, false),
                      lf::link(CK::whole_count, 2, 2, 0, 0, 0, r, r * 8000, false)});
}
bool ok(const Outcome &o) {
    return o.caught.type.isEmpty() && o.result.transaction == TransactionOutcome::committed;
}
} // namespace

#define EXPECT(o, expected)                                                                        \
    QVERIFY2((o).caught == (expected), qPrintable("caught " + (o).caught.text()));                 \
    QCOMPARE((o).result.transaction, TransactionOutcome::rolled_back)

class Storage025FinancialTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // F1 (750.2 N+1, Refusals :498-499; presence :600-601): refund r1's journal cells over
    // their bounds or of the wrong class refuse with invalid_stored_data, as on main.
    void refundJournalCellsRefuse_data() {
        QTest::addColumn<QString>("assignment");
        QTest::addColumn<QVariant>("value");
        QTest::newRow("document-N+1") << "document=?" << QVariant(QByteArray(262145, 'd'));
        QTest::newRow("document-text") << "document=?" << QVariant(QString("d"));
        QTest::newRow("hold-ref-N+1") << "hold_ref=?" << QVariant(QByteArray(4097, 'h'));
    }
    void refundJournalCellsRefuse() {
        QFETCH(QString, assignment);
        QFETCH(QVariant, value);
        fr::File f;
        fr::Effects effects;
        const auto c = accepted(f, effects, false);
        QVERIFY(ok(lookup(f, c.operation))); // Precondition: the closure is valid.
        set_cell(f, assignment, value);
        EXPECT(lookup(f, c.operation), of(SqliteBundleStorageReason::invalid_stored_data));
    }

    // F2 (C3 `bytes`; gates item 4): an 8-byte TEXT receipt_id with the key's exact octets
    // reaches the toByteArray() comparison as on main, so the refund is read unchanged.
    void receiptIdEightByteTextDecodesAsMain() {
        fr::File f;
        fr::Effects effects;
        const auto c = accepted(f, effects, false);
        set_cell(f, "receipt_id=CAST(? AS TEXT)", encode_receipt_uint64(c.receipt.value));
        std::optional<FinancialRefundRecord> found;
        const auto o = lookup(f, c.operation, &found);
        QVERIFY2(ok(o), qPrintable(o.caught.text()));
        QCOMPARE(found->refund_receipt.id.value, c.receipt.value);
    }

    // F3 (C3 fixed-width cells, 750.29/750.32): a REAL is never withheld; its bytes are
    // its decimal text, not the 8-byte key, so the comparison refuses as on main.
    void receiptIdRealDecodesAsMain() {
        fr::File f;
        fr::Effects effects;
        const auto c = accepted(f, effects, false);
        set_cell(f, "receipt_id=?", QVariant(12345678.0));
        EXPECT(lookup(f, c.operation), of(SqliteBundleStorageReason::invalid_stored_data));
    }

    // F4 (Refusals :501; sqlite_financial_refunds.cpp:1474): a held refund's subject that
    // is not 8 bytes refuses the timer resolution with SqlitePlanInputFailure(invalid_codec).
    void heldSubjectWidthRefusesWithInvalidCodec() {
        fr::File f{fr::OriginalCredit{.milestone = true}};
        fr::Effects effects;
        (void)accepted(f, effects, true);
        const auto holds = f.financial_active();
        QCOMPARE(holds.size(), size_t(1));
        const auto command = f.continuation("continue", holds.front(), {holds.front().locator});
        set_cell(f, "subject=?", QByteArray(9, '\0'));
        const auto o = attempt(*f.writer, [&](SqliteWorkContext c) {
            const auto s = c.begin();
            (void)stage_financial_timer_resolution(s, command, f.authority, effects);
            s.commit();
        });
        EXPECT(o, of(SqlitePlanInputError::invalid_codec));
    }

    // I750T-C10b (advisor 750.50, V1107-3): a schema-invalid TEXT subject whose 10 bytes
    // are not valid UTF-8 (CHECK typeof='blob' AND length=8 is bypassed on the side
    // connection; BLOB affinity keeps the TEXT). Main converts it lossily to the 8-byte key
    // c2a0414243444546, decodes a contribution that is not in the store and carries on.
    // The bytes(8) entry withholds it (TEXT over 8 bytes), so the origin-subject codec at
    // sqlite_financial_refunds.cpp:1474 (5e6ead3b) refuses with invalid_codec: rolled
    // back, store unchanged, no resolution row.
    void heldSubjectLossyTextRefusesUnchanged() {
        fr::File f{fr::OriginalCredit{.milestone = true}};
        fr::Effects effects;
        (void)accepted(f, effects, true);
        const auto holds = f.financial_active();
        QCOMPARE(holds.size(), size_t(1));
        const auto command = f.continuation("continue", holds.front(), {holds.front().locator});
        set_cell(f, "subject=CAST(? AS TEXT)", QByteArray::fromHex("F08082A0414243444546"));
        Side side(f.path);
        QVERIFY(side.open());
        QCOMPARE(side.scalar("SELECT typeof(subject)||':'||octet_length(subject) FROM "
                             "main.subathon_financial_refunds WHERE operation_scope=X'74657374' "
                             "AND operation_ref=X'7231'")
                     .toString(),
                 QString("text:10"));
        const auto before = side.snapshot();
        const auto o = attempt(*f.writer, [&](SqliteWorkContext c) {
            const auto s = c.begin();
            (void)stage_financial_timer_resolution(s, command, f.authority, effects);
            s.commit();
        });
        EXPECT(o, of(SqlitePlanInputError::invalid_codec));
        QCOMPARE(side.snapshot(), before);
        QCOMPARE(side.count("subathon_financial_resolutions"), qint64(0));
    }

    // F6 (Over-allowance :516): a refund document above the remaining writer allowance,
    // read through the financial module's own one(), fails the work with
    // SqliteWorkFailure(result_limit). 300000 B is over document_bytes (withheld under
    // C3) and over the 131072 B allowance.
    void refundDocumentOverAllowanceIsResultLimit() {
        fr::File f;
        fr::Effects effects;
        const auto c = accepted(f, effects, false);
        auto limits = fr::limits();
        limits.result_value_bytes = 131072;
        f.reopen(limits);
        QVERIFY(ok(lookup(f, c.operation))); // Control: the healthy closure fits 131072 B.
        set_cell(f, "document=?", QByteArray(300000, 'd'));
        const auto o = lookup(f, c.operation);
        EXPECT(o, of(WorkError::result_limit));
        QCOMPARE(o.result.error, WorkError::result_limit);
    }

    // F5, F5c (750.7 example as corrected by T2; 750.40-750.42; Over-allowance :516). A live
    // refund always runs the :1361 milestone-crossing path, which reads the whole prefix.
    // Above the remaining 2 MiB allowance, the edit-origin member's operation result (F5,
    // sqlite_milestone_groups.cpp:178) or a BLOB definition target (F5c, track_read :99-102)
    // fails the work with SqliteWorkFailure(result_limit); :1364-1365 is never reached. A
    // 9 B BLOB target within the allowance is refused(unavailable), main's outcome.
    void liveCrossingPathKeepsResultLimit_data() {
        QTest::addColumn<QString>("corruption");
        QTest::addColumn<int>("disposition"); // -1: the work fails with result_limit
        QTest::newRow("healthy") << "" << int(D::applied);
        QTest::newRow("F5-edit-result-over-allowance")
            << "UPDATE subathon_milestone_edit_operations SET result=zeroblob(2097152)" << -1;
        QTest::newRow("F5c-target-blob-over-allowance")
            << "UPDATE subathon_milestone_definition_targets SET "
               "target_micro_points=zeroblob(2097152)"
            << -1;
        QTest::newRow("F5c-target-blob-within-allowance")
            << "UPDATE subathon_milestone_definition_targets SET target_micro_points=zeroblob(9)"
            << int(D::unavailable);
    }
    void liveCrossingPathKeepsResultLimit() {
        QFETCH(QString, corruption);
        QFETCH(int, disposition);
        const auto f = live_store_with_edit_member();
        auto limits = fr::limits();
        limits.result_value_bytes = 2097152;
        f->file.reopen(limits);
        if (!corruption.isEmpty()) {
            Side side(f->file.path);
            QVERIFY(side.open() && side.exec("PRAGMA ignore_check_constraints=ON") &&
                    side.exec(corruption));
        }
        const auto c = f->command("cross", "100", 0);
        std::optional<FinancialWorkReply> reply;
        const auto o = attempt(*f->file.writer, [&](SqliteWorkContext work) {
            const auto s = work.begin();
            reply = f->stage(s, c, reverse_100());
            s.commit();
        });
        if (disposition < 0) {
            EXPECT(o, of(WorkError::result_limit));
            QVERIFY2(!reply, "no reply: :1364-1365 is never reached");
        } else {
            QVERIFY2(ok(o) && reply, qPrintable(o.caught.text()));
            QCOMPARE(int(reply->disposition), disposition);
        }
    }

    // F5b (750.41 row 5c; 750.7 example as corrected by T2 :517; Over-allowance table "through
    // Access / the bundle"). The same no-crossing refund at the same 2 MiB allowance as F5, on
    // a store whose prefix origin test/member-app carries the terminal-partition result format
    // (terminal_partition::result_format), so ms::prefix verifies it through the bundle lookup
    // (sqlite_milestone_detail.hpp:24-34). A 2,097,152 B advance_explanation, the first row the
    // lookup reads (bundle_access.cpp:551), fails it with SqliteBundleStorageFailure
    // (result_limit), which financial_refund_application.cpp:154-156 re-throws: no reply. The
    // controls are applied: no change, and the same 2 MiB cell without the partitioned format
    // (the origin is then never looked up, sqlite_milestone_detail.hpp:31-32).
    void partitionedOriginKeepsResultLimit_data() {
        QTest::addColumn<bool>("partitioned");
        QTest::addColumn<bool>("oversized");
        QTest::newRow("healthy") << false << false;
        QTest::newRow("oversized-unpartitioned") << false << true;
        QTest::newRow("F5b-partitioned-origin-over-allowance") << true << true;
    }
    void partitionedOriginKeepsResultLimit() {
        QFETCH(bool, partitioned);
        QFETCH(bool, oversized);
        const auto f = live_store_with_application_member();
        auto limits = fr::limits();
        limits.result_value_bytes = 2097152;
        f->file.reopen(limits);
        Side side(f->file.path);
        QVERIFY(side.open() && side.exec("PRAGMA ignore_check_constraints=ON"));
        const QString key =
            " WHERE operation_scope=X'74657374' AND operation_ref=X'6d656d6265722d617070'";
        if (partitioned)
            QVERIFY(side.exec("UPDATE subathon_app_results SET format_ref=?" + key,
                              {QByteArray("subathon.internal.application-result.v2")}));
        if (oversized)
            QVERIFY(side.exec("UPDATE subathon_app_operations SET "
                              "advance_explanation=zeroblob(2097152)" +
                              key));
        const auto c = f->command("cross", "100", 0);
        std::optional<FinancialWorkReply> reply;
        const auto o = attempt(*f->file.writer, [&](SqliteWorkContext work) {
            const auto s = work.begin();
            reply = f->stage(s, c, reverse_100());
            s.commit();
        });
        if (partitioned) {
            EXPECT(o, of(SqliteBundleStorageReason::result_limit));
            QVERIFY2(!reply, "no reply: :1364-1365 is never reached");
        } else {
            QVERIFY2(ok(o) && reply, qPrintable(o.caught.text()));
            QCOMPARE(reply->disposition, D::applied);
        }
    }

    // F5b control (750.46; I750T-C10; follow-up #1100 owns any change of this outcome): the F5b
    // store with the terminal-partition format alone, an invalid bundle cell on the
    // :1361/prefix path. The origin's lookup refuses it through Access::fail, which rolls the
    // session back first (sqlite_application_bundle_access.cpp:124-132); the catch at
    // financial_refund_application.cpp:154-156 absorbs invalid_stored_data, and the work ends
    // with SqliteWorkFailure(session_closed): no reply leaves the rolled-back work and nothing
    // is written (main's outcome, kept under 750.7). The in-body value stage() returns before
    // the unit's COMMIT is not a reply of the work, so it is not asserted.
    void partitionedOriginInvalidCellClosesSession() {
        const auto f = live_store_with_application_member();
        auto limits = fr::limits();
        limits.result_value_bytes = 2097152;
        f->file.reopen(limits);
        Side side(f->file.path);
        QVERIFY(side.open() && side.exec("PRAGMA ignore_check_constraints=ON") &&
                side.exec("UPDATE subathon_app_results SET format_ref=? WHERE "
                          "operation_scope=X'74657374' AND operation_ref=X'6d656d6265722d617070'",
                          {QByteArray("subathon.internal.application-result.v2")}));
        const auto c = f->command("cross", "100", 0); // Commits the raw refund intake first.
        const auto before = side.snapshot();
        std::optional<FinancialWorkReply> reply;
        const auto o = attempt(*f->file.writer, [&](SqliteWorkContext work) {
            const auto s = work.begin();
            reply = f->stage(s, c, reverse_100());
            s.commit();
        });
        EXPECT(o, of(WorkError::session_closed));
        QCOMPARE(o.result.error, WorkError::session_closed);
        QCOMPARE(side.snapshot(), before);
    }

    // W4 constants (750.2, R750U-2; C2): fs::document_limit 262,144, the reference constant
    // 4096 and the bytes(8) width, at refund r1's journal read (:528). Red today: the stub
    // observation hook observes nothing.
    void financialConstantsEqualTheirLiterals() {
        fr::File f;
        fr::Effects effects;
        const auto c = accepted(f, effects, false);
        Observed seen;
        QVERIFY(ok(lookup(f, c.operation)));
        QVERIFY2(!seen.statements.isEmpty(), "guarded statements observed");
        QVERIFY(seen.has("document", d::GuardKind::document, 262144));
        QVERIFY(seen.has("hold_ref", d::GuardKind::ref, 4096));
        QVERIFY(seen.has("receipt_id", d::GuardKind::bytes, 8));
    }

    // W5 (750.17, 750.38; C5): refund r1's journal read (:528) and the selected read of its
    // reversal application, which reads the reversal links (sqlite_selected_metadata_p.hpp:405)
    // and the original's selected basis (:390), keep real width <= accounted + 10,245 B and
    // <= 65,536 B; each designated statement ran. Red today: the stub observes nothing.
    void guardedWidthsWithinBounds() {
        fr::File f;
        fr::Effects effects;
        const auto c = accepted(f, effects, false);
        Observed seen;
        QVERIFY(ok(lookup(f, c.operation)));
        QVERIFY(ok(attempt(*f.writer, [&c](SqliteWorkContext work) {
            const auto s = work.begin();
            require(!std::holds_alternative<selected_record_read::Failure>(
                        selected_record_read::read_application(s, c.operation, {})),
                    "selected refund application read");
            s.commit();
        })));
        QVERIFY2(!seen.statements.isEmpty(), "guarded statements observed");
        QCOMPARE(seen.width_violation(), QString());
        for (const auto &site : w5_financial_sites)
            QVERIFY2(seen.ran(site), qPrintable(site.tail));
    }
};

QTEST_GUILESS_MAIN(Storage025FinancialTests)
#include "financial_tests.moc"
