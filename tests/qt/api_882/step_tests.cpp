// SPDX-License-Identifier: GPL-3.0-or-later
// API-882 (#882): the step v28 rows S1-S4, S6, U1 and U3 of the PR case table
// (connector-intake-holds-v1.md §1 (d), §4, §5; successor-catalog K17). S5 is the revised-baseline
// commit itself. Expected values come from the contract and v28_entry.hpp's independently derived
// literals, never from a run. Stores: the production fresh-store entry on an empty file, and v27
// and v28 heads built outside the writer on an empty v23 store (776.95: build_v24 to build_v28).
// SQL text, names and version tokens are compared as whole tokens, with near-miss probes. K17
// (#963): the v28 rows follow the production head N (38 since #445) and hold v28 as the fifth
// entry; the #963 rows M1, M2 and M4 (twitch-management-audit-v1.md §7, Correction C4) pin the
// v29 entry with twitch_001/v29_entry.hpp's independently derived literals.
#include "../session_016/v26_entry.hpp"
#include "../storage_035/v38_entry.hpp"
#include "v28_entry.hpp"
#include "w1_heads.hpp"
#include <subathon/server/sqlite_permission_graph.hpp>

#include "../support/fresh_head_fixture.hpp"
#include "../twitch_001/audit_rows.hpp"
#include "sqlite_connector_intake_holds.hpp"
#include "sqlite_row_values_p.hpp"
#include "sqlite_successor_readers.hpp"

#include <subathon/server/receipt_intake.hpp>
#include <subathon/server/rule_chain_state.hpp>
#include <subathon/server/sqlite_receipts.hpp>
#include <subathon/server/sqlite_retained_context.hpp>

#include <QSqlError>
#include <QSqlRecord>
#include <QUuid>

namespace {
using namespace storage_035_fixture;
namespace v28 = api_882_v28;
namespace v29 = twitch_963_v29;
namespace v30 = rule_intake_v30;
namespace v31 = overlay_v31;
namespace v32 = scene_v32;
namespace v33 = history_v33;
namespace v34 = rate_state_v34;
namespace v35 = setup_sections_v35;
namespace v36 = restore_review_v36;
namespace v37 = timer_adjustments_v37;
namespace v38 = scene_publications_v38;
namespace core = subathon::core;
namespace rc = subathon::server::rule_chain_state;

// A disposable store and its ordinary writer (access_001a/storage_tests.cpp:26-34).
struct Store {
    s3::DisposableFile file;
    SqliteWriter writer;
    QString path() const { return file.path(); }
    void open() {
        require(writer.open(path(), s3::setup_profile) == StorageError::none,
                "The ordinary writer opens the disposable store");
    }
};
MigrationResult fresh(Store &s) {
    s.open();
    return s3::collect_migration<MigrationResult>(
        [&](auto done) { return sd::enqueue_fresh_store(s.writer, {}, std::move(done)); });
}

// A raw connection on a stopped store; every cell is one whole token (access_001a Raw).
class Raw final {
  public:
    explicit Raw(const QString &path) : name_(QUuid::createUuid().toString()) {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name_);
        db.setDatabaseName(path);
        require(db.open(), "Open a raw connection on the stopped store");
        require(exec("PRAGMA foreign_keys=ON"), "Foreign keys on");
    }
    ~Raw() {
        QSqlDatabase::database(name_, false).close();
        QSqlDatabase::removeDatabase(name_);
    }
    Raw(const Raw &) = delete;
    Raw &operator=(const Raw &) = delete;
    bool exec(const QString &sql) {
        QSqlQuery q(QSqlDatabase::database(name_, false));
        return q.exec(sql);
    }
    QList<QStringList> rows(const QString &sql) {
        QSqlQuery q(QSqlDatabase::database(name_, false));
        require(q.exec(sql), "Raw read: " + sql + ": " + q.lastError().text());
        QList<QStringList> out;
        while (q.next()) {
            QStringList row;
            for (int i = 0; i < q.record().count(); ++i)
                row << token(q.value(i));
            out << row;
        }
        return out;
    }

  private:
    static QString token(const QVariant &v) {
        if (v.isNull())
            return "null";
        switch (v.metaType().id()) {
        case QMetaType::LongLong:
        case QMetaType::Int:
            return "i:" + QString::number(v.toLongLong());
        case QMetaType::QString:
            return "t:" + v.toString();
        case QMetaType::QByteArray:
            return "x:" + QString::fromLatin1(v.toByteArray().toHex());
        default:
            return "?:" + v.toString();
        }
    }
    QString name_;
};

QString q(std::string_view value) { return rates_015::qtext(value); }
QString lit(std::string_view value) { return "t:" + q(value); }

QList<QStringList> catalog(const QString &path) {
    Raw raw(path);
    return raw.rows("SELECT type,name,tbl_name,sql FROM sqlite_schema ORDER BY type,name");
}
QList<QStringList> without_v28(QList<QStringList> rows) {
    rows.removeIf([](const QStringList &r) { return v28::v28_table(r[2].mid(2)); });
    return rows;
}
QList<QStringList> only_v28(QList<QStringList> rows) {
    rows.removeIf([](const QStringList &r) { return !v28::v28_table(r[2].mid(2)); });
    return rows;
}
QList<QStringList> without_v29(QList<QStringList> rows) {
    rows.removeIf([](const QStringList &r) { return v29::v29_table(r[2].mid(2)); });
    return rows;
}
QList<QStringList> only_v29(QList<QStringList> rows) {
    rows.removeIf([](const QStringList &r) { return !v29::v29_table(r[2].mid(2)); });
    return rows;
}
// A name's near misses (suffix, upper case, empty) are no schema object, one assertion each.
void name_probes(Raw &raw, const QString &name) {
    for (const auto &miss : {name + "_x", name.toUpper(), QString()})
        require(raw.rows("SELECT count(*) FROM sqlite_schema WHERE name='" + miss + "'") ==
                    QList<QStringList>{{"i:0"}},
                "Near miss '" + miss + "' of " + name + " is no schema object");
}

// Null RULES-007 ports: start() reads none of them (access_001a/storage_tests.cpp:133-167).
class NoArrivals final : public rc::ArrivalPort {
  public:
    std::vector<rc::Arrival> pending(const SqliteWorkSession &) override { return {}; }
    rc::Resolved resolve(const SqliteWorkSession &, subathon::core::ReceiptId) override {
        return {};
    }
    std::optional<rc::RootCapture> in_force(const SqliteWorkSession &) override { return {}; }
};
class NoActions final : public rc::ActionOwner {
  public:
    subathon::core::RuleOwnerResult apply(const SqliteWorkSession &,
                                          const rc::ActionRequest &) override {
        return {};
    }
    std::vector<std::string> modifiers(const SqliteWorkSession &) override { return {}; }
    void dispatch(const std::string &) override {}
};
class NoMilestones final : public rc::MilestonePort {
  public:
    std::vector<rc::StagedGroup> stage(const SqliteWorkSession &,
                                       const rc::chain::EventBinding &) override {
        return {};
    }
    std::optional<rc::GroupState> state(const SqliteWorkSession &, const std::string &) override {
        return {};
    }
};
rc::ChainRefusal host_start(SqliteWriter &writer) {
    NoArrivals arrivals;
    NoActions actions;
    NoMilestones milestones;
    rc::RuleChainHost host(writer, "I", {arrivals, actions, milestones});
    return host.start();
}

// The four exact-head gates that S4 reads on one owner-thread session.
struct Gates {
    bool routed = false, rate_sync = false, carriers = false;
};
Gates gates(SqliteWriter &writer) {
    Gates g;
    in_session(writer, [&g](const auto &s) {
        g.routed = sd::routed_successor(s);
        g.rate_sync = sd::rate_sync_relation(s);
        g.carriers = subathon::server::sqlite_row_values::settlement_carriers(s);
    });
    return g;
}

// U1's two pre-upgrade support receipts sharing payment reference (ns, "tx-5"), written by
// the shipped receipt repository after the retained configuration and context they name.
const core::ReceiptLinkReference shared{"synthetic.transaction", "tx-5"};
core::ReceiptInput legacy(const std::string &id) {
    return {{{"P", "A"}, "delivery", id},
            {"support", 1, 45, {}, {}, core::ReceiptMoney{"4.2", "CHF"}, shared, {}},
            {50, "connection", "cfg", "ctx"}};
}
void seed_legacy(SqliteWriter &writer) {
    in_session(writer, [](const auto &s) {
        SqliteRetainedContextStore retained(s);
        require(retained.retain({{RetainedKind::configuration, "cfg"}, "configuration", {}}) ==
                        RetainDisposition::inserted &&
                    retained.retain({{RetainedKind::arrival_context, "ctx"},
                                     "arrival",
                                     ConfigurationReference{"cfg"}}) == RetainDisposition::inserted,
                "Retain the configuration and context the receipts name");
    });
    for (const auto *id : {"P1", "P2"}) {
        const auto input = legacy(id);
        const auto work = qt_test_support::run_work(
            writer,
            [&](auto ctx) {
                SqliteReceiptRepository repo(ctx);
                auto unit = repo.begin();
                const auto receipt = unit->create(input.identity, input.facts, input.arrival);
                unit->append_attempt(
                    receipt, {input.arrival, input.facts, core::ReceiptDisposition::created});
                unit->commit();
                return 1;
            },
            10000);
        s3::expect_commit(work);
    }
}
const QString receipts_query = "SELECT * FROM subathon_receipts ORDER BY receipt_id";
const QString attempts_query =
    "SELECT * FROM subathon_receipt_attempts ORDER BY receipt_id,ordinal";
} // namespace

class Api882StepTests final : public QObject {
    Q_OBJECT

    s3::DisposableFile empty_v22_, empty_v23_, v27_, v28_;

    std::unique_ptr<Store> open_v27() {
        auto s = std::make_unique<Store>();
        v27_.copy_to(s->file);
        s->open();
        return s;
    }
    // K17 (#963): head-28 coverage through the built v28 store.
    std::unique_ptr<Store> open_v28() {
        auto s = std::make_unique<Store>();
        v28_.copy_to(s->file);
        s->open();
        return s;
    }

    // Build a stopped predecessor without depending on the production tail.
    void build_v29(Store &s) {
        v28_.copy_to(s.file);
        session_016_v26::apply_step(s.file, std::array{v29::statement}, 29, v29::id, v29::digest);
    }

    void build_v30(Store &s, std::string_view digest = v30::digest) {
        build_v29(s);
        session_016_v26::apply_step(s.file, v30::statements, 30, v30::id, digest);
    }

  private slots:
    void initTestCase() {
        row([this] {
            build_empty_v22(empty_v22_);
            empty_v22_.copy_to(empty_v23_);
            rebuild_v23(empty_v23_);
            empty_v23_.copy_to(v27_);
            rates_015::build_v24(v27_);
            acct_012_v26::build_v25(v27_);
            access_001a_v27::build_v26(v27_);
            v28::build_v27(v27_);
            v27_.copy_to(v28_);
            v29::build_v28(v28_);
        });
    }

    void M02_fresh_overlay() {
        row([this] {
            Store old, s;
            build_v30(old);
            s3::expect_current(fresh(s), 38, 38);
            const auto rows = catalog(s.path());
            require(rows.size() == 408 && v31::without_v31(v32::without_v32(v33::without_v33(
                                              v34::without_v34(v35::without_v35(v36::without_v36(
                                                  v37::without_v37(v38::without_v38(rows)))))))) ==
                                              catalog(old.path()),
                    "All 371 predecessors plus twelve tables, nineteen indexes and six triggers");
            QList<QStringList> projected;
            for (const auto &o : production().entries.back().projection)
                projected.append({lit(o.type), lit(o.name), lit(o.table_name),
                                  o.sql ? lit(*o.sql) : QString("null")});
            require(projected == rows, "Complete, sorted head projection");
            require(Raw(s.path()).rows("SELECT * FROM " + q(v34::table)).isEmpty(), "No state");
            require(Raw(s.path()).rows("SELECT * FROM " + q(v35::table)).isEmpty(), "No section");
            require(Raw(s.path()).rows("SELECT * FROM " + q(v36::table)).isEmpty(), "No restore");
            require(Raw(s.path()).rows("SELECT * FROM " + q(v37::table)).isEmpty(),
                    "No correction");
            require(Raw(s.path()).rows("SELECT * FROM " + q(v38::table)).isEmpty(),
                    "No publication");
            for (auto name : v33::tables)
                require(Raw(s.path()).rows("SELECT * FROM " + q(name)).isEmpty(), "No seeded row");
            for (auto name : v32::tables)
                require(Raw(s.path()).rows("SELECT * FROM " + q(name)).isEmpty(),
                        "No drafts or revisions");
            for (auto name : v31::tables)
                require(Raw(s.path()).rows("SELECT * FROM " + q(name)).isEmpty(), "No grants or audit");
            s3::expect_rows(s3::read_stopped(s.file, s3::select_history, 39), v38::history38(),
                            "Exact head history");
            s.open();
            s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                                   return sd::enqueue_fresh_store(s.writer, {}, done);
                               }),
                               38, 0);
            s3::shutdown_writer(s.writer);
        });
    }

    void M04_refusals() {
        row([this] {
            Store s;
            build_v30(s);
            s.open();
            const auto before = catalog(s.path());
            bool reached = false;
            auto result = advance(s.writer, {}, {[&](const MigrationProgress &p) {
                                      return reached = p.checkpoint == MigrationCheckpoint::before_commit;
                                  }});
            require(reached && result.reason == MigrationReason::cancelled &&
                        result.work.transaction == TransactionOutcome::rolled_back &&
                        head(s.writer) == 30, "Cancelled upgrade remains at custody");
            s3::shutdown_writer(s.writer);
            require(catalog(s.path()) == before, "Both new tables rolled back");
            s3::expect_rows(s3::read_stopped(s.file, s3::select_history, 31), v30::history30(),
                            "No overlay history after cancellation");
            for (auto reason : {MigrationReason::catalog_mismatch, MigrationReason::schema_mismatch,
                                MigrationReason::unsupported_version}) {
                Store bad;
                s.file.copy_to(bad.file);
                session_016_v26::apply_step(bad.file, v31::statements, 31, v31::id,
                                            reason == MigrationReason::catalog_mismatch ?
                                                v30::digest : v31::digest);
                if (reason == MigrationReason::schema_mismatch)
                    require(Raw(bad.path()).exec("DROP TABLE subathon_overlay_grants"), "Missing grant table");
                if (reason == MigrationReason::unsupported_version) {
                    v38::build_v37(bad.file, 31);
                    session_016_v26::apply_step(bad.file, v38::statements, 38, v38::id,
                                                v38::digest);
                }
                if (reason == MigrationReason::unsupported_version)
                    require(Raw(bad.path())
                                .exec("INSERT INTO subathon_migration_history VALUES"
                                      "(39,'past-tail',zeroblob(32))"),
                            "Past tail");
                bad.open();
                refuse(bad.path(), {StorageError::invalid_options, reason},
                       [&](auto done) { return Fixture::enqueue(bad.writer, {}, done); });
                s3::shutdown_writer(bad.writer);
            }
            SqliteWriter next;
            require(next.open(s.path(), s3::setup_profile) == StorageError::none,
                    "Open the cancelled upgrade on a fresh writer");
            s3::expect_current(advance(next), 38, 8);
        });
    }

    void t01_custody_tail() {
        row([] {
            const auto entries = production().entries;
            require(entries.size() == 15, "Fourteen predecessors and the scene-publication step");
            const auto &e = entries[6];
            require(e.version == 30, "The seventh entry is version 30");
            require(e.version != 29, "The seventh entry is not the audit predecessor");
            require(e.version != 31, "The seventh entry is not one past v30");
            require(e.id == v30::id && e.step_sha256_hex == v30::digest &&
                        e.prefix_sha256_hex == v30::prefix,
                    "Exact custody identity and prefix");
            require(std::ranges::equal(e.statements, v30::statements),
                    "The two custody statements match #1466 in order");
        });
    }

    void t02_full_projection() {
        row([this] {
            Store s;
            build_v30(s);
            QList<QStringList> projected;
            require(production().entries.size() == 15, "Exact successor count");
            for (const auto &o : production().entries[6].projection)
                projected.append({lit(o.type), lit(o.name), lit(o.table_name),
                                  o.sql ? lit(*o.sql) : QString("null")});
            require(projected == catalog(s.path()),
                    "All 371 v30 projection rows match the independent store");
        });
    }

    void t04_populated_v29_advance() {
        row([this] {
            Store s;
            build_v29(s);
            s.open();
            require(head(s.writer) == 29, "The predecessor is authenticated at v29");
            seed_legacy(s.writer);
            const auto before = catalog(s.path());
            const auto receipts = Raw(s.path()).rows(receipts_query);
            const auto attempts = Raw(s.path()).rows(attempts_query);
            const auto result = advance(s.writer);
            if (s.writer.enqueue_work({}, {}) != StorageError::not_open)
                s3::shutdown_writer(s.writer);
            s3::expect_current(result, 38, 9);
            const auto after = v33::without_v33(v34::without_v34(v35::without_v35(
                v36::without_v36(v37::without_v37(v38::without_v38(catalog(s.path())))))));
            require(v30::without_v30(v31::without_v31(v32::without_v32(after))) == before,
                    "All 366 old objects survive");
            Raw raw(s.path());
            require(raw.rows(receipts_query) == receipts && raw.rows(attempts_query) == attempts,
                    "Receipt and attempt bytes survive the step");
            require(raw.rows("SELECT * FROM subathon_rule_intake").isEmpty(), "No backfill");
            s3::expect_rows(s3::read_stopped(s.file, s3::select_history, 39), v38::history38(),
                            "Exactly one custody append followed by one grant append");
            SqliteWriter next;
            require(next.open(s.path(), s3::setup_profile) == StorageError::none &&
                        head(next) == 38,
                    "Reopening the upgrade authenticates v38");
            const auto inspected =
                s3::migrate(next, s3::request(MigrationMode::inspect, s3::compiled_successor()));
            require(inspected.reason == MigrationReason::unsupported_version,
                    "R4: v22 inspection refuses v38");
            s3::shutdown_writer(next);
            require(s3::probe_stopped(s.file, s3::setup_profile).reason ==
                        MigrationReason::unsupported_version,
                    "R5: the clock probe refuses v38");
            const auto donor = sd::inspect_v22_pre_open(s.path(), s3::setup_profile);
            require(std::get<MigrationReason>(donor) == MigrationReason::unsupported_version,
                    "R6: v38 is not a rebuild donor");
        });
    }

    void t05_fresh_custody() {
        row([this] {
            Store s, previous;
            build_v29(previous);
            (void)fresh(s);
            const auto rows = v33::without_v33(v34::without_v34(v35::without_v35(
                v36::without_v36(v37::without_v37(v38::without_v38(catalog(s.path())))))));
            require(v30::without_v30(v31::without_v31(v32::without_v32(rows))) ==
                        catalog(previous.path()),
                    "Fresh preserves the predecessor projection");
            require(Raw(s.path()).rows("SELECT * FROM subathon_rule_intake").isEmpty(),
                    "Fresh custody is empty");
        });
    }

    void t06_fresh_history() {
        row([] {
            Store s;
            (void)fresh(s);
            s3::expect_rows(s3::read_stopped(s.file, s3::select_history, 39), v38::history38(),
                            "The fresh chain includes exactly one custody and one grant step");
        });
    }

    void t07_recognition_meter() {
        row([] {
            Store s;
            (void)fresh(s);
            s.open();
            const auto charge = Fixture::recognition_charge(s.writer);
            s3::shutdown_writer(s.writer);
            require(charge == std::array<qsizetype, 5>{10, 1009, 453, 5177, 476365},
                    "Exact v38 recognition charge");
        });
    }

    void t08_wrong_custody_digest() {
        row([this] {
            Store s;
            build_v30(s, v29::digest);
            s.open();
            refuse(s.path(), {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                   [&](auto done) { return Fixture::enqueue(s.writer, {}, done); });
            s3::shutdown_writer(s.writer);
        });
    }

    void t10_verify_custody() {
        row([this] {
            Store s;
            (void)fresh(s);
            s.open();
            const auto before = file_state(s.path());
            s3::expect_current(advance(s.writer), 38, 0);
            require(file_state(s.path()) == before, "Advance verifies v38 without writing");
            s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                                   return sd::enqueue_fresh_store(s.writer, {}, std::move(done));
                               }),
                               38, 0);
            require(file_state(s.path()) == before, "Fresh verifies v38 without writing");
            s3::shutdown_writer(s.writer);
        });
    }

    void t11_fresh_refuses_v29() {
        row([this] {
            Store s;
            build_v29(s);
            s.open();
            refuse(
                s.path(), {StorageError::invalid_options, MigrationReason::feature_not_implemented},
                [&](auto done) { return sd::enqueue_fresh_store(s.writer, {}, std::move(done)); });
            s3::shutdown_writer(s.writer);
        });
    }

    void t12_exact_witness() {
        row([this] {
            using A = sd::CatalogWriterAccess;
            // verified_v33 to verified_v37, then verified_v38.
            const auto latest = [](SqliteWriter &writer) {
                std::array<bool, 6> holds{};
                in_session(writer, [&](const auto &s) {
                    holds = {A::verified_v33(s),
                             A::verified_v34(s),
                             A::verified_v35(s),
                             A::verified_v36(s),
                             A::verified_v37(s),
                             []<class Access>(const auto &session) {
                                 if constexpr (requires { Access::verified_v38(session); })
                                     return Access::verified_v38(session);
                                 else
                                     return false;
                             }.template operator()<A>(s)};
                });
                return holds;
            };
            const auto witnesses = [&](SqliteWriter &writer) {
                std::array<bool, 11> result{};
                in_session(writer, [&](const auto &s) {
                    result = {A::verified_v22(s),
                              A::verified_v23(s),
                              A::verified_v24(s),
                              A::verified_rules007(s),
                              A::verified_v26(s),
                              A::verified_v27(s),
                              A::verified_v28(s),
                              A::verified_v29(s),
                              A::verified_v30(s),
                              A::verified_v31(s),
                              []<class Access>(const auto &session) {
                                  if constexpr (requires { Access::verified_v32(session); })
                                      return Access::verified_v32(session);
                                  else
                                      return false;
                              }.template operator()<A>(s)};
                });
                const auto next = latest(writer);
                require(std::ranges::count(result, true) + std::ranges::count(next, true) == 1,
                        "Exactly one witness holds at each head");
                return result;
            };
            Store old, current;
            build_v29(old);
            old.open();
            require(witnesses(old.writer) == std::array{false, false, false, false, false, false,
                                                        false, true, false, false, false},
                    "Only verified_v29 holds at the audit step");
            s3::shutdown_writer(old.writer);
            build_v30(current);
            current.open();
            require(witnesses(current.writer) == std::array{false, false, false, false, false,
                                                            false, false, false, true, false,
                                                            false},
                    "Only verified_v30 holds at the custody step");
            require(Fixture::recognition_charge(current.writer) ==
                        std::array<qsizetype, 5>{10, 1009, 408, 4677, 434609},
                    "Exact v30 recognition charge");
            require(host_start(current.writer) == rc::ChainRefusal::unsupported_version,
                    "RULES-007 refuses the authenticated v30");
            s3::shutdown_writer(current.writer);
            session_016_v26::apply_step(current.file, v31::statements, 31, v31::id, v31::digest);
            Store overlay;
            current.file.copy_to(overlay.file);
            overlay.open();
            require(witnesses(overlay.writer) == std::array{false, false, false, false, false,
                                                            false, false, false, false, true,
                                                            false},
                    "Only verified_v31 holds on the overlay store");
            require(Fixture::recognition_charge(overlay.writer) ==
                        std::array<qsizetype, 5>{10, 1009, 413, 4732, 438344},
                    "Exact v31 recognition charge");
            require(host_start(overlay.writer) == rc::ChainRefusal::unsupported_version,
                    "RULES-007 refuses v31");
            s3::shutdown_writer(overlay.writer);
            session_016_v26::apply_step(overlay.file, v32::statements, 32, v32::id, v32::digest);
            Store scene;
            overlay.file.copy_to(scene.file);
            scene.open();
            require(witnesses(scene.writer) == std::array{false, false, false, false, false, false,
                                                          false, false, false, false, true},
                    "Only verified_v32 holds at the scene step");
            require(Fixture::recognition_charge(scene.writer) ==
                        std::array<qsizetype, 5>{10, 1009, 419, 4799, 443519},
                    "Exact v32 recognition charge");
            s3::shutdown_writer(scene.writer);
            v34::build_v33(scene.file, 32);
            Store days;
            scene.file.copy_to(days.file);
            days.open();
            require(witnesses(days.writer) == std::array<bool, 11>{} &&
                        latest(days.writer) == std::array{true, false, false, false, false, false},
                    "Only verified_v33 holds at the past-day step");
            require(Fixture::recognition_charge(days.writer) ==
                        std::array<qsizetype, 5>{10, 1009, 428, 4902, 450488},
                    "Exact v33 recognition charge");
            require(host_start(days.writer) == rc::ChainRefusal::unsupported_version,
                    "RULES-007 refuses v33");
            s3::shutdown_writer(days.writer);
            v35::build_v34(days.file, 33);
            Store rate;
            days.file.copy_to(rate.file);
            rate.open();
            require(witnesses(rate.writer) == std::array<bool, 11>{} &&
                        latest(rate.writer) == std::array{false, true, false, false, false, false},
                    "Only verified_v34 holds at the rate-state step");
            require(Fixture::recognition_charge(rate.writer) ==
                        std::array<qsizetype, 5>{10, 1009, 431, 4933, 451857},
                    "Exact v34 recognition charge");
            const auto at34 = gates(rate.writer);
            require(at34.routed && at34.rate_sync && at34.carriers,
                    "The exact-head gates hold on the authenticated v34 store");
            require(host_start(rate.writer) == rc::ChainRefusal::unsupported_version,
                    "RULES-007 refuses v34");
            s3::shutdown_writer(rate.writer);
            v36::build_v35(rate.file, 34);
            Store sections;
            rate.file.copy_to(sections.file);
            sections.open();
            require(witnesses(sections.writer) == std::array<bool, 11>{} &&
                        latest(sections.writer) ==
                            std::array{false, false, true, false, false, false},
                    "Only verified_v35 holds at the setup-section step");
            require(Fixture::recognition_charge(sections.writer) ==
                        std::array<qsizetype, 5>{10, 1009, 434, 4964, 454032},
                    "Exact v35 recognition charge");
            const auto at35 = gates(sections.writer);
            require(at35.routed && at35.rate_sync && at35.carriers,
                    "The exact-head gates hold on the authenticated v35 store");
            require(host_start(sections.writer) == rc::ChainRefusal::unsupported_version,
                    "RULES-007 refuses v35");
            s3::shutdown_writer(sections.writer);
            v37::build_v36(sections.file, 35);
            Store restores;
            sections.file.copy_to(restores.file);
            restores.open();
            require(witnesses(restores.writer) == std::array<bool, 11>{} &&
                        latest(restores.writer) ==
                            std::array{false, false, false, true, false, false},
                    "Only verified_v36 holds at the restore-review step");
            require(Fixture::recognition_charge(restores.writer) ==
                        std::array<qsizetype, 5>{10, 1009, 437, 4995, 456683},
                    "Exact v36 recognition charge");
            const auto at36 = gates(restores.writer);
            require(at36.routed && at36.rate_sync && at36.carriers,
                    "The exact-head gates hold on the authenticated v36 store");
            require(host_start(restores.writer) == rc::ChainRefusal::unsupported_version,
                    "RULES-007 refuses v36");
            s3::shutdown_writer(restores.writer);
            v38::build_v37(restores.file, 36);
            Store corrections;
            restores.file.copy_to(corrections.file);
            corrections.open();
            require(witnesses(corrections.writer) == std::array<bool, 11>{} &&
                        latest(corrections.writer) ==
                            std::array{false, false, false, false, true, false},
                    "Only verified_v37 holds at the timer-adjustment step");
            require(Fixture::recognition_charge(corrections.writer) ==
                        std::array<qsizetype, 5>{10, 1009, 444, 5074, 466876},
                    "Exact v37 recognition charge");
            const auto at37 = gates(corrections.writer);
            require(at37.routed && at37.rate_sync && at37.carriers,
                    "The exact-head gates hold on the authenticated v37 store");
            require(host_start(corrections.writer) == rc::ChainRefusal::unsupported_version,
                    "RULES-007 refuses v37");
            s3::expect_current(advance(corrections.writer), 38, 1);
            corrections.open();
            require(witnesses(corrections.writer) == std::array<bool, 11>{} &&
                        latest(corrections.writer) ==
                            std::array{false, false, false, false, false, true},
                    "Only verified_v38 holds at the scene-publication step");
            require(host_start(corrections.writer) == rc::ChainRefusal::none,
                    "RULES-007 accepts the authenticated tail");
            s3::shutdown_writer(corrections.writer);
        });
    }

    void t19_host_refuses_v32() {
        row([this] {
            Store s;
            build_v30(s);
            session_016_v26::apply_step(s.file, v31::statements, 31, v31::id, v31::digest);
            v33::build_v32(s.file, 31);
            s.open();
            require(head(s.writer) == 32, "The predecessor is authenticated at v32");
            const auto started = host_start(s.writer);
            s3::shutdown_writer(s.writer);
            require(started == rc::ChainRefusal::unsupported_version, "RULES-007 refuses v32");
        });
    }

    void t19_host_requires_last_entry() {
        row([this] {
            Store s;
            build_v29(s);
            s.open();
            const auto before = host_start(s.writer);
            s3::shutdown_writer(s.writer);
            require(before == rc::ChainRefusal::unsupported_version,
                    "RULES-007 refuses the authenticated v29");
            const auto upgraded = open_v28();
            (void)advance(upgraded->writer);
            upgraded->open();
            require(host_start(upgraded->writer) == rc::ChainRefusal::none,
                    "RULES-007 starts on the upgrade");
            s3::shutdown_writer(upgraded->writer);
        });
    }

    void t21_retained_relations() {
        row([this] {
            const auto read = [](SqliteWriter &writer) {
                const auto g = gates(writer);
                bool holds = false;
                in_session(writer, [&](const auto &s) {
                    holds = subathon::server::connector_intake::holds::available(s);
                });
                return std::tuple{head(writer), g.routed, g.rate_sync, g.carriers, holds};
            };
            auto s = open_v27();
            require(read(s->writer) == std::tuple{27, true, true, true, false},
                    "The v27 store has no holds");
            (void)advance(s->writer);
            s->open();
            const auto after = read(s->writer);
            in_session(s->writer, [](const auto &session) {
                SqliteAccountSessionUnit unit(session, {});
                const StoredInstallationFacts facts{{"I", "epoch"}, "rev"};
                require(unit.insert_installation(facts) == LifecycleWriteResult::staged &&
                            unit.replace_installation_epoch(facts, "next", "revision") ==
                                LifecycleWriteResult::staged,
                        "R16: write and replace the installation");
                const auto trust = reference_permission_graph_trust();
                const auto graph = SqlitePermissionGraphUnit(session, "I", trust).load();
                require(std::get<PermissionGraphFailure>(graph) == PermissionGraphFailure::missing,
                        "R16: no graph was seeded");
            });
            s3::shutdown_writer(s->writer);
            require(after == std::tuple{38, true, true, true, true},
                    "Upgraded v38 routes all four retained capabilities");
        });
    }

    void t22_audit_after_upgrade_data() {
        QTest::addColumn<int>("via"); // the version built before the advance, or 0
        QTest::newRow("original") << 0;
        QTest::newRow("past-day") << 33;
        QTest::newRow("rate-state") << 34;
        QTest::newRow("setup-sections") << 35;
        QTest::newRow("restore-review") << 36;
        QTest::newRow("timer-adjustments") << 37;
    }
    void t22_audit_after_upgrade() {
        QFETCH(int, via);
        row([this, via] {
            twitch_audit_rows::m6_below_head(v28_.path());
            Store s;
            build_v29(s);
            if (via == 33)
                v34::build_v33(s.file, 29);
            else if (via == 34)
                v35::build_v34(s.file, 29);
            else if (via == 35)
                v36::build_v35(s.file, 29);
            else if (via == 36)
                v37::build_v36(s.file, 29);
            else if (via == 37)
                v38::build_v37(s.file, 29);
            s.open();
            if (via)
                seed_legacy(s.writer);
            const auto result = advance(s.writer);
            if (s.writer.enqueue_work({}, {}) != StorageError::not_open)
                s3::shutdown_writer(s.writer);
            twitch_audit_rows::x1_session_configure(s.path());
            require(result.report && result.report->version == 38 &&
                        result.report->applied == (via ? 38 - via : 9),
                    "Audited configure commits after the advance to v38");
        });
    }

    // S1: the production list holds v24-v38; its fifth entry is v28 with the #882 ID, the
    // derived digest and prefix and the four §4 statements byte for byte (index-based since #963;
    // M1 pins the v29 entry).
    void s1_production_entry_is_v28() {
        row([] {
            const auto &entries = production().entries;
            require(entries.size() == 15, "The production list holds v24 through v38");
            const auto &e = entries[4];
            require(e.version == 28, "The fifth entry is version 28");
            require(e.version != 27, "Near miss: the fifth entry is not version 27");
            require(e.version != 29, "Near miss: the fifth entry is not version 29");
            const auto id = q(e.id);
            require(id == q(v28::id), "The entry ID is connector-intake-holds-v1");
            require(id != q(v28::id) + "_x", "Near miss: the ID is not the suffixed ID");
            require(id != q(v28::id).toUpper(), "Near miss: the ID is not the upper-case ID");
            require(!id.isEmpty(), "Near miss: the ID is not empty");
            require(q(e.step_sha256_hex) == q(v28::digest), "The step digest is the derived one");
            require(q(e.prefix_sha256_hex) == q(v28::prefix), "The prefix is the derived one");
            require(e.statements.size() == 4, "The entry has the four §4 statements");
            for (std::size_t i = 0; i < 4; ++i)
                require(q(e.statements[i]) == q(v28::statements[i]),
                        QString("Statement %1 is the contract's, byte for byte").arg(i + 1));
        });
    }

    // S2: the fresh store reaches N (38 since #445) with history 1-N and the seven v28 objects:
    // the two §4 tables and two named indexes with their statements as stored SQL, and three
    // autoindexes.
    void s2_fresh_store_at_28() {
        row([] {
            Store s;
            const auto result = fresh(s);
            require(result.reason == MigrationReason::none && result.report &&
                        result.report->version == 38 && result.report->applied == 38,
                    "The fresh-store entry takes the empty file to head 38 with 38 applied");
            s3::expect_rows(s3::read_stopped(s.file, s3::select_history, 39), v38::history38(),
                            "History rows 1-38, row 28 the #882 ID and digest, no row 39");
            Raw raw(s.path());
            const QList<std::pair<std::string_view, std::string_view>> named{
                {v28::tables[0], v28::statements[0]},
                {v28::indexes[0], v28::statements[1]},
                {v28::indexes[1], v28::statements[2]},
                {v28::tables[1], v28::statements[3]}};
            for (const auto &[name, statement] : named) {
                const auto type = name.starts_with("subathon_intake_hold_") ? "t:index" : "t:table";
                const auto table = name == v28::tables[1] ? q(v28::tables[1]) : q(v28::tables[0]);
                require(raw.rows("SELECT type,tbl_name,sql FROM sqlite_schema WHERE name='" +
                                 q(name) + "'") ==
                            QList<QStringList>{{type, "t:" + table, lit(statement)}},
                        q(name) + " stores its §4 statement byte for byte");
                name_probes(raw, q(name));
            }
            QList<QStringList> autos;
            for (const auto name : v28::autoindexes)
                autos << QStringList{"t:" + q(name), "null"};
            require(raw.rows("SELECT name,sql FROM sqlite_schema WHERE type='index' AND "
                             "name LIKE 'sqlite\\_autoindex\\_subathon\\_intake\\_holds\\_%' "
                             "ESCAPE '\\' OR name LIKE "
                             "'sqlite\\_autoindex\\_subathon\\_intake\\_payment\\_keys\\_%' "
                             "ESCAPE '\\' ORDER BY name") == autos,
                    "Exactly the three autoindexes, each with NULL SQL");
            require(only_v28(catalog(s.path())).size() == v28::objects,
                    "Seven schema objects belong to the two v28 tables");
        });
    }

    // S3: W1, the clock initial staging, is admitted on an empty fresh store at N (38 since #445;
    // 1296.1 (b), CD-2: through routed_successor).
    void s3_w1_on_fresh_28() {
        row([] {
            Store s;
            const auto result = fresh(s);
            require(result.reason == MigrationReason::none && result.report &&
                        result.report->version == 38,
                    "The fresh store is at head 38");
            s.open();
            in_session(s.writer, [](const auto &session) {
                fresh_head_fixture::initial(
                    session,
                    {{RetainedKind::configuration, "cfg"}, "synthetic review configuration", {}},
                    {"review-initial",
                     financial_refund_fixture::document(),
                     "cfg",
                     financial_refund_fixture::timer(financial_refund_fixture::Life::Active, 95),
                     0,
                     {}});
            });
            s3::shutdown_writer(s.writer);
        });
    }

    // S4: the exact-head gates hold at a built 28 as at 27 (§5 R2, R7-R13, R17-R18, CD-1), and
    // M4 (#963 §7 "Witness and routing", §8): they hold at the fresh N = 38 too, where the
    // RULES-007 host starts.
    void s4_exact_head_gates_at_28() {
        row([this] {
            const auto built = open_v28();
            require(head(built->writer) == 28, "The built v28 store is at head 28");
            const auto at28 = gates(built->writer);
            require(at28.routed, "routed_successor holds at 28");
            require(at28.rate_sync, "rate_sync_relation holds at 28");
            require(at28.carriers, "settlement_carriers holds at 28");
            s3::shutdown_writer(built->writer);
            Store s;
            (void)fresh(s);
            s.open();
            require(head(s.writer) == 38, "The fresh store is at head 38");
            const auto at38 = gates(s.writer);
            require(at38.routed, "routed_successor holds at 38");
            require(at38.rate_sync, "rate_sync_relation holds at 38");
            require(at38.carriers, "settlement_carriers holds at 38");
            const auto started = host_start(s.writer);
            require(started == rc::ChainRefusal::none,
                    QString("RULES-007 start() at 38 answers none (got %1)")
                        .arg(static_cast<int>(started)));
            s3::shutdown_writer(s.writer);
        });
    }

    // S6 (§5 R1): a forged v28 history row is catalog_mismatch; a row one past the list is
    // unsupported_version.
    void s6_forged_and_past_list() {
        row([this] {
            const auto seed = [](const QString &path, int version, const QString &id,
                                 const QByteArray &digest) {
                Raw raw(path);
                require(
                    raw.exec(QString("INSERT INTO subathon_migration_history(version,"
                                     "migration_id,content_sha256) VALUES (%1,'%2',X'%3')")
                                 .arg(QString::number(version), id, QString::fromLatin1(digest))),
                    "Seed a history row on the stopped store");
            };
            {
                Store forged;
                v27_.copy_to(forged.file);
                seed(forged.path(), 28, q(v28::id), QByteArray(access_001a_v27::digest.data()));
                forged.open();
                refuse(forged.path(),
                       {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                       [&](auto done) { return Fixture::enqueue(forged.writer, {}, done); });
                s3::shutdown_writer(forged.writer);
            }
            // K17 (#445): append one past the sealed v38 history.
            Store past;
            (void)fresh(past);
            seed(past.path(), 39, "successor-past-list-v1", QByteArray(64, 'a'));
            past.open();
            refuse(past.path(),
                   {StorageError::invalid_options, MigrationReason::unsupported_version},
                   [&](auto done) { return Fixture::enqueue(past.writer, {}, done); });
            s3::shutdown_writer(past.writer);
        });
    }

    // U1 (§4 l.219-220, H10): a v27 store with two support receipts sharing a payment
    // reference advances to N (38 since #445, the v28 through v38 entries) with zero
    // rows in both v28 tables and the v29 table; every existing object and row keeps its bytes. U3:
    // the shipped receipt reader then reads each receipt as written.
    void u1_upgrade_adds_empty_tables() {
        row([this] {
            const auto s = open_v27();
            seed_legacy(s->writer);
            // Read the committed rows beside the open writer (one writer per path, readers
            // allowed); the applied advance closes the writer itself (FS9).
            const auto schema_before = catalog(s->path());
            QList<QStringList> receipts_before, attempts_before;
            {
                Raw raw(s->path());
                receipts_before = raw.rows(receipts_query);
                attempts_before = raw.rows(attempts_query);
            }
            require(receipts_before.size() == 2 && attempts_before.size() == 2,
                    "Precondition: two pre-upgrade receipts, one attempt each");
            const auto result = advance(s->writer);
            require(result.reason == MigrationReason::none && result.report &&
                        result.report->version == 38 && result.report->applied == 11,
                    "The v27 store advances to 38, applying the v28 through v38 entries");
            Raw raw(s->path());
            require(raw.rows("SELECT count(*) FROM subathon_intake_holds") ==
                        QList<QStringList>{{"i:0"}},
                    "The upgrade writes no hold row");
            require(raw.rows("SELECT count(*) FROM subathon_intake_payment_keys") ==
                        QList<QStringList>{{"i:0"}},
                    "The upgrade registers no payment key");
            require(raw.rows(receipts_query) == receipts_before,
                    "Every receipt row keeps its bytes");
            require(raw.rows(attempts_query) == attempts_before,
                    "Every attempt row keeps its bytes");
            const auto after = v33::without_v33(v34::without_v34(v35::without_v35(
                v36::without_v36(v37::without_v37(v38::without_v38(catalog(s->path())))))));
            require(without_v29(without_v28(v30::without_v30(
                        v31::without_v31(v32::without_v32(after))))) == schema_before,
                    "Every v27 schema object keeps its bytes");
            require(only_v28(after).size() == v28::objects, "The seven v28 objects were added");
            require(only_v29(after).size() == v29::objects, "The two v29 objects were added");
            require(raw.rows("SELECT count(*) FROM subathon_twitch_management_audit") ==
                        QList<QStringList>{{"i:0"}},
                    "The upgrade writes no audit row");
        });
    }

    void u3_receipt_reader_control_at_28_data() {
        QTest::addColumn<int>("via"); // the version built before the advance, or 0
        QTest::newRow("original") << 0;
        QTest::newRow("past-day") << 33;
        QTest::newRow("rate-state") << 34;
        QTest::newRow("setup-sections") << 35;
        QTest::newRow("restore-review") << 36;
        QTest::newRow("timer-adjustments") << 37;
    }
    void u3_receipt_reader_control_at_28() {
        QFETCH(int, via);
        row([this, via] {
            auto s = std::make_unique<Store>();
            v27_.copy_to(s->file);
            if (via == 33)
                v34::build_v33(s->file, 27);
            else if (via == 34)
                v35::build_v34(s->file, 27);
            else if (via == 35)
                v36::build_v35(s->file, 27);
            else if (via == 36)
                v37::build_v36(s->file, 27);
            else if (via == 37)
                v38::build_v37(s->file, 27);
            s->open();
            seed_legacy(s->writer);
            const auto result = advance(s->writer);
            require(result.reason == MigrationReason::none && result.report &&
                        result.report->version == 38 &&
                        result.report->applied == (via ? 38 - via : 11),
                    "The populated store advances to 38");
            s->open();
            require(head(s->writer) == 38, "The reopened store is at head 38");
            for (const auto *id : {"P1", "P2"}) {
                const auto input = legacy(id);
                std::optional<core::ReceiptRecord> found;
                (void)qt_test_support::run_work(
                    s->writer,
                    [&](auto ctx) {
                        SqliteReceiptRepository repo(ctx);
                        found = repo.begin()->find(input.identity);
                        return 1;
                    },
                    10000);
                require(found && found->identity == input.identity &&
                            found->original_facts == input.facts &&
                            found->original_arrival == input.arrival && found->attempts.size() == 1,
                        QString("The shipped reader reads %1 as written").arg(id));
            }
            const auto at28 = gates(s->writer);
            require(at28.routed && at28.rate_sync && at28.carriers,
                    "The exact-head gates hold on the upgraded store");
            s3::shutdown_writer(s->writer);
        });
    }

    // M1 (#963 §7, Correction C4; K17): the production list's sixth entry is v29 with the #963
    // ID, the derived digest and prefix and the C4 statement byte for byte, and the list carries
    // the derived v38 seal and fresh allowance (storage_035 E01 and X06 recompute both).
    void m1_production_entry_is_v29() {
        row([] {
            const auto &entries = production().entries;
            require(entries.size() == 15, "The production list holds v24 through v38");
            const auto &e = entries[5];
            require(e.version == 29, "The sixth entry is version 29");
            require(e.version != 28, "Near miss: the sixth entry is not version 28");
            require(e.version != 30, "Near miss: the sixth entry is not version 30");
            const auto id = q(e.id);
            require(id == q(v29::id), "The entry ID is twitch-management-audit-v1");
            require(id != q(v29::id) + "_x", "Near miss: the ID is not the suffixed ID");
            require(id != q(v29::id).toUpper(), "Near miss: the ID is not the upper-case ID");
            require(!id.isEmpty(), "Near miss: the ID is not empty");
            require(q(e.step_sha256_hex) == q(v29::digest), "The step digest is the derived one");
            require(q(e.prefix_sha256_hex) == q(v29::prefix), "The prefix is the derived one");
            require(e.statements.size() == 1, "The entry has the one C4 statement");
            require(q(e.statements[0]) == q(v29::statement),
                    "The statement is C4's, byte for byte");
            const auto &m = production().sealed.migration;
            const auto &a = production().sealed.allowance;
            const auto &ms = v38::seal.migration;
            const auto &as = v38::seal.allowance;
            require(m.versions == ms.versions && m.id_bytes == ms.id_bytes &&
                        m.schema_objects == ms.schema_objects &&
                        m.manifest_utf8_bytes == ms.manifest_utf8_bytes,
                    "The sealed limits are {38, 55, 408, 5,024,409}");
            require(a.statements == as.statements &&
                        a.statement_utf8_bytes == as.statement_utf8_bytes &&
                        a.result_rows == as.result_rows &&
                        a.result_value_bytes == as.result_value_bytes,
                    "The sealed allowance is {81, 3,564, 898, 952,522}");
            const auto &f = production().fresh;
            require(f && f->statements == v38::fresh.statements &&
                        f->statement_utf8_bytes == v38::fresh.statement_utf8_bytes &&
                        f->result_rows == v38::fresh.result_rows &&
                        f->result_value_bytes == v38::fresh.result_value_bytes,
                    "The fresh allowance is {250, 8,804, 451, 476,284}");
        });
    }

    // M2 (#963 §7 "Fresh stores and advance", X20): the fresh store at 38 holds the empty audit
    // relation with C4 as its stored SQL and its key's autoindex with NULL SQL, two objects.
    void m2_fresh_store_at_29() {
        row([] {
            Store s;
            const auto result = fresh(s);
            require(result.reason == MigrationReason::none && result.report &&
                        result.report->version == 38 && result.report->applied == 38,
                    "The fresh-store entry takes the empty file to head 38 with 38 applied");
            s3::expect_rows(s3::read_stopped(s.file, s3::select_history, 39), v38::history38(),
                            "History rows 1-38, row 29 the #963 ID and digest, no row 39");
            Raw raw(s.path());
            require(raw.rows("SELECT type,tbl_name,sql FROM sqlite_schema WHERE name='" +
                             q(v29::table) + "'") ==
                        QList<QStringList>{{"t:table", "t:" + q(v29::table), lit(v29::statement)}},
                    "The audit relation stores the C4 statement byte for byte");
            name_probes(raw, q(v29::table));
            require(raw.rows("SELECT type,tbl_name,sql FROM sqlite_schema WHERE name='" +
                             q(v29::autoindex) + "'") ==
                        QList<QStringList>{{"t:index", "t:" + q(v29::table), "null"}},
                    "The key's autoindex has NULL SQL");
            name_probes(raw, q(v29::autoindex));
            require(only_v29(catalog(s.path())).size() == v29::objects,
                    "Two schema objects belong to the audit relation");
            require(raw.rows("SELECT count(*) FROM subathon_twitch_management_audit") ==
                        QList<QStringList>{{"i:0"}},
                    "The fresh relation is empty");
        });
    }

    // M2 (X20): a populated built v28 store advances once to 38; every v28 object and row keeps
    // its bytes, the relation is empty, and the reopened store verifies 38 with history 1-38.
    void m2_v28_advances_to_29() {
        row([this] {
            const auto s = open_v28();
            seed_legacy(s->writer);
            const auto schema_before = catalog(s->path());
            QList<QStringList> receipts_before;
            {
                Raw raw(s->path());
                receipts_before = raw.rows(receipts_query);
            }
            require(receipts_before.size() == 2, "Precondition: two pre-upgrade receipts");
            const auto result = advance(s->writer);
            require(result.reason == MigrationReason::none && result.report &&
                        result.report->version == 38 && result.report->applied == 10,
                    "The v28 store advances to 38, applying ten entries");
            {
                Raw raw(s->path());
                require(raw.rows("SELECT count(*) FROM subathon_twitch_management_audit") ==
                            QList<QStringList>{{"i:0"}},
                        "The upgrade writes no audit row");
                require(raw.rows(receipts_query) == receipts_before,
                        "Every receipt row keeps its bytes");
            }
            const auto after = v33::without_v33(v34::without_v34(v35::without_v35(
                v36::without_v36(v37::without_v37(v38::without_v38(catalog(s->path())))))));
            require(without_v29(v30::without_v30(v31::without_v31(v32::without_v32(after)))) ==
                        schema_before,
                    "Every v28 schema object keeps its bytes");
            require(only_v29(after).size() == v29::objects, "The two v29 objects were added");
            s->open();
            require(head(s->writer) == 38, "The reopened store is at head 38");
            s3::shutdown_writer(s->writer);
            s3::expect_rows(s3::read_stopped(s->file, s3::select_history, 39), v38::history38(),
                            "History rows 1-38 after the advance, no row 39");
        });
    }

    // M2 (§7, catalog §5 R1): a v29 history row whose digest is not the derived one, on the v29
    // objects, is catalog_mismatch (S6 moves the one-past-the-list row to 39).
    void m2_forged_v29_row() {
        row([this] {
            Store forged;
            v28_.copy_to(forged.file);
            {
                Raw raw(forged.path());
                require(raw.exec(q(v29::statement)), "Apply the v29 statement");
                require(raw.exec(QString("INSERT INTO subathon_migration_history(version,"
                                         "migration_id,content_sha256) VALUES (29,'%1',X'%2')")
                                     .arg(q(v29::id), QString::fromLatin1(v28::digest.data()))),
                        "Seed a forged v29 history row on the stopped store");
            }
            forged.open();
            refuse(forged.path(),
                   {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                   [&](auto done) { return Fixture::enqueue(forged.writer, {}, done); });
            s3::shutdown_writer(forged.writer);
        });
    }
};

QTEST_GUILESS_MAIN(Api882StepTests)
#include "step_tests.moc"
