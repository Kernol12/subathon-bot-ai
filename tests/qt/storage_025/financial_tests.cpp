// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 (#750) tests stage PR2a: financial refund rows. Every row keeps main's
// outcome (750.7): the Refusals table gives financial values over their bound
// invalid_stored_data, C3 sends fixed-width and in-bound bytes(8) cells to the
// decoder as on main, and the over-allowance table keeps result_limit. Row IDs (F1...)
// and anchors are in the PR body.
#include "../support/sqlite_financial_refunds_fixture.hpp"
#include "fixture.hpp"
#include <QTest>

using namespace storage_025;
namespace fr = financial_refund_fixture;
using fr::CK;
using fr::Number;

namespace {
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

    // F6 (Over-allowance :516): a refund document above the remaining writer allowance,
    // read through the financial module's own one(), fails the work with
    // SqliteWorkFailure(result_limit). 300000 B is over document_bytes (withheld under
    // C3) and over the 131072 B allowance.
    void refundDocumentOverAllowanceIsResultLimit() {
        fr::File f;
        fr::Effects effects;
        const auto c = accepted(f, effects, false);
        set_cell(f, "document=?", QByteArray(300000, 'd'));
        auto limits = fr::limits();
        limits.result_value_bytes = 131072;
        f.reopen(limits);
        const auto o = lookup(f, c.operation);
        EXPECT(o, of(WorkError::result_limit));
        QCOMPARE(o.result.error, WorkError::result_limit);
    }
};

QTEST_GUILESS_MAIN(Storage025FinancialTests)
#include "financial_tests.moc"
