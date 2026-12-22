// SPDX-License-Identifier: GPL-3.0-or-later
#include "../support/restart_store_copy.hpp"
#include "fixture.hpp"
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>
using namespace scene_sql;
namespace {
const QByteArray a("A"), b("B"), c("C"), l("L\0x", 3);
void root(Store &db, Tables &expected, bool published = false) {
    const SceneDraftBase base = published ? SceneDraftBase(live) : KnownNoLive{};
    db.call(create(base)).expect(accepted("A", false, base));
    append(expected, a, {}, published ? QVariant(l) : QVariant{});
    require(same(db.rows(), expected), "Exact root and nullable publication bytes");
}
void failCommit(Store &db) {
    // The trigger leaves a deferred orphan. Only the actual COMMIT fails.
    db.sql("CREATE TRIGGER fault AFTER UPDATE ON subathon_scene_drafts BEGIN "
           "INSERT INTO subathon_scene_revisions VALUES(X'49',X'53',X'58',X'58',NULL,X'01'); END");
}
class Drafts : public QObject {
    Q_OBJECT
  private slots:
    void examples_data() {
        QTest::addColumn<int>("example");
        int i = 0;
        for (auto name :
             {"no-live", "publication", "edit", "repeat-create", "repeat-edit", "changed-base",
              "missing", "stale", "reuse", "other-scene", "model", "mismatch"})
            QTest::newRow(name) << i++;
    }
    void examples() {
        QFETCH(int, example);
        scenario([&] {
            Store db;
            db.init();
            Tables rows;
            if (example <= 2) {
                root(db, rows, example != 0);
                if (example == 2) {
                    db.call(edit()).expect(accepted("B", false, live));
                    append(rows, b, a, l);
                }
            } else {
                if (example != 6 && example < 10) {
                    root(db, rows);
                    db.call(edit()).expect(accepted("B"));
                    append(rows, b, a);
                    if (example == 4) {
                        db.call(edit("B", "C")).expect(accepted("C"));
                        append(rows, c, b);
                    }
                } else {
                    // A working control on a separate store leaves the target empty.
                    Store control;
                    control.init();
                    Tables good;
                    root(control, good);
                }
                auto before = db.rows();
                require(same(before, rows), "Exact pre-call state");
                auto request = create();
                switch (example) {
                case 3:
                    db.call(request).expect(accepted("A", true), Tx::rolled_back);
                    break;
                case 4:
                    db.call(edit()).expect(accepted("B", true), Tx::rolled_back);
                    break;
                case 5:
                    db.call(create(live))
                        .expect(SceneDraftRefusal{Fault::draft_exists}, Tx::rolled_back);
                    break;
                case 6:
                    db.call(edit()).expect(SceneDraftRefusal{Fault::draft_not_found},
                                           Tx::rolled_back);
                    break;
                case 7:
                    db.call(edit("A", "C"))
                        .expect(SceneDraftRefusal{Fault::stale_head}, Tx::rolled_back);
                    break;
                case 8:
                    db.call(edit("B", "A"))
                        .expect(SceneDraftRefusal{Fault::revision_id_reused}, Tx::rolled_back);
                    break;
                case 9:
                    request.scene = {"T"};
                    request.content = empty("B", "T");
                    db.call(request).expect(accepted("B", false, KnownNoLive{}, "T"));
                    append(rows, b, {}, {}, "T");
                    break;
                case 10:
                    request.content.model_version = "unknown";
                    db.call(request).expect(
                        SceneContentRefusal{SceneContentFault::unknown_model_version},
                        Tx::not_started);
                    break;
                case 11:
                    request.content.scene = {"T"};
                    db.call(request).expect(SceneDraftRefusal{Fault::scene_mismatch},
                                            Tx::not_started);
                    break;
                }
                if (example != 9)
                    require(same(before, db.rows()), "Replay/refusal leaves both tables unchanged");
                if (example == 6) {
                    root(db, rows);
                    db.call(edit()).expect(accepted("B"));
                    append(rows, b, a);
                }
            }
            require(same(db.rows(), rows), "Exact final state");
        });
    }
    void failure_data() {
        QTest::addColumn<int>("step");
        int i = 0;
        for (auto name : {"begin", "find-draft", "find-revision", "insert", "put", "commit"})
            QTest::newRow(name) << i++;
    }
    void failure() {
        QFETCH(int, step);
        scenario([&] {
            Store db;
            db.init();
            Tables rows;
            root(db, rows);
            raw::Observer observer(db.path);
            switch (step) {
            case 0:
                observer.rows("BEGIN IMMEDIATE");
                break;
            case 1:
                raw::corrupt(db.path, {"UPDATE subathon_scene_drafts SET base_id=''"});
                break;
            case 2:
                db.sql("INSERT INTO subathon_scene_revisions "
                       "VALUES(X'49',X'53',X'42',X'44',X'41',X'01')");
                break;
            case 3:
                db.sql("CREATE TRIGGER fault BEFORE INSERT ON subathon_scene_revisions BEGIN "
                       "SELECT RAISE(ABORT,'insert'); END");
                break;
            case 4:
                db.sql("CREATE TRIGGER fault BEFORE UPDATE ON subathon_scene_drafts BEGIN SELECT "
                       "RAISE(ABORT,'update'); END");
                break;
            case 5:
                failCommit(db);
                break;
            }
            const auto before = db.rows();
            auto r = db.call(edit());
            require(std::holds_alternative<SceneDraftStorageError>(r.value) && !r.work.value &&
                        r.work.transaction == (step ? Tx::rolled_back : Tx::not_started) &&
                        (step || r.work.error == WorkError::busy),
                    "Known uncommitted storage failure");
            require(same(before, db.rows()), "Atomic failure");
            if (!step)
                observer.rows("ROLLBACK");
            else if (step == 1)
                db.sql("UPDATE subathon_scene_drafts SET base_id=NULL");
            else if (step == 2)
                db.sql("DELETE FROM subathon_scene_revisions WHERE revision_id=X'42'");
            else
                db.sql("DROP TRIGGER fault");
            db.call(edit()).expect(accepted("B"));
            append(rows, b, a);
            require(same(rows, db.rows()), "Same writer remains usable");
        });
    }
    void lost_data() {
        QTest::addColumn<bool>("landed");
        QTest::addColumn<bool>("later");
        QTest::newRow("landed") << true << false;
        QTest::newRow("rolled-back") << false << false;
        QTest::newRow("landed-moved") << true << true;
        QTest::newRow("rolled-back-moved") << false << true;
    }
    void lost() {
        QFETCH(bool, landed);
        QFETCH(bool, later);
        scenario([&] {
            Store original;
            original.init();
            Tables rows;
            root(original, rows);
            if (!landed)
                failCommit(original);
            using namespace subathon::server::testing;
            require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                        original.writer, landed ? WorkControlFault::lose_next_commit_ack
                                                : WorkControlFault::lose_next_rollback_ack) ==
                        StorageError::none,
                    "Arm real control loss");
            const auto r = original.call(edit());
            require(r.work.transaction == Tx::outcome_unknown &&
                        r.work.error == WorkError::uncertain_outcome && !r.work.value &&
                        std::holds_alternative<std::monostate>(r.value),
                    "Only uncertainty escapes");
            Store next;
            require(next.writer.open(original.path) == StorageError::restart_required,
                    "Canonical path latched");
            next.path = restart_store::copy(original.path);
            if (!landed)
                next.sql("DROP TRIGGER fault");
            else
                append(rows, b, a);
            next.open();
            require(same(next.rows(), rows), "One attempt before restart");
            if (later) {
                next.call(edit(landed ? "B" : "A", "C")).expect(accepted("C"));
                append(rows, c, landed ? b : a);
            }
            const auto retry = next.call(edit());
            if (landed)
                retry.expect(accepted("B", true), Tx::rolled_back);
            else if (later)
                retry.expect(SceneDraftRefusal{Fault::stale_head}, Tx::rolled_back);
            else {
                retry.expect(accepted("B"));
                append(rows, b, a);
            }
            require(same(next.rows(), rows), "Identical explicit retry, exact parent chain");
        });
    }
    void destruction() {
        scenario([] {
            Store db;
            db.init();
            Tables rows;
            root(db, rows);
            bool visible = false;
            auto r = raw::outcome(db.writer, [&](auto ctx) {
                SqliteSceneDraftRepository repo(ctx, "I");
                auto tx = repo.begin();
                SceneRevisionRecord revision{empty("B"), {"D"}, SceneRevisionId{"A"}};
                tx->insert_revision(revision);
                tx->put_draft(accepted("B").draft);
                visible = tx->find_revision({"S"}, {"B"}) == revision &&
                          tx->find_draft({"S"}, {"D"}) == accepted("B").draft;
                return 1;
            });
            require(visible && r.transaction == Tx::rolled_back &&
                        r.error == WorkError::not_committed && !r.value && same(rows, db.rows()),
                    "Destructor rolls back visible writes");
        });
    }
    void refusedAdmission() {
        scenario([] {
            Store db;
            Answer r;
            require(enqueue_create(db.writer, "I", create(), r.done()) == StorageError::not_open,
                    "Closed admission");
            QCoreApplication::processEvents();
            require(!r.count && !QFile::exists(db.path), "No callback or effects");
            db.init();
            Tables rows;
            root(db, rows);
        });
    }
    void editors() {
        scenario([] {
            Store db;
            db.init();
            Tables rows;
            root(db, rows);
            Answer first, second;
            require(enqueue_edit(db.writer, "I", edit(), first.done()) == StorageError::none &&
                        enqueue_edit(db.writer, "I", edit("A", "C"), second.done()) ==
                            StorageError::none,
                    "Two queued edits");
            first.wait();
            second.wait();
            first.expect(accepted("B"));
            second.expect(SceneDraftRefusal{Fault::stale_head}, Tx::rolled_back);
            append(rows, b, a);
            require(same(db.rows(), rows), "FIFO winner only");
        });
    }
};
} // namespace
QTEST_GUILESS_MAIN(Drafts)
#include "drafts_tests.moc"
