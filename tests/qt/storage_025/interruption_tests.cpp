// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 (#750) tests stage PR2b: interruption replacement evidence (C7 750.11,
// 750.30, 750.35). Row IDs (K5...) and anchors are in the PR body.
// fixture.hpp first: its intake helpers name core::ContributionReview, which the
// contribution review headers of the STORAGE-027 fixture would make ambiguous.
#include "fixture.hpp"

#include "../storage_027/command_fixture.hpp"
#include <QTest>

namespace sf = storage_027_fixture;
using namespace subathon::server;
using namespace subathon::server::milestone_interruption;
using storage_025::attempt;
using storage_025::Caught;
using storage_025::of;
using storage_025::Outcome;

namespace {
// Main's exact cumulative result allowance for the healthy revision-1 lookup, measured on
// main (PR body, Measured literals). C5 "Existing guards" charges the `:1416` CASE's
// projected cell, so B must need the same allowance.
constexpr qsizetype lookup_allowance = 48;

// A committed Replace leaves one successor slot version whose revision-1 attempt is queued.
struct Successor {
    sf::Populated f;
    SelectedVersion version;
    Successor() {
        sf::advance_fixture(f.db);
        sf::Authority owner;
        const auto key = sf::replace(f);
        const auto bound = sf::bind_replace(f.db, owner, key);
        version =
            sf::commit(f.db, owner, key, Disposition::committed, bound.get()).versions.front();
    }
    // Writes one attempt cell from a side connection with CHECKs ignored.
    void set(const QString &assignments, const QVariant &value) {
        storage_025::Side side(f.db.path());
        storage_025::require(side.open() && side.exec("PRAGMA ignore_check_constraints=ON") &&
                                 side.exec("UPDATE main.subathon_milestone_slot_attempts SET " +
                                               assignments + " WHERE version=?",
                                           {value, version.version}),
                             "side update of the successor attempt");
    }
    Outcome lookup(qint64 revision, std::optional<ReplacementAttempt> *found = nullptr) {
        return attempt(f.db.writer(), [&, revision, found](SqliteWorkContext c) {
            const auto s = c.begin();
            auto r = lookup_replacement_attempt(s, sf::edited(f), version, revision);
            storage_025::require(r.has_value(), "the attempt row is selected");
            if (found)
                *found = std::move(r);
            s.commit();
        });
    }
};
} // namespace

#define EXPECT(o, expected)                                                                        \
    QVERIFY2((o).caught == (expected), qPrintable("caught " + (o).caught.text()));                 \
    QCOMPARE((o).result.transaction, TransactionOutcome::rolled_back)

class Storage025InterruptionTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // K5, K7 (C7 `sqlite_milestone_interruption.cpp:1436`; 750.30, 750.35): at revision 1
    // (queued, no evidence needed) any non-NULL evidence the `:1416` CASE hides refuses
    // with invalid_stored_data instead of passing as evidence-free. "healthy" is the control.
    void revisionOneEvidence_data() {
        QTest::addColumn<QVariant>("evidence");
        QTest::addColumn<bool>("refuses");
        QTest::newRow("healthy") << QVariant() << false;
        QTest::newRow("K5-evidence-4097") << QVariant(QByteArray(4097, 'e')) << true;
        QTest::newRow("K7-evidence-text") << QVariant(QString("e")) << true;
        QTest::newRow("K7-evidence-empty-blob") << QVariant(QByteArray("", 0)) << true;
    }
    void revisionOneEvidence() {
        QFETCH(QVariant, evidence);
        QFETCH(bool, refuses);
        Successor s;
        s.set("evidence=?", evidence);
        std::optional<ReplacementAttempt> found;
        const auto o = s.lookup(1, &found);
        if (refuses) {
            EXPECT(o, of(SqliteBundleStorageReason::invalid_stored_data));
        } else {
            QVERIFY2(o.caught.type.isEmpty(), qPrintable(o.caught.text()));
            QCOMPARE(found->revision, 1);
            QCOMPARE(found->state, DeliveryJobState::queued);
        }
    }

    // K6 (C7 750.30; C5 "Existing guards" :369): K5 at the allowance edge. The hidden
    // evidence is charged as main's projected cell (8 B NULL), so the refusal stays
    // invalid_stored_data and never becomes result_limit.
    void revisionOneEvidenceAtAllowanceEdge() {
        Successor s;
        auto limits = sf::profile();
        limits.result_value_bytes = lookup_allowance;
        s.f.db.reopen(limits);
        QVERIFY2(s.lookup(1).caught.type.isEmpty(), "control: the healthy row fits exactly");
        s.set("evidence=?", QByteArray(4097, 'e'));
        EXPECT(s.lookup(1), of(SqliteBundleStorageReason::invalid_stored_data));
    }

    // K8 (C7 750.30 control): a row that needs evidence (revision 2, failed) with 4097 B is
    // refused, as on main.
    void neededOversizedEvidenceRefuses() {
        Successor s;
        s.set("revision=2,state=" + QString::number(int(DeliveryJobState::failed)) + ",evidence=?",
              QByteArray(4097, 'e'));
        EXPECT(s.lookup(2), of(SqliteBundleStorageReason::invalid_stored_data));
    }
};

QTEST_GUILESS_MAIN(Storage025InterruptionTests)
#include "interruption_tests.moc"
