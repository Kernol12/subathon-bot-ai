// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 (#750) PR3a: C11 intake receipt rows (L7, L8 intake) on the STORAGE-026
// populated store. The setup repeats evidenceOwnership phase 2 of
// storage_026/receipts_tests.cpp:868-901: the live intake's evidence creates original
// contribution 0, and the history peer's evidence gate reads it through original()
// (sqlite_connector_intake_receipt.cpp:259, the :262 c.contribution_id bytes(8) entry).
#include "fixture.hpp"

#include "../storage_026/receipt_fixture.hpp"
#include "../storage_026/transition_fixture.hpp"

using namespace storage_026_fixture;

namespace {
// The peer's evidence gate in one writer unit: the returned status and original, or
// the typed exception.
QString gate(CatalogFile &db, const ManagedInput &input) {
    QString got = "none";
    (void)qt_test_support::run_work(
        db.writer(),
        [&](auto ctx) -> QVariant {
            const auto s = ctx.begin();
            try {
                const auto e = connector_intake::select_evidence(s, managed_input(input));
                got = QString("status:%1 original:%2")
                          .arg(int(e.status))
                          .arg(e.original ? QString::number(e.original->value) : "none");
            } catch (const SqliteReceiptInputFailure &e) {
                got = "SqliteReceiptInputFailure:" + QString::number(int(e.error()));
                throw;
            } catch (const SqliteWorkFailure &e) {
                got = "SqliteWorkFailure:" + QString::number(int(e.error()));
                throw;
            }
            return 1;
        },
        10000);
    return got;
}
} // namespace

class Storage025IntakeTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // L7: a 9-byte contribution_id (bytes(8), withheld in B) is invalid_codec on main
    // and in B (refusal table, sqlite_receipts.cpp:696-698). L8: an id larger than the
    // unit's whole cumulative result allowance (its size is the declared allowance + 1, not
    // an edge) is SqliteWorkFailure(result_limit) on main and in B, which charges the
    // withheld value the same (over-allowance table, C5).
    void originalContributionId_data() {
        QTest::addColumn<int>("size");
        QTest::addColumn<QString>("expected");
        QTest::newRow("healthy")
            << 8
            << QString("status:%1 original:0").arg(int(connector_intake::EvidenceStatus::may_link));
        QTest::newRow("L7-nine-bytes")
            << 9
            << "SqliteReceiptInputFailure:" +
                   QString::number(int(SqliteReceiptInputError::invalid_codec));
        QTest::newRow("L8-over-allowance")
            << int(profile().result_value_bytes + 1)
            << "SqliteWorkFailure:" + QString::number(int(WorkError::result_limit));
    }
    void originalContributionId() {
        QFETCH(int, size);
        QFETCH(QString, expected);
        check([&] {
            Populated f;
            f.install();
            for (int i = 1; i <= 6; ++i)
                (void)f.intake("unmanaged-" + std::to_string(i));
            const auto live = managed("L", 8000, "60s/VL");
            const auto history = managed("H", 9000, "120s/VH");
            const auto live_id = legacy_receipt(f.db, live);
            const auto history_id = legacy_receipt(f.db, history);
            advance(f.db);
            stage_scope(f.db, "main");
            peer_anchors(f.db, live, live_id, history, history_id);
            f.db.reopen();
            require(evidence(f.db, live, live_id).contribution_id == core::ContributionId{0},
                    "The live evidence creates original contribution 0");
            // The corrupt id is written beside the open writer (CHECKs ignored).
            storage_025::Side side(f.db.path());
            QVERIFY(side.open() && side.exec("PRAGMA ignore_check_constraints=ON"));
            if (size != 8)
                QVERIFY(side.exec("UPDATE main.subathon_contributions SET contribution_id=?",
                                  {QByteArray(size, '\0')}));
            QCOMPARE(side.rows("SELECT typeof(contribution_id),length(contribution_id) "
                               "FROM main.subathon_contributions"),
                     (SqlRows{{QString("blob"), size}}));
            QCOMPARE(gate(f.db, history), expected);
        });
    }

    // W5 (750.17, 750.38; C5): the peer's evidence gate keeps real width <= accounted +
    // 10,245 B and <= 65,536 B for every guarded statement; the original-contribution read
    // (sqlite_connector_intake_receipt.cpp:262) ran. Red today: the stub observes nothing.
    void guardedWidthsWithinBounds() {
        check([&] {
            Populated f;
            f.install();
            for (int i = 1; i <= 6; ++i)
                (void)f.intake("unmanaged-" + std::to_string(i));
            const auto live = managed("L", 8000, "60s/VL");
            const auto history = managed("H", 9000, "120s/VH");
            const auto live_id = legacy_receipt(f.db, live);
            const auto history_id = legacy_receipt(f.db, history);
            advance(f.db);
            stage_scope(f.db, "main");
            peer_anchors(f.db, live, live_id, history, history_id);
            f.db.reopen();
            require(evidence(f.db, live, live_id).contribution_id == core::ContributionId{0},
                    "The live evidence creates original contribution 0");
            storage_025::Observed seen;
            QCOMPARE(gate(f.db, history),
                     QString("status:%1 original:0")
                         .arg(int(connector_intake::EvidenceStatus::may_link)));
            QVERIFY2(!seen.statements.isEmpty(), "guarded statements observed");
            QCOMPARE(seen.width_violation(), QString());
            QVERIFY(seen.ran(
                {"FROM main.subathon_contributions c LEFT JOIN "
                 "main.subathon_contribution_observations o ON "
                 "o.receipt_id=c.original_receipt_id LEFT JOIN main.subathon_receipts r ON "
                 "r.receipt_id=c.original_receipt_id WHERE c.activity_provider=? AND "
                 "c.activity_source_account=? AND c.activity_namespace=? AND c.activity_id=?"}));
        });
    }
};

QTEST_GUILESS_MAIN(Storage025IntakeTests)
#include "intake_tests.moc"
