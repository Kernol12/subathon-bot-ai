// SPDX-License-Identifier: GPL-3.0-or-later
#include "../api_009a/fixture.hpp"
#include "../api_009a/old_stores.hpp"
#include "../storage_035/format2/domain_advance.hpp"
#include "live_fixture.hpp"

using namespace storage_035_fixture;
namespace {
namespace domain = storage_035_domain;
const QString install_row = "INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')";
[[maybe_unused]] void populated(const s3::DisposableFile &file, int version = 1) {
    domain::build(file, version);
    account_sessions_fixture::Observer(file.path()).rows(install_row);
}
// Version 31 or 36 of format 1: its own objects, header and history, and the installation.
[[maybe_unused]] void older(const s3::DisposableFile &file, int version) {
    domain::write_first(file.path());
    domain::Observer db(file.path());
    QStringList sql = api_009a::to_format_1(version) << install_row;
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
class Upgrade : public QObject {
    Q_OBJECT
    static void emptyPastDays(const QString &path) {
        for (auto table : history_v33::tables)
            require(account_sessions_fixture::Observer(path)
                        .rows("SELECT * FROM " + rates_015::qtext(table))
                        .empty(),
                    "Opening and reading leave the past-day tables empty");
    }
    static void starts() {
        QTest::addColumn<int>("start");
        QTest::newRow("v32") << 1;
        QTest::newRow("v36") << 2;
    }

  private slots:
#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
    // #1574 A. Without a reporting row the current file applies, also after it changes.
    void freshProgram() {
        row([] {
            api_009a::Rig rig;
            const auto first = rig.launch();
            const auto euro = rig.program->configuration();
            require(first.status == program::Status::ready && first.report &&
                        first.report->version == 1 && first.report->applied == 1,
                    "A new store is release 1");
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
            s3::expect_rows(db.rows(s3::select_history), domain::history(1), "Exact history");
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
            // T/D comes from a store where L is live: only its two rows, not the publication.
            scene_sql::Store donor;
            donor.init();
            scene_sql::publish(donor, 1, 'T');
            donor.call(named).expect(based("A", false));
            QStringList moved;
            for (const QString table : {"revisions", "drafts"})
                for (const auto &row : donor.sql("SELECT * FROM subathon_scene_" + table +
                                                 " WHERE scene_id=X'54' AND draft_id=X'44'"))
                    moved << scene_sql::insert(table, row);
            auto around = domain::contents(file.path());
            scene_sql::write(file.path(), moved);
            scene_sql::Tables hand;
            scene_sql::append(hand, "A");
            scene_sql::append(hand, "B", QByteArray("A"));
            scene_sql::append(hand, "A", {}, QByteArray("L\0x", 3), "T");
            scene_sql::kept(before, hand, {});
            const auto whole = domain::contents(file.path());
            for (const auto *table : {"subathon_scene_drafts", "subathon_scene_revisions"})
                around[table] = whole.at(table);
            require(around == whole, "The rows around the two copied ones stay");
            before.call(CreateSceneDraft{{"T"}, {"E"}, scene_sql::live, scene_sql::empty("C", "T")})
                .expect(SceneDraftRefusal{SceneDraftFault::stale_head}, scene_sql::Tx::rolled_back);
            require(domain::contents(file.path()) == whole, "The refused create changes no row");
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
