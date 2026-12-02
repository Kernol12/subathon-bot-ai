// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 (#750) tests stage PR2b: interruption and playback reads on the
// STORAGE-027 populated store. K5-K8: replacement evidence (C7 750.11, 750.30, 750.35);
// K10, K12, K13: presence and conditional presence (C3, C4); K14: N/N+1 per family
// (750.2); W4i: the interruption W4 constants (750.2, C2); R3: the review cell reserve
// (750.16, C5). Row IDs and anchors are in the PR body.
// fixture.hpp first: its intake helpers name core::ContributionReview, which the
// contribution review headers of the STORAGE-027 fixture would make ambiguous.
#include "fixture.hpp"

#include "contribution_review_writer_access.hpp"
#include "interruption_fixture.hpp"
#include <QScopeGuard>
#include <QSqlError>
#include <QSqlQuery>
#include <QTest>

namespace sf = storage_027_fixture;
namespace si = storage_025_interruption;
namespace d = subathon::server::detail;
using namespace subathon::server;
using namespace subathon::server::milestone_interruption;
using storage_025::attempt;
using storage_025::Caught;
using storage_025::of;
using storage_025::Outcome;

namespace {
// Main's exact cumulative result allowance for the healthy revision-1 lookup: 6 cells x 8 B,
// confirmed by measurement on main (PR #1095 body, Measured literals). C5 "Existing guards"
// charges the `:1416` CASE's projected cell, so B must need the same allowance.
constexpr qsizetype lookup_allowance = 48;

// Runs one statement on a side connection to `path` with CHECKs ignored.
void side_exec(const QString &path, const QString &sql, const QList<QVariant> &values = {}) {
    storage_025::Side side(path);
    storage_025::require(side.open() && side.exec("PRAGMA ignore_check_constraints=ON") &&
                             side.exec(sql, values),
                         "side statement");
}
bool ok(const Outcome &o) {
    return o.caught.type.isEmpty() && o.result.transaction == TransactionOutcome::committed;
}
// Runs `call` in one unit of work and keeps its disposition.
Outcome staged(SqliteWriter &w, std::optional<Disposition> &out,
               std::function<Disposition(const SqliteWorkSession &)> call) {
    return attempt(w, [&out, call](SqliteWorkContext c) {
        const auto s = c.begin();
        out = call(s);
        s.commit();
    });
}

// R3: the row-unit review reserve is ceiling 512 x 104 result cells (Reserve table :531;
// sqlite_writer.cpp:721-729). Main's replacement lookup returns 6 cells: the catalog row
// (2), the v21 marker (1), the schema probe (0, LIMIT 0) and the attempt row (3). C5
// excludes added companion cells from result_cells, so B must need the same 6.
constexpr qsizetype review_cells = 512 * 104;
constexpr qsizetype lookup_review_cells = 2 + 1 + 0 + 3;
// Uses exactly `cells` review result cells with plain SELECTs of 1,000-column rows, so
// R3's exact and one-below cases use the same number of filler rows (54 of 512).
void consume_cells(const SqliteWorkSession &s, qsizetype cells) {
    QStringList wide;
    for (int i = 0; i < 1000; ++i)
        wide.append("0");
    if (const auto rows = cells / 1000)
        (void)s.execute({"WITH RECURSIVE c(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM c) SELECT " +
                             wide.join(',') + " FROM c LIMIT ?",
                         {rows}});
    if (const auto rest = cells % 1000)
        (void)s.execute({"SELECT " + wide.mid(0, int(rest)).join(','), {}});
}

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

// The released successor of K14's claim rows: application and edit released, so the
// queued revision-1 attempt can be claimed through replacement_job (:1448-1465).
struct ClaimStore {
    sf::Populated f;
    SelectedVersion version;
    ClaimStore() {
        si::release_application(f);
        sf::advance_fixture(f.db);
        sf::Authority owner;
        const auto key = sf::replace(f);
        const auto bound = sf::bind_replace(f.db, owner, key);
        version =
            sf::commit(f.db, owner, key, Disposition::committed, bound.get()).versions.front();
        si::release_edit(f);
    }
    Outcome claim(std::optional<Disposition> &out) {
        struct Any final : ReplacementDispatchAuthority {
            bool allows(const ReplacementJob &) override { return true; }
        };
        return staged(f.db.writer(), out, [this](const SqliteWorkSession &s) {
            Any dispatch;
            return claim_replacement(s, sf::edited(f), version, 1, dispatch);
        });
    }
};

// The edit-origin bonus successor of the existing bonus budget test (20,000 ms, 8-byte
// payload), selected and ready for apply_replacement_bonus.
struct BonusStore {
    si::BonusProducer f{true};
    Command cmd;
    sf::Authority authority;
    SelectedVersion version;
    BonusStore() {
        sf::advance_fixture(f.db);
        const auto target = f.target();
        const Replacement patch{1, {MilestoneActionKind::bonus, "award", "award-20"}};
        cmd =
            Command{sf::edit::track, "k14-bonus", sf::edit::actor, ReplaceIntent{target, {patch}}};
        authority.captures = {{patch, {}, {}, {}, 20000}};
        authority.historical_bonuses = {{target, {1, f.action}, 30000}};
        const auto preview = sf::bind_replace(f.db, authority, cmd);
        version = sf::commit(f.db, authority, cmd, Disposition::committed, preview.get())
                      .versions.front();
    }
    Outcome apply(std::optional<Disposition> &out) {
        return staged(f.db.writer(), out, [this](const SqliteWorkSession &s) {
            si::BonusPorts bonus(f, false);
            return apply_replacement_bonus(s, authority, bonus, cmd, version);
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

    // R3 (Reserve table :531-532; 750.16): inside one row-unit review (entered through the
    // existing detail::ContributionReviewWriterAccess::meter), the replacement lookup
    // fits when exactly its 6 cells remain, and one cell fewer is result_limit, with the
    // same filler rows in both cases, so the row ceiling is not the limit: the charge
    // against the review cell reserve equals main's.
    void reviewCellReserveKeepsMainCharge_data() {
        QTest::addColumn<qsizetype>("pre_consumed");
        QTest::addColumn<bool>("fits");
        QTest::newRow("exact") << review_cells - lookup_review_cells << true;
        QTest::newRow("one-below") << review_cells - lookup_review_cells + 1 << false;
    }
    void reviewCellReserveKeepsMainCharge() {
        QFETCH(qsizetype, pre_consumed);
        QFETCH(bool, fits);
        Successor s;
        const auto o = attempt(s.f.db.writer(), [&](SqliteWorkContext c) {
            const auto session = c.begin();
            d::ContributionReviewWriterAccess::meter(session, true);
            consume_cells(session, pre_consumed);
            storage_025::require(
                lookup_replacement_attempt(session, sf::edited(s.f), s.version, 1).has_value(),
                "the attempt row is selected");
            session.rollback();
        });
        if (fits) {
            QVERIFY2(o.caught.type.isEmpty(), qPrintable(o.caught.text()));
        } else {
            EXPECT(o, of(WorkError::result_limit));
        }
    }

    // K10 (presence :546; sqlite_milestone_interruption.cpp:290): the middle bonus slot's
    // revision is max(edit event revision). A TEXT revision there refuses the Stop with
    // invalid_stored_data, as on main; it is never read as "not started".
    void bonusSlotRevision_data() {
        QTest::addColumn<bool>("text_revision");
        QTest::newRow("healthy") << false;
        QTest::newRow("K10-text-revision") << true;
    }
    void bonusSlotRevision() {
        QFETCH(bool, text_revision);
        sf::Populated f({.edit_slots = 2, .middle_bonus = true});
        sf::advance_fixture(f.db);
        if (text_revision)
            side_exec(f.db.path(), "INSERT INTO main.subathon_milestone_edit_events "
                                   "VALUES(X'622d65646974',2,'x',0,NULL,NULL)");
        sf::Authority owner;
        const auto cmd = sf::stop("stop-k10", sf::edited(f));
        std::optional<Disposition> d;
        const auto o = staged(f.db.writer(), d, [&](const SqliteWorkSession &s) {
            return stage_command(s, owner, cmd, nullptr).disposition;
        });
        if (text_revision) {
            EXPECT(o, of(SqliteBundleStorageReason::invalid_stored_data));
        } else {
            QVERIFY2(ok(o) && d == Disposition::committed, qPrintable(o.caught.text()));
        }
    }

    // K12, K13 (C3 "Conditional presence" :355; sqlite_milestone_playback.cpp:92): a late
    // playback of the committed playing instance. With the stored attempt matching (the
    // predicate true), a TEXT capability refuses with invalid_stored_data through
    // integer() (:113), never the isNull() path to refused (:243-244). With the predicate
    // false (the stored attempt bytes no longer match the request, which still passes
    // validate_stop's attempt check at :80) the capability is absent and the request is
    // refused, as on main. "healthy" is the exact instance's replay.
    void lateCapability_data() {
        QTest::addColumn<bool>("text_capability");
        QTest::addColumn<bool>("other_attempt");
        QTest::addColumn<int>("disposition"); // -1: invalid_stored_data
        QTest::newRow("healthy") << false << false << int(Disposition::replay);
        QTest::newRow("K12-predicate-true") << true << false << -1;
        QTest::newRow("K13-predicate-false") << true << true << int(Disposition::refused);
    }
    void lateCapability() {
        QFETCH(bool, text_capability);
        QFETCH(bool, other_attempt);
        QFETCH(int, disposition);
        sf::Populated f({.audio_job = true});
        si::release_application(f);
        si::release_edit(f);
        si::Dispatch dispatch;
        f.db.write([&](const auto &s) {
            QVERIFY(claim_milestone_edit_job(s, f.job, 1, dispatch).disposition ==
                    DeliveryDisposition::changed);
        });
        sf::advance_fixture(f.db);
        sf::Authority port;
        PlaybackInstance playing{sf::edited(f),
                                 1,
                                 {},
                                 2,
                                 "audio-adapter",
                                 "desktop-audio-1",
                                 "runtime-1",
                                 StopCapability::supported};
        port.observed_playback = {playing};
        const auto cmd = sf::stop("stop-playing", sf::edited(f), QueueChoice::continue_queue);
        QCOMPARE(sf::commit(f.db, port, cmd, Disposition::committed).playback_intents.size(),
                 size_t(1));
        if (text_capability)
            side_exec(f.db.path(),
                      "UPDATE main.subathon_milestone_playback_instances SET capability='x'");
        if (other_attempt)
            side_exec(f.db.path(),
                      "UPDATE main.subathon_milestone_playback_instances SET attempt=X'ff'");
        const auto late = playing;
        si::PlaybackOwner owner;
        std::optional<Disposition> d;
        const auto o = staged(f.db.writer(), d, [&](const SqliteWorkSession &s) {
            return stage_late_playback(s, owner, {sf::edit::track, cmd.operation, late});
        });
        if (disposition < 0) {
            EXPECT(o, of(SqliteBundleStorageReason::invalid_stored_data));
        } else {
            QVERIFY2(ok(o), qPrintable(o.caught.text()));
            QCOMPARE(int(*d), disposition);
        }
    }

    // V750I2c-3 (C5, 750.15; Refusals "Milestone and delivery"): the late-playback lookup
    // (sqlite_milestone_playback.cpp:92) reads only length(handoff) on main and refuses a
    // handoff outside 1..4,096 B with invalid_stored_data (:114-116). With a 64 MiB handoff
    // under a 32 MiB process heap limit (the M1 witness's sizes), the guarded lookup must
    // reach that same refusal; it must never copy the stored handoff into memory first.
    // Control: under the same limit a plain read of the handoff fails with SQLite error 7.
    void lateHandoffOversizedUnderHeapLimit() {
        sf::Populated f({.audio_job = true});
        si::release_application(f);
        si::release_edit(f);
        si::Dispatch dispatch;
        f.db.write([&](const auto &s) {
            QVERIFY(claim_milestone_edit_job(s, f.job, 1, dispatch).disposition ==
                    DeliveryDisposition::changed);
        });
        sf::advance_fixture(f.db);
        sf::Authority port;
        PlaybackInstance playing{sf::edited(f),
                                 1,
                                 {},
                                 2,
                                 "audio-adapter",
                                 "desktop-audio-1",
                                 "runtime-1",
                                 StopCapability::supported};
        port.observed_playback = {playing};
        const auto cmd = sf::stop("stop-playing", sf::edited(f), QueueChoice::continue_queue);
        QCOMPARE(sf::commit(f.db, port, cmd, Disposition::committed).playback_intents.size(),
                 size_t(1));
        side_exec(
            f.db.path(),
            "UPDATE main.subathon_milestone_playback_instances SET handoff=zeroblob(67108864)");
        side_exec(f.db.path(), "PRAGMA hard_heap_limit=33554432");
        const auto unlimited =
            qScopeGuard([&] { side_exec(f.db.path(), "PRAGMA hard_heap_limit=0"); });
        QString control;
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "v750i2c3-control");
            db.setDatabaseName(f.db.path());
            storage_025::require(db.open(), "open the control connection");
            QSqlQuery query(db);
            if (!query.exec("SELECT handoff FROM main.subathon_milestone_playback_instances") ||
                !query.next() || query.lastError().isValid())
                control = query.lastError().nativeErrorCode();
            else
                control = "read " + QString::number(query.value(0).toByteArray().size());
        }
        QSqlDatabase::removeDatabase("v750i2c3-control");
        QCOMPARE(control, QString("7"));
        si::PlaybackOwner owner;
        std::optional<Disposition> disposition;
        const auto o = staged(f.db.writer(), disposition, [&](const SqliteWorkSession &s) {
            return stage_late_playback(s, owner, {sf::edit::track, cmd.operation, playing});
        });
        EXPECT(o, of(SqliteBundleStorageReason::invalid_stored_data));
    }

    // K14 (750.2 N/N+1 per family; Refusals :502-503): the reference bound 4096 and
    // automation_limit 262,144 at the replacement claim (:1448-1465), the 8-byte bonus
    // payload at apply_replacement_bonus (:1762-1770), and the edit document bound
    // 8,388,608 at the edit occurrence read (sqlite_milestone_groups.cpp:178). At N the
    // value is used; at N+1 the read refuses with invalid_stored_data, as on main.
    void milestoneBounds_data() {
        QTest::addColumn<QString>("store");
        QTest::addColumn<QString>("assignment");
        QTest::addColumn<QVariant>("value");
        QTest::addColumn<bool>("refuses");
        const auto bytes = [](qsizetype n) { return QVariant(QByteArray(n, 'v')); };
        QTest::newRow("ref-N") << "claim" << "route" << bytes(4096) << false;
        QTest::newRow("ref-N+1") << "claim" << "route" << bytes(4097) << true;
        QTest::newRow("automation-N") << "claim" << "payload" << bytes(262144) << false;
        QTest::newRow("automation-N+1") << "claim" << "payload" << bytes(262145) << true;
        QTest::newRow("bonus-payload-N+1") << "bonus" << "payload" << bytes(9) << true;
        QTest::newRow("edit-document-N") << "edit" << "pad" << QVariant(8388608) << false;
        QTest::newRow("edit-document-N+1") << "edit" << "pad" << QVariant(8388609) << true;
    }
    void milestoneBounds() {
        QFETCH(QString, store);
        QFETCH(QString, assignment);
        QFETCH(QVariant, value);
        QFETCH(bool, refuses);
        std::optional<Disposition> d;
        Outcome o;
        if (store == "claim") {
            ClaimStore c;
            side_exec(c.f.db.path(),
                      "UPDATE main.subathon_milestone_slot_versions SET " + assignment + "=?",
                      {value});
            o = c.claim(d);
        } else if (store == "bonus") {
            BonusStore b;
            side_exec(b.f.db.path(),
                      "UPDATE main.subathon_milestone_slot_versions SET " + assignment + "=?",
                      {value});
            o = b.apply(d);
        } else {
            milestone_target_edit_fixture::File f;
            const auto earn = milestone_target_edit_fixture::single(
                "bonus", {"B", 175},
                {{milestone_target_edit_fixture::b, MilestoneActionChoice::run}});
            QVERIFY(f.confirm(earn, f.preview(earn)).result.has_value());
            // Every edit row pads: the committed result audit padded to exactly `value`
            // bytes (N or N+1); the occurrence read decodes only the audit prefix
            // (groups.cpp:225-251).
            storage_025::Side side(f.db.path);
            QVERIFY(side.open() && side.exec("PRAGMA ignore_check_constraints=ON"));
            auto padded = side.scalar("SELECT result FROM main.subathon_milestone_edit_operations")
                              .toByteArray();
            padded.append(QByteArray(value.toLongLong() - padded.size(), '\0'));
            QVERIFY(
                side.exec("UPDATE main.subathon_milestone_edit_operations SET result=?", {padded}));
            o = staged(*f.db.writer, d, [](const SqliteWorkSession &s) {
                (void)SqliteMilestoneGroupStore(s).pending();
                return Disposition::committed;
            });
        }
        if (refuses) {
            EXPECT(o, of(SqliteBundleStorageReason::invalid_stored_data));
        } else {
            QVERIFY2(ok(o) && d == Disposition::committed, qPrintable(o.caught.text()));
        }
    }

    // W4 constants (750.2, R750U-2; C2): automation_limit 262,144 and the reference
    // constant 4096 at the replacement claim (:1457), and the bonus payload width 8 at
    // apply_replacement_bonus (:1762). Red today: the stub observation hook observes nothing.
    void interruptionConstantsEqualTheirLiterals() {
        ClaimStore c;
        BonusStore b;
        storage_025::Observed seen; // After setup: only the claim and the apply are observed.
        std::optional<Disposition> disposition;
        QVERIFY(ok(c.claim(disposition)));
        QVERIFY(ok(b.apply(disposition)));
        QVERIFY2(!seen.statements.isEmpty(), "guarded statements observed");
        QVERIFY(seen.has("payload", d::GuardKind::document, 262144));
        QVERIFY(seen.has("route", d::GuardKind::ref, 4096));
        QVERIFY(seen.has("qualified_sender", d::GuardKind::ref, 4096));
        QVERIFY(seen.has("payload", d::GuardKind::document, 8));
    }

    // W5 (750.17, 750.38; C5): the replacement claim and the bonus apply keep real width <=
    // accounted + 10,245 B and <= 65,536 B for every guarded statement; the claim's slot
    // read (sqlite_milestone_interruption.cpp:1457), pinned by its route entry, ran. Red
    // today: the stub observes nothing.
    void guardedWidthsWithinBounds() {
        ClaimStore c;
        BonusStore b;
        storage_025::Observed seen;
        std::optional<Disposition> disposition;
        QVERIFY(ok(c.claim(disposition)));
        QVERIFY(ok(b.apply(disposition)));
        QVERIFY2(!seen.statements.isEmpty(), "guarded statements observed");
        QCOMPARE(seen.width_violation(), QString());
        QVERIFY(seen.ran({"FROM subathon_milestone_slot_versions WHERE installation=? AND "
                          "track=? AND version=? LIMIT 2",
                          "route", d::GuardKind::ref}));
    }
};

QTEST_GUILESS_MAIN(Storage025InterruptionTests)
#include "interruption_tests.moc"
