// SPDX-License-Identifier: GPL-3.0-or-later
#include "../api_009a/fixture.hpp"
#include "../api_009a/old_stores.hpp"
#include "../storage_035/format2/domain_advance.hpp"
#include "../storage_035/w1_heads.hpp"
#include "fixture.hpp"

using namespace storage_035_fixture;
namespace {
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
namespace domain = storage_035_domain;
const QString installation =
    "INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')";
[[maybe_unused]] void populated(const s3::DisposableFile &file, int version = 1) {
    domain::build(file, version);
    account_sessions_fixture::Observer(file.path()).rows(installation);
}
// Version 31 or 36 of format 1: its own objects, header and history, and the installation.
[[maybe_unused]] void older(const s3::DisposableFile &file, int version) {
    domain::write_first(file.path());
    domain::Observer db(file.path());
    QStringList sql = api_009a::to_format_1(version) << installation;
    QStringList later{"timer_adjustments", "scene_publications"};
    if (version == 31)
        later << "scene_revisions" << "scene_drafts" << "history_days" << "manual_history"
              << "reporting_currency" << "rate_sync_state" << "setup_sections" << "restores";
    for (const auto &table : later)
        sql << "DROP TABLE subathon_" + table;
    for (const auto &statement : sql)
        (void)db.rows(statement);
    const auto &seal = version == 31 ? overlay_v31::seal : restore_review_v36::seal;
    require(db.rows("SELECT 1 FROM sqlite_schema").size() == seal.migration.schema_objects,
            "Exactly the number of objects of its version");
}
#else
void populated(const s3::DisposableFile &file, int version = 31) {
    build_empty_v22(file);
    rebuild_v23(file);
    scene_v32::build_v31(file);
    if (version >= 32)
        history_v33::build_v32(file, 31);
    if (version >= 33)
        rate_state_v34::build_v33(file, 32);
    if (version >= 34)
        setup_sections_v35::build_v34(file, 33);
    if (version >= 35)
        restore_review_v36::build_v35(file, 34);
    if (version >= 36)
        timer_adjustments_v37::build_v36(file, 35);
    if (version == 37)
        scene_publications_v38::build_v37(file, 36);
    account_sessions_fixture::Observer(file.path())
        .rows("INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')");
}
#endif
class Upgrade : public QObject {
    Q_OBJECT
    static void emptyPastDays(const QString &path) {
        for (auto table : history_v33::tables)
            require(account_sessions_fixture::Observer(path)
                        .rows("SELECT * FROM " + rates_015::qtext(table))
                        .empty(),
                    "Opening and reading leave the past-day tables empty");
    }
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    static void starts() {
        QTest::addColumn<int>("start");
        QTest::newRow("v32") << 1;
        QTest::newRow("v36") << 2;
    }
#else
    static void starts(std::initializer_list<int> versions) {
        QTest::addColumn<int>("start");
        for (int version : versions)
            QTest::addRow("v%d", version) << version;
    }
#endif

  private slots:
#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
    // #1574 A. Without a reporting row the current file applies, also after it changes.
    void freshProgram() {
        row([] {
            api_009a::Rig rig;
            const auto first = rig.launch();
            const auto euro = rig.program->configuration();
            require(first.status == program::Status::ready && first.report &&
                        first.report->version == 38 && first.report->applied == 38,
                    "A new store runs v1-v38");
            require(euro && euro->currency == "EUR", "The file's EUR applies");
            rig.stop();
            const auto installation = [&] {
                return account_sessions_fixture::Observer(rig.db).rows(
                    "SELECT * FROM subathon_account_installation");
            };
            const auto identity = installation();
            require(identity.size() == 1, "The first start writes its installation");
            rig.write(rig.file,
                      api_009a::edit(rig.bytes, R"("currency": "EUR")", R"("currency": "GBP")"));
            const auto second = rig.launch();
            const auto pound = rig.program->configuration();
            require(second.status == program::Status::ready && second.report &&
                        second.report->applied == 0 && pound && pound->currency == "GBP",
                    "The changed file's GBP applies before Start");
            rig.stop();
            s3::expect_rows(installation(), identity, "A restart keeps the installation");
            emptyPastDays(rig.db);
            account_sessions_fixture::Observer db(rig.db);
            require(db.rows("SELECT * FROM subathon_app_head").empty(), "No application head");
            s3::expect_rows(db.rows(s3::select_history), scene_publications_v38::history38(),
                            "Exact history");
        });
    }
    void program_data() {
        QTest::addColumn<int>("start");
        QTest::newRow("overlay") << 31;
        QTest::newRow("scene") << 32;
        QTest::newRow("past-days") << 33;
        QTest::newRow("rate-state") << 34;
        QTest::newRow("setup-sections") << 35;
        QTest::newRow("restore-review") << 36;
        QTest::newRow("timer-adjustments") << 37;
    }
    void program() {
        QFETCH(int, start);
        row([start] {
            s3::DisposableFile file;
            populated(file, start);
            api_009a::Rig rig;
            rig.db = file.path();
            const auto before = file.seal();
            const auto r = rig.launch();
            rig.stop();
            require(r.status == program::Status::store_refused &&
                        r.reason == MigrationReason::feature_not_implemented &&
                        r.transaction == TransactionOutcome::rolled_back && !r.report &&
                        r.operator_reason == "This database needs its matching older server." &&
                        file.seal() == before,
                    "Program refuses the populated predecessor before writes");
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none &&
                        head(writer) == start,
                    "Authenticated predecessor");
            s3::expect_current(advance(writer), 38, 38 - start);
            const auto restarted = rig.launch();
            rig.stop();
            require(restarted.status == program::Status::ready && restarted.report &&
                        restarted.report->version == 38 && restarted.report->applied == 0,
                    "Verify upgraded installation at restart");
            require(rig.program->configuration()->currency == "EUR", "The file currency applies");
            emptyPastDays(file.path());
        });
    }
    void forgedDigest() {
        row([] {
            s3::DisposableFile file;
            populated(file);
            session_016_v26::apply_step(file, scene_v32::statements, 32, scene_v32::id,
                                        overlay_v31::digest);
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open for refusal");
            refuse(file.path(), {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                   [&](auto done) { return Fixture::enqueue(writer, {}, done); });
        });
    }
    // #1574 B and C, #1616 B1, #1682, #1875, #1588 and #445 on an older store with one edited draft
    // without a base, and one in the scene T whose base names a publication that no table holds.
    void drafts_data() { starts({32, 33, 34, 35, 36, 37}); }
    void drafts() {
        QFETCH(int, start);
        row([start] {
            s3::DisposableFile file;
            populated(file, start);
            scene_sql::Store before;
            before.path = file.path();
            before.open();
            before.call(scene_sql::create()).expect(scene_sql::accepted("A"));
            before.call(scene_sql::edit()).expect(scene_sql::accepted("B"));
            const CreateSceneDraft named{{"T"}, {"D"}, scene_sql::live, scene_sql::empty("A", "T")};
            const auto based = [](std::string id, bool replay) {
                return scene_sql::accepted(std::move(id), replay, scene_sql::live, "T");
            };
            before.call(named).expect(based("A", false));
            const auto rows = before.rows();
            s3::shutdown_writer(before.writer);
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open the predecessor");
            s3::expect_current(advance(writer), 38, 38 - start);
            scene_sql::Store after;
            after.path = file.path();
            after.open();
            require(scene_sql::same(after.rows(), rows),
                    "Draft and revision rows keep their bytes");
            after.read({scene_sql::empty("B"), {"D"}, SceneRevisionId{"A"}});
            after.call(scene_sql::edit("B", "C")).expect(scene_sql::accepted("C"));
            after.call(named).expect(based("A", true), scene_sql::Tx::rolled_back);
            after.call(EditSceneDraft{{"T"}, {"D"}, {"A"}, scene_sql::empty("B", "T")})
                .expect(based("B", false));
            require(after.sql("SELECT * FROM subathon_scene_publications").empty(),
                    "The named base makes no publication");
        });
    }
    void forgedStep_data() { starts({32, 33, 34, 35, 36, 37}); }
    void forgedStep() {
        QFETCH(int, start);
        row([start] {
            s3::DisposableFile file;
            populated(file, start);
            if (start == 32)
                session_016_v26::apply_step(file, history_v33::statements, 33, history_v33::id,
                                            scene_v32::digest);
            else if (start == 33)
                session_016_v26::apply_step(file, rate_state_v34::statements, 34,
                                            rate_state_v34::id, history_v33::digest);
            else if (start == 34)
                session_016_v26::apply_step(file, setup_sections_v35::statements, 35,
                                            setup_sections_v35::id, rate_state_v34::digest);
            else if (start == 35)
                session_016_v26::apply_step(file, restore_review_v36::statements, 36,
                                            restore_review_v36::id, setup_sections_v35::digest);
            else if (start == 36)
                session_016_v26::apply_step(file, timer_adjustments_v37::statements, 37,
                                            timer_adjustments_v37::id, restore_review_v36::digest);
            else
                session_016_v26::apply_step(file, scene_publications_v38::statements, 38,
                                            scene_publications_v38::id,
                                            timer_adjustments_v37::digest);
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open for refusal");
            refuse(file.path(), {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                   [&](auto done) { return Fixture::enqueue(writer, {}, done); });
        });
    }
    void cancelledStep_data() { starts({32, 33, 34, 35, 36, 37}); }
    void cancelledStep() {
        QFETCH(int, start);
        row([start] {
            s3::DisposableFile file;
            populated(file, start);
            account_sessions_fixture::Observer db(file.path());
            const auto history = start == 32   ? scene_v32::history32()
                                 : start == 33 ? history_v33::history33()
                                 : start == 34 ? rate_state_v34::history34()
                                 : start == 35 ? setup_sections_v35::history35()
                                 : start == 36 ? restore_review_v36::history36()
                                               : timer_adjustments_v37::history37();
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open the predecessor");
            bool reached = false;
            const auto result =
                advance(writer, {}, {[&](const MigrationProgress &p) {
                            return reached = p.version == 38 &&
                                             p.checkpoint == MigrationCheckpoint::before_commit;
                        }});
            require(reached, "The last step reaches its commit");
            s3::expect_migration_rollback(result, MigrationReason::cancelled);
            require(head(writer) == start, "The store stays at its head");
            require(db.rows("SELECT 1 FROM sqlite_schema WHERE tbl_name IN "
                            "('subathon_reporting_currency','subathon_manual_history',"
                            "'subathon_history_days','subathon_rate_sync_state',"
                            "'subathon_setup_sections','subathon_restores',"
                            "'subathon_timer_adjustments','subathon_scene_publications')")
                                .size() == (start > 32 ? history_v33::objects : 0) +
                                               (start > 33 ? rate_state_v34::objects : 0) +
                                               (start > 34 ? setup_sections_v35::objects : 0) +
                                               (start > 35 ? restore_review_v36::objects : 0) +
                                               (start > 36 ? timer_adjustments_v37::objects : 0) &&
                        db.rows("SELECT * FROM subathon_account_installation").size() == 1,
                    "No object of a cancelled step remains and the installation stays");
            s3::expect_rows(db.rows(s3::select_history), history, "Identical history");
        });
    }
#else
    void program_data() {
        QTest::addColumn<int>("start");
        QTest::newRow("overlay") << 1;
        QTest::newRow("restore-review") << 2;
    }
    void program() {
        QFETCH(int, start);
        row([start] {
            s3::DisposableFile old, file;
            older(old, start == 1 ? 31 : 36);
            api_009a::Rig rig;
            rig.db = old.path();
            const auto before = old.seal();
            const auto r = rig.launch();
            rig.stop();
            require(r.status == program::Status::store_refused &&
                        r.reason == MigrationReason::feature_not_implemented &&
                        r.transaction == TransactionOutcome::rolled_back && !r.report &&
                        r.operator_reason == "This database needs its matching older server." &&
                        old.seal() == before,
                    "Program refuses the populated predecessor before writes");
            populated(file, start);
            rig.db = file.path();
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none &&
                        head(writer) == start,
                    "Authenticated predecessor");
            domain::advance(writer, file.path(), start);
            const auto restarted = rig.launch();
            rig.stop();
            require(restarted.status == program::Status::ready && restarted.report &&
                        restarted.report->version == 3 && restarted.report->applied == 0,
                    "Verify upgraded installation at restart");
            require(rig.program->configuration()->currency == "EUR", "The file currency applies");
            emptyPastDays(file.path());
        });
    }
    // A wrong digest inside the history: version 2 has the one of version 1, version 3 its own.
    void forgedDigest() {
        row([] {
            s3::DisposableFile file;
            populated(file);
            domain::add_second(file, frozen_v38::release_digest);
            session_016_v26::apply_step(file, domain::sql_3, 3, domain::id_3, domain::digest_3);
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open for refusal");
            refuse(file.path(), {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                   [&](auto done) { return Fixture::enqueue(writer, {}, done); });
        });
    }
    // #1574 B and C, #1616 B1, #1682, #1875, #1588 and #445 on an older store with one edited draft
    // without a base, and one in the scene T whose base names a publication that no table holds.
    void drafts_data() { starts(); }
    void drafts() {
        QFETCH(int, start);
        row([start] {
            s3::DisposableFile file;
            populated(file, start);
            scene_sql::Store before;
            before.path = file.path();
            before.open();
            before.call(scene_sql::create()).expect(scene_sql::accepted("A"));
            before.call(scene_sql::edit()).expect(scene_sql::accepted("B"));
            const CreateSceneDraft named{{"T"}, {"D"}, scene_sql::live, scene_sql::empty("A", "T")};
            const auto based = [](std::string id, bool replay) {
                return scene_sql::accepted(std::move(id), replay, scene_sql::live, "T");
            };
            before.call(named).expect(based("A", false));
            const auto rows = before.rows();
            s3::shutdown_writer(before.writer);
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open the predecessor");
            domain::advance(writer, file.path(), start);
            scene_sql::Store after;
            after.path = file.path();
            after.open();
            require(scene_sql::same(after.rows(), rows),
                    "Draft and revision rows keep their bytes");
            after.read({scene_sql::empty("B"), {"D"}, SceneRevisionId{"A"}});
            after.call(scene_sql::edit("B", "C")).expect(scene_sql::accepted("C"));
            after.call(named).expect(based("A", true), scene_sql::Tx::rolled_back);
            after.call(EditSceneDraft{{"T"}, {"D"}, {"A"}, scene_sql::empty("B", "T")})
                .expect(based("B", false));
            require(after.sql("SELECT * FROM subathon_scene_publications").empty(),
                    "The named base makes no publication");
        });
    }
    void forgedStep_data() { starts(); }
    void forgedStep() {
        QFETCH(int, start);
        row([start] {
            s3::DisposableFile file;
            populated(file, start);
            if (start == 1)
                domain::add_second(file, frozen_v38::release_digest);
            else
                session_016_v26::apply_step(file, domain::sql_3, 3, domain::id_3, domain::digest_2);
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open for refusal");
            refuse(file.path(), {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                   [&](auto done) { return Fixture::enqueue(writer, {}, done); });
        });
    }
    void cancelledStep_data() { starts(); }
    void cancelledStep() {
        QFETCH(int, start);
        row([start] {
            s3::DisposableFile file;
            populated(file, start);
            const auto before = domain::contents(file.path());
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open the predecessor");
            bool reached = false;
            const auto result =
                advance(writer, {}, {[&](const MigrationProgress &p) {
                            return reached = p.version == 3 &&
                                             p.checkpoint == MigrationCheckpoint::before_commit;
                        }});
            require(reached, "The last step reaches its commit");
            s3::expect_migration_rollback(result, MigrationReason::cancelled);
            require(head(writer) == start, "The store stays at its head");
            s3::shutdown_writer(writer);
            domain::require_version(file.path(), start);
            require(domain::contents(file.path()) == before &&
                        before.at("subathon_account_installation").size() == 1,
                    "No object of a cancelled step remains and the installation stays");
        });
    }
#endif
};
} // namespace
QTEST_GUILESS_MAIN(Upgrade)
#include "upgrade_tests.moc"
