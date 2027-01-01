// SPDX-License-Identifier: GPL-3.0-or-later
#include "../storage_035/format2/domain_advance.hpp"
#include "../storage_035/w1_heads.hpp"
#include "../support/sqlite_account_sessions_fixture.hpp"
#include "overlay_grants.hpp"
#include "rate_credentials.hpp"
#include <subathon/server/sqlite_account_sessions.hpp>
#include <subathon/server/sqlite_permission_graph.hpp>

namespace {
using namespace storage_035_fixture;
namespace ov = subathon::server::overlay;
namespace sql = account_sessions_fixture;
namespace domain = storage_035_domain;
namespace v29 = twitch_963_v29;
namespace v30 = rule_intake_v30;
struct Database {
    s3::DisposableFile file;
    SqliteWriter writer;
    void open(int version) {
        require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                "Disposable store opens");
        if (version)
            require(head(writer) == version, "Exact authenticated head");
    }
    void populate() {
        in_session(writer, [](const auto &s) {
            (void)s.execute(
                {"INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')", {}});
        });
    }
    auto grants() {
        sql::Observer db(file.path());
        return std::pair{db.rows("SELECT * FROM subathon_overlay_grants"),
                         db.rows("SELECT * FROM subathon_overlay_grant_audit")};
    }
    void retainedReaders() {
        const auto before = grants();
        QTemporaryDir dir(QDir::current().filePath("overlay-XXXXXX"));
        QFile file(dir.filePath("fixture"));
        require(dir.isValid() &&
                    file.open(QIODevice::WriteOnly | QIODevice::NewOnly,
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
                    file.write("SKP1" + QByteArray(48, char(7))) == 52,
                "Synthetic local key");
        file.close();
        auto key = provision({file.fileName().toStdString()});
        const auto &bound = std::get<CredentialKey>(key);
        in_session(writer, [&](const auto &session) {
            const CredentialScope scope{"I", ConnectorProvider::twitch, "C", InstallationSubject{},
                                        "slot"};
            require(std::holds_alternative<CredentialMissing>(
                        CredentialRepository(session, bound).load(scope)),
                    "R15 connector slot absent");
            namespace fx = subathon::server::rate_credentials;
            fx::CredentialOwner owner;
            const fx::RateCredentialChange inspect{
                {"I", fx::KeyedRateProvider::exchange_rate_api, "A", "slot"},
                fx::Verb::inspect,
                "decision",
                {}};
            require(owner.inspect(session, &bound, inspect, inspect).status == fx::Result::missing,
                    "R15 rate slot absent");
            SqliteAccountSessionUnit accounts(session, {});
            const StoredInstallationFacts facts{{"I", "E"}, "R"};
            require(
                accounts.replace_installation_epoch(facts, "next", "revision") ==
                        LifecycleWriteResult::staged &&
                    std::holds_alternative<SessionMissing>(accounts.load_current({"I", {}}, {})),
                "R16 epoch and session lookup");
            const auto trust = reference_permission_graph_trust();
            const auto graph = SqlitePermissionGraphUnit(session, "I", trust).load();
            require(std::get<PermissionGraphFailure>(graph) == PermissionGraphFailure::missing,
                    "R16 graph absent");
        });
        require(grants() == before, "Overlay rows survive account epoch change");
    }
    void issue() {
        require(grants() == std::pair{SqlRows{}, SqlRows{}}, "Both tables start empty");
        ov::Grants port("I", [&](auto body, auto done) { return writer.enqueue_work(body, done); },
                        {[](auto &) { return 1000; },
                         [](auto &bytes) {
                             bytes.fill(5);
                             return true;
                         }});
        constexpr auto timer = ov::Projection::timer;
        std::optional<ov::Prepared> saved;
        port.issue(timer, [&](auto value) {
            if (value == "ov1." + QByteArray(32, char(5)).toHex().toStdString())
                saved = port.prepare(timer, value);
            else
                saved = ov::Answer::unavailable;
        });
        require(QTest::qWaitFor([&] { return saved.has_value(); }) &&
                    std::holds_alternative<ov::Presentation>(*saved),
                "Whole credential after migration");
        std::optional<ov::Answer> reply;
        port.check(timer, std::get<ov::Presentation>(*saved), [&](auto answer) { reply = answer; });
        require(QTest::qWaitFor([&] { return reply.has_value(); }) &&
                    *reply == ov::Answer::permit && grants().first.size() == 1 &&
                    grants().second ==
                        SqlRows{{QByteArray("I"), 1, 1, "local-console", "create", 1000}},
                "Issuer, audit and verifier on new head");
    }
};
class Upgrade final : public QObject {
    Q_OBJECT
  private slots:
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    void M03_data() {
        QTest::addColumn<int>("start");
        QTest::newRow("custody") << 1;
        QTest::newRow("restore-review") << 2;
    }
    void M03() {
        QFETCH(int, start);
        row([start] {
            Database old, copy;
            const auto &f = old.file;
            domain::build(f, start);
            old.open(start);
            old.populate();
            refuse(f.path(),
                   {StorageError::invalid_options, MigrationReason::feature_not_implemented},
                   [&](auto done) { return sd::enqueue_fresh_store(old.writer, {}, done); });
            s3::shutdown_writer(old.writer);
            const auto stopped = f.seal();
            f.copy_to(copy.file);
            copy.open(start);
            domain::advance(copy.writer, copy.file.path(), start);
            require(f.seal() == stopped, "The stopped donor is unchanged");
            sql::Observer b(copy.file.path());
            copy.open(3);
            (void)s3::owner_pragmas(copy.writer, {{ "PRAGMA foreign_keys", {} }});
            for (auto table : scene_v32::tables)
                require(b.rows("SELECT * FROM " + rates_015::qtext(table)).empty(),
                        "Empty scene tables");
            for (auto table : history_v33::tables)
                require(b.rows("SELECT * FROM " + rates_015::qtext(table)).empty(),
                        "Empty past-day tables");
            require(b.rows("SELECT * FROM subathon_rate_sync_state").empty(), "No rate state");
            require(b.rows("SELECT * FROM subathon_setup_sections").empty(), "No saved section");
            require(b.rows("SELECT * FROM subathon_timer_adjustments").empty(), "No correction");
            require(b.rows("SELECT * FROM subathon_scene_publications").empty(), "No publication");
            copy.issue();
            copy.retainedReaders();
        });
    }
#else
    void M03_data() {
        QTest::addColumn<int>("start");
        QTest::newRow("custody") << 30;
        QTest::newRow("overlay") << 31;
        QTest::newRow("scene") << 32;
        QTest::newRow("past-days") << 33;
        QTest::newRow("rate-state") << 34;
        QTest::newRow("setup-sections") << 35;
        QTest::newRow("restore-review") << 36;
        QTest::newRow("timer-adjustments") << 37;
    }
    void M03() {
        QFETCH(int, start);
        row([start] {
            Database old, copy;
            auto &f = old.file;
            build_empty_v22(f);
            rebuild_v23(f);
            rates_015::build_v24(f);
            acct_012_v26::build_v25(f);
            access_001a_v27::build_v26(f);
            api_882_v28::build_v27(f);
            v29::build_v28(f);
            session_016_v26::apply_step(f, std::array{v29::statement}, 29, v29::id, v29::digest);
            session_016_v26::apply_step(f, v30::statements, 30, v30::id, v30::digest);
            if (start >= 31)
                session_016_v26::apply_step(f, overlay_v31::statements, 31, overlay_v31::id,
                                            overlay_v31::digest);
            if (start >= 32)
                history_v33::build_v32(f, 31);
            if (start >= 33)
                rate_state_v34::build_v33(f, 32);
            if (start >= 34)
                setup_sections_v35::build_v34(f, 33);
            if (start >= 35)
                restore_review_v36::build_v35(f, 34);
            if (start >= 36)
                timer_adjustments_v37::build_v36(f, 35);
            if (start == 37)
                scene_publications_v38::build_v37(f, 36);
            old.open(start);
            old.populate();
            refuse(f.path(),
                   {StorageError::invalid_options, MigrationReason::feature_not_implemented},
                   [&](auto done) { return sd::enqueue_fresh_store(old.writer, {}, done); });
            s3::shutdown_writer(old.writer);
            f.copy_to(copy.file);
            copy.open(start);
            s3::expect_current(advance(copy.writer), 38, 38 - start);
            require(copy.writer.enqueue_work({}, {}) == StorageError::not_open, "Advance closes");
            s3::expect_rows(s3::read_stopped(copy.file, s3::select_history, 39),
                            scene_publications_v38::history38(), "All 38 history rows");
            sql::Observer a(f.path()), b(copy.file.path());
            for (const auto &table : a.rows("SELECT name FROM sqlite_schema WHERE type='table'")) {
                const auto query = "SELECT * FROM \"" + table.front().toString() + "\"";
                if (table.front().toString() != "subathon_migration_history") {
                    require(a.rows(query) == b.rows(query), "Every predecessor row preserved");
                }
            }
            copy.open(38);
            (void)s3::owner_pragmas(copy.writer, {{"PRAGMA foreign_keys", {}}});
            for (auto table : scene_v32::tables)
                require(b.rows("SELECT * FROM " + rates_015::qtext(table)).empty(),
                        "Empty scene tables");
            for (auto table : history_v33::tables)
                require(b.rows("SELECT * FROM " + rates_015::qtext(table)).empty(),
                        "Empty past-day tables");
            require(b.rows("SELECT * FROM subathon_rate_sync_state").empty(), "No rate state");
            require(b.rows("SELECT * FROM subathon_setup_sections").empty(), "No saved section");
            require(b.rows("SELECT * FROM subathon_timer_adjustments").empty(), "No correction");
            require(b.rows("SELECT * FROM subathon_scene_publications").empty(), "No publication");
            copy.issue();
            copy.retainedReaders();
        });
    }
    void M06() {
        row([] {
            Database db;
            db.open(0);
            s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                                   return sd::enqueue_fresh_store(db.writer, {}, done);
                               }),
                               38, 38);
            db.open(38);
            db.populate();
            db.issue();
            const auto before = db.grants();
            for (const auto *values :
                 {"X'49',3,1,zeroblob(32)", "X'4A',2,1,zeroblob(32)", "X'49',2,0,zeroblob(32)",
                  "X'49',2,1,zeroblob(31)", "X'49',2,1,zeroblob(33)", "X'49',2,1,hex(zeroblob(16))",
                  "X'49',1,2,zeroblob(32)"}) {
                sql::constraint_refusal(
                    db.writer,
                    QString("INSERT INTO subathon_overlay_grants VALUES(%1)").arg(values));
                require(db.grants() == before, "Grant refusal atomic");
            }
            for (const auto *values : {"X'49',3,1", "X'4A',2,1", "X'49',2,0", "X'49',1,1"}) {
                sql::constraint_refusal(db.writer,
                                        QString("INSERT INTO subathon_overlay_grant_audit "
                                                "VALUES(%1,'local-console','create',1000)")
                                            .arg(values));
                require(db.grants() == before, "Audit refusal atomic");
            }
        });
    }
#endif
};
} // namespace
QTEST_GUILESS_MAIN(Upgrade)
#include "overlay_upgrade_tests.moc"
