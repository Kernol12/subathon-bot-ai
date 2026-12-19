// SPDX-License-Identifier: GPL-3.0-or-later
// API-882 (#882): the step v28 rows S1-S4, S6, U1 and U3 of the PR case table
// (connector-intake-holds-v1.md §1 (d), §4, §5; successor-catalog K17). S5 is the revised-baseline
// commit itself. Expected values come from the contract and v28_entry.hpp's independently derived
// literals, never from a run. Stores: the production fresh-store entry on an empty file, and a v27
// head built outside the writer on an empty v23 store (776.95: build_v24 to build_v27). SQL text,
// names and version tokens are compared as whole tokens, with near-miss probes.
#include "v28_entry.hpp"
#include "w1_heads.hpp"

#include "../support/fresh_head_fixture.hpp"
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

    s3::DisposableFile empty_v22_, empty_v23_, v27_;

    std::unique_ptr<Store> open_v27() {
        auto s = std::make_unique<Store>();
        v27_.copy_to(s->file);
        s->open();
        return s;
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
        });
    }

    // S1: the production list holds v24-v28; its last entry is v28 with the #882 ID, the
    // derived digest and prefix and the four §4 statements byte for byte.
    void s1_production_entry_is_v28() {
        row([] {
            const auto &entries = production().entries;
            require(entries.size() == 5, "The production list holds v24, v25, v26, v27 and v28");
            const auto &e = entries.back();
            require(e.version == 28, "The last entry is version 28");
            require(e.version != 27, "Near miss: the last entry is not version 27");
            require(e.version != 29, "Near miss: the last entry is not version 29");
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

    // S2: the fresh store reaches 28 with history 1-28 and seven new objects: the two §4 tables
    // and two named indexes with their statements as stored SQL, and three autoindexes.
    void s2_fresh_store_at_28() {
        row([] {
            Store s;
            const auto result = fresh(s);
            require(result.reason == MigrationReason::none && result.report &&
                        result.report->version == 28 && result.report->applied == 28,
                    "The fresh-store entry takes the empty file to head 28 with 28 applied");
            s3::expect_rows(s3::read_stopped(s.file, s3::select_history, 29), v28::history28(),
                            "History rows 1-28, row 28 the #882 ID and digest, no row 29");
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

    // S3: W1, the clock initial staging, is admitted on an empty fresh store at 28 (1296.1 (b),
    // CD-2: through routed_successor).
    void s3_w1_on_fresh_28() {
        row([] {
            Store s;
            const auto result = fresh(s);
            require(result.reason == MigrationReason::none && result.report &&
                        result.report->version == 28,
                    "The fresh store is at head 28");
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

    // S4: the exact-head gates hold at 28 as at 27 (§5 R2, R7-R13, R17-R18, CD-1).
    void s4_exact_head_gates_at_28() {
        row([] {
            Store s;
            (void)fresh(s);
            s.open();
            require(head(s.writer) == 28, "The fresh store is at head 28");
            const auto at28 = gates(s.writer);
            require(at28.routed, "routed_successor holds at 28");
            require(at28.rate_sync, "rate_sync_relation holds at 28");
            require(at28.carriers, "settlement_carriers holds at 28");
            const auto started = host_start(s.writer);
            require(started == rc::ChainRefusal::none,
                    QString("RULES-007 start() at 28 answers none (got %1)")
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
            Store past;
            v27_.copy_to(past.file);
            {
                Raw raw(past.path());
                for (const auto statement : v28::statements)
                    require(raw.exec(q(statement)), "Apply one v28 statement");
            }
            seed(past.path(), 28, q(v28::id), QByteArray(v28::digest.data()));
            seed(past.path(), 29, "successor-past-list-v1", QByteArray(64, 'a'));
            past.open();
            refuse(past.path(),
                   {StorageError::invalid_options, MigrationReason::unsupported_version},
                   [&](auto done) { return Fixture::enqueue(past.writer, {}, done); });
            s3::shutdown_writer(past.writer);
        });
    }

    // U1 (§4 l.219-220, H10): a v27 store with two support receipts sharing a payment
    // reference advances once to 28 with zero rows in both new tables; every existing object
    // and row keeps its bytes. U3: the shipped receipt reader then reads each receipt as written.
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
                        result.report->version == 28 && result.report->applied == 1,
                    "The v27 store advances to 28, applying one entry");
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
            const auto after = catalog(s->path());
            require(without_v28(after) == schema_before, "Every v27 schema object keeps its bytes");
            require(only_v28(after).size() == v28::objects, "The seven v28 objects were added");
        });
    }

    void u3_receipt_reader_control_at_28() {
        row([this] {
            const auto s = open_v27();
            seed_legacy(s->writer);
            const auto result = advance(s->writer);
            require(result.reason == MigrationReason::none && result.report &&
                        result.report->version == 28,
                    "The v27 store advances to 28");
            s->open();
            require(head(s->writer) == 28, "The reopened store is at head 28");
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
};

QTEST_GUILESS_MAIN(Api882StepTests)
#include "step_tests.moc"
