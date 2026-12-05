// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 (#750) V750I2c-3, a playback memory witness (C5, 750.15). Standalone, as M1:
// `PRAGMA hard_heap_limit` is process-wide and SQLite only ever lowers it, so once set it
// holds for the rest of the process. Both stores are therefore prepared before the limit
// is set, and this executable holds only this case.
//
// The late-playback lookup (sqlite_milestone_playback.cpp:92-93) reads only
// length(handoff) on main and refuses a handoff outside 1..4,096 B with
// invalid_stored_data (:114-116; Refusals "Milestone and delivery"), with the predicate
// true or false. With a 64 MiB stored handoff under a 32 MiB heap limit (M1's sizes) the
// guarded lookup must reach that same refusal; it must never copy the stored handoff
// into memory first. Control: under the same limit a plain read of the handoff fails
// with SQLite error 7.
// fixture.hpp first: its intake helpers name core::ContributionReview, which the
// contribution review headers of the STORAGE-027 fixture would make ambiguous.
#include "fixture.hpp"

#include "interruption_fixture.hpp"
#include <QSqlError>
#include <QSqlQuery>
#include <QTest>

namespace sf = storage_027_fixture;
namespace si = storage_025_interruption;
using namespace subathon::server;
using namespace subathon::server::milestone_interruption;
using storage_025::attempt;
using storage_025::of;
using storage_025::Outcome;

namespace {
// Runs one statement on a side connection to `path` with CHECKs ignored.
void side_exec(const QString &path, const QString &sql) {
    storage_025::Side side(path);
    storage_025::require(side.open() && side.exec("PRAGMA ignore_check_constraints=ON") &&
                             side.exec(sql),
                         "side statement");
}

// A committed playing instance of the K12/K13 setup whose stored handoff is 64 MiB.
// `other_attempt` makes the lookup predicate false (K13's stored attempt X'ff').
struct LatePlaying {
    sf::Populated f{{.audio_job = true}};
    PlaybackInstance playing{sf::edited(f),
                             1,
                             {},
                             2,
                             "audio-adapter",
                             "desktop-audio-1",
                             "runtime-1",
                             StopCapability::supported};
    Command cmd = sf::stop("stop-playing", sf::edited(f), QueueChoice::continue_queue);
    explicit LatePlaying(bool other_attempt) {
        si::release_application(f);
        si::release_edit(f);
        si::Dispatch dispatch;
        f.db.write([&](const auto &s) {
            storage_025::require(claim_milestone_edit_job(s, f.job, 1, dispatch).disposition ==
                                     DeliveryDisposition::changed,
                                 "the edit job is claimed");
        });
        sf::advance_fixture(f.db);
        sf::Authority port;
        port.observed_playback = {playing};
        storage_025::require(
            sf::commit(f.db, port, cmd, Disposition::committed).playback_intents.size() == 1,
            "one playback intent is committed");
        side_exec(
            f.db.path(),
            "UPDATE main.subathon_milestone_playback_instances SET handoff=zeroblob(67108864)");
        if (other_attempt)
            side_exec(f.db.path(),
                      "UPDATE main.subathon_milestone_playback_instances SET attempt=X'ff'");
    }
    // The native error of a plain read of the stored handoff, or its size when it fits.
    QString plain_read() {
        QString result;
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "v750i2c3-control");
            db.setDatabaseName(f.db.path());
            storage_025::require(db.open(), "open the control connection");
            QSqlQuery query(db);
            if (!query.exec("SELECT handoff FROM main.subathon_milestone_playback_instances") ||
                !query.next() || query.lastError().isValid())
                result = query.lastError().nativeErrorCode();
            else
                result = "read " + QString::number(query.value(0).toByteArray().size());
        }
        QSqlDatabase::removeDatabase("v750i2c3-control");
        return result;
    }
    Outcome late() {
        return attempt(f.db.writer(), [this](SqliteWorkContext c) {
            const auto s = c.begin();
            si::PlaybackOwner owner;
            (void)stage_late_playback(s, owner, {sf::edit::track, cmd.operation, playing});
            s.commit();
        });
    }
};
} // namespace

class Storage025HeapPlaybackTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void lateHandoffOversizedUnderHeapLimit() {
        LatePlaying predicate_true(false);
        LatePlaying predicate_false(true);
        // Not reset afterwards: the pragma only accepts a positive value below the current limit.
        side_exec(predicate_true.f.db.path(), "PRAGMA hard_heap_limit=33554432");
        QCOMPARE(predicate_true.plain_read(), QString("7"));
        const auto o_true = predicate_true.late();
        QVERIFY2(o_true.caught == of(SqliteBundleStorageReason::invalid_stored_data),
                 qPrintable("predicate true: caught " + o_true.caught.text()));
        QCOMPARE(o_true.result.transaction, TransactionOutcome::rolled_back);
        const auto o_false = predicate_false.late();
        QVERIFY2(o_false.caught == of(SqliteBundleStorageReason::invalid_stored_data),
                 qPrintable("predicate false: caught " + o_false.caught.text()));
        QCOMPARE(o_false.result.transaction, TransactionOutcome::rolled_back);
    }
};

QTEST_GUILESS_MAIN(Storage025HeapPlaybackTests)
#include "heap_playback_tests.moc"
