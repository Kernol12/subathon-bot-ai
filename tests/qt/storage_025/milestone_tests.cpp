// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 (#750) tests stage PR2a: milestone presence rows. C7 (750.9, 750.11):
// a withheld non-NULL cell at a presence site refuses instead of reading as absent.
// Presence section: withheld cells that main already refuses keep refusing. Row IDs
// (K1...) and anchors are in the PR body.
#include "../support/milestone_target_edit_fixture.hpp"
#include "fixture.hpp"
#include "sqlite_milestone_track_read.hpp"
#include <QTest>
#include <subathon/server/milestone_group_decisions.hpp>
#include <subathon/server/sqlite_milestone_groups.hpp>

using namespace storage_025;
namespace mte = milestone_target_edit_fixture;
namespace ms = subathon::server::milestone_edit_sql;
namespace d = subathon::server::detail;

namespace {
const auto refused = of(SqliteBundleStorageReason::invalid_stored_data);
QByteArray oversized() { return QByteArray(4097, 'r'); } // ref bound 4096 + 1 (C2)

Outcome read(SqliteWriter &w, std::function<void(const SqliteWorkSession &)> body) {
    return attempt(w, [body](SqliteWorkContext c) {
        const auto s = c.begin();
        body(s);
        s.commit();
    });
}
bool ok(const Outcome &o) {
    return o.caught.type.isEmpty() && o.result.transaction == TransactionOutcome::committed;
}
// A side connection to the fixture's store that ignores CHECKs (foreign keys off).
std::unique_ptr<Side> side(const QString &path) {
    auto s = std::make_unique<Side>(path);
    require(s->open() && s->exec("PRAGMA ignore_check_constraints=ON"), "side connection");
    return s;
}
} // namespace

#define EXPECT(o, expected)                                                                        \
    QVERIFY2((o).caught == (expected), qPrintable("caught " + (o).caught.text()));                 \
    QCOMPARE((o).result.transaction, TransactionOutcome::rolled_back)

class Storage025MilestoneTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // K1 (C7, 750.9; sqlite_milestone_track_read.hpp:94): a present predecessor_revision
    // over the reference bound refuses; it never reads as "no predecessor".
    void predecessorRevisionWithheldRefuses() {
        mte::File f;
        const auto definition = [](const SqliteWorkSession &s) {
            require(ms::definition(s, mte::track).has_value(), "the definition head exists");
        };
        QVERIFY(ok(read(*f.db.writer, definition))); // Precondition: the store is valid.
        QVERIFY(side(f.db.path)->exec("UPDATE subathon_milestone_definition_versions SET "
                                      "predecessor_revision=? WHERE definition_revision=X'"
                                      "646566696e6974696f6e2d696e697469616c'",
                                      {oversized()}));
        EXPECT(read(*f.db.writer, definition), refused);
    }

    // K2 (C7, 750.9; sqlite_milestone_track_read.hpp:160-167): an application-origin prefix
    // member whose edit_ref is present but over the bound refuses; it is not read as NULL.
    void prefixMemberEditRefWithheldRefuses() {
        mte::File f;
        const auto prefix = [](const SqliteWorkSession &s) {
            require(ms::prefix(s, mte::track).has_value(), "the prefix head exists");
        };
        QVERIFY(ok(read(*f.db.writer, prefix))); // Precondition: the member is valid.
        QVERIFY(side(f.db.path)->exec(
            "UPDATE subathon_milestone_prefix_members SET edit_ref=? WHERE ordinal=1",
            {oversized()}));
        EXPECT(read(*f.db.writer, prefix), refused);
    }

    // K3, K4 (C7, 750.11; milestone_group_decisions.cpp:151, :159) and K9 (presence;
    // :145): the acceptance hold history of a deferred choice. "healthy" is the control.
    void acceptanceHoldHistory_data() {
        QTest::addColumn<QString>("assignments");
        QTest::addColumn<QVariant>("value");
        QTest::addColumn<bool>("refuses");
        QTest::newRow("healthy") << "" << QVariant() << false;
        QTest::newRow("K3-resolution-ref-without-resolution")
            << "resolution_actor_ref=?" << QVariant(oversized()) << true;
        QTest::newRow("K4-skip-ref-without-kind")
            << "ended_by_skip_ref=?" << QVariant(oversized()) << true;
        QTest::newRow("K9-resolution-text") << "resolution=?" << QVariant(QString("x")) << true;
    }
    void acceptanceHoldHistory() {
        QFETCH(QString, assignments);
        QFETCH(QVariant, value);
        QFETCH(bool, refuses);
        const Store store([] { return milestone_group_decisions_repository_manifest(); });
        QVERIFY(store.side->exec("INSERT INTO main.subathon_milestone_acceptance_decisions "
                                 "VALUES(X'6f6363',0,1,X'61',X'64',NULL,NULL,NULL,NULL,NULL)"));
        if (!assignments.isEmpty())
            QVERIFY(store.side->exec(
                "UPDATE main.subathon_milestone_acceptance_decisions SET " + assignments, {value}));
        SqliteWriter w;
        QCOMPARE(w.open(store.path), StorageError::none);
        const auto o = read(w, [](const SqliteWorkSession &s) {
            require(SqliteMilestoneGroupDecisions(s).acceptance_audit({"occ"}).has_value(),
                    "the acceptance row is read");
        });
        if (refuses) {
            EXPECT(o, refused);
        } else {
            QVERIFY2(ok(o), qPrintable(o.caught.text()));
        }
    }

    // K11 (presence; sqlite_milestone_edit_detail.hpp:169): a bonus action's job slot must
    // be absent. A present TEXT j.action_ordinal refuses with invalid_stored_data, as on
    // main. The job column is given no affinity so the TEXT cell still joins (an INTEGER
    // column stores numeric TEXT as INTEGER); its projected storage class is checked.
    void bonusJobOrdinalTextRefuses() {
        mte::File f;
        const auto earn = mte::single("bonus", {"B", 175}, {{mte::b, MilestoneActionChoice::run}});
        QVERIFY(f.confirm(earn, f.preview(earn)).result.has_value());
        const auto pending = [](const SqliteWorkSession &s) {
            (void)SqliteMilestoneGroupStore(s).pending();
        };
        QVERIFY(ok(read(*f.db.writer, pending))); // Precondition: the bonus group is valid.
        {
            const auto s = side(f.db.path);
            const auto version = s->scalar("PRAGMA schema_version").toLongLong();
            QVERIFY(s->exec("PRAGMA writable_schema=ON"));
            QVERIFY(s->exec("UPDATE sqlite_schema SET sql=replace(sql,?,?) WHERE "
                            "name='subathon_milestone_edit_jobs'",
                            {QString("action_ordinal INTEGER NOT NULL CHECK(typeof(action_ordinal)"
                                     "='integer' AND action_ordinal>=1)"),
                             QString("action_ordinal NOT NULL")}));
            QVERIFY(s->exec(QString("PRAGMA schema_version=%1").arg(version + 1)));
            QVERIFY(s->exec("PRAGMA writable_schema=OFF"));
        }
        f.reopen();
        QVERIFY(ok(read(*f.db.writer, pending))); // Control: the schema edit alone is harmless.
        const auto s = side(f.db.path);
        QVERIFY(s->exec("INSERT INTO subathon_milestone_edit_jobs VALUES(X'696e7374616c6c',"
                        "X'747261636b',X'626f6e7573',X'622d65646974','1',0,?,X'')",
                        {QByteArray("subathon.internal.delivery-job.v1")}));
        QCOMPARE(s->rows("SELECT typeof(j.action_ordinal) FROM subathon_milestone_edit_actions a "
                         "JOIN subathon_milestone_edit_jobs j USING(occurrence_ref,action_ordinal) "
                         "WHERE a.occurrence_ref=X'622d65646974'"),
                 SqlRows{{QString("text")}});
        EXPECT(read(*f.db.writer, pending), refused);
    }

    // W4 constants (750.2, R750U-2; C2): the reference constant 4096 and
    // milestone_edit_sql::document_limit 8,388,608 at the edit occurrence read
    // (sqlite_milestone_groups.cpp:178). Red today: the stub observation hook observes nothing.
    void milestoneConstantsEqualTheirLiterals() {
        mte::File f;
        const auto earn = mte::single("bonus", {"B", 175}, {{mte::b, MilestoneActionChoice::run}});
        QVERIFY(f.confirm(earn, f.preview(earn)).result.has_value());
        Observed seen;
        QVERIFY(ok(read(*f.db.writer, [](const SqliteWorkSession &s) {
            (void)SqliteMilestoneGroupStore(s).pending();
        })));
        QVERIFY2(!seen.statements.isEmpty(), "guarded statements observed");
        QVERIFY(seen.has("o.result", d::GuardKind::document, 8388608));
        QVERIFY(seen.has("g.edit_ref", d::GuardKind::ref, 4096));
    }

    // W5 (750.17, 750.38; C5): the pending groups read keeps real width <= accounted +
    // 10,245 B and <= 65,536 B for every guarded statement; the edit occurrence read
    // (sqlite_milestone_groups.cpp:178) ran. Red today: the stub observes nothing.
    void guardedWidthsWithinBounds() {
        mte::File f;
        const auto earn = mte::single("bonus", {"B", 175}, {{mte::b, MilestoneActionChoice::run}});
        QVERIFY(f.confirm(earn, f.preview(earn)).result.has_value());
        Observed seen;
        QVERIFY(ok(read(*f.db.writer, [](const SqliteWorkSession &s) {
            (void)SqliteMilestoneGroupStore(s).pending();
        })));
        QVERIFY2(!seen.statements.isEmpty(), "guarded statements observed");
        QCOMPARE(seen.width_violation(), QString());
        QVERIFY(seen.ran(
            {"FROM main.subathon_milestone_edit_occurrences g LEFT JOIN "
             "main.subathon_milestone_edit_operations o USING(installation_ref,track_ref,edit_ref) "
             "LEFT JOIN main.subathon_milestone_definition_targets t ON "
             "(t.installation_ref,t.track_ref,t.definition_revision,t.milestone_ref)=(g."
             "installation_ref,g.track_ref,g.definition_revision,g.milestone_ref) LEFT JOIN "
             "main.subathon_milestone_edit_choices c ON c.occurrence_ref=g.occurrence_ref WHERE "
             "g.occurrence_ref=?"}));
    }
};

QTEST_GUILESS_MAIN(Storage025MilestoneTests)
#include "milestone_tests.moc"
