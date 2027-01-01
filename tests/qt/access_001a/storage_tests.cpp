// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001a (#1387, Part 1 under advisor 1387.1): the v27 migration rows A1-A8 of
// docs/contracts/identity-storage-v1.md §9 on real SQL. Expected values come from the contract
// (§3 DDL, §5 identity, §6 gates, §7 paths), never from a run. Stores: the production fresh-store
// entry on an empty file, and for the old list v26, v27 and v28 heads built outside the
// writer on an empty v23 store (776.95: build_v24, build_v25, build_v26, then api_882's build_v27
// and #963's build_v28). SQL text, names and version tokens are compared as whole tokens; each
// compared token has near-miss probes, one assertion each. Three programs share the rows (#738):
// A1 and A6 pin the heads of format 1 on the temporary old list, A2, A4 and A5 run on the shipped
// release 1, and A3, A7 and A8 on the three versions of the domain list.
#include "../api_882/v28_entry.hpp"
#include "../storage_035/format2/domain_advance.hpp"
#include "v27_entry.hpp"
#include "w1_heads.hpp"

#include "sqlite_row_values_p.hpp"
#include "sqlite_successor_readers.hpp"

#include <subathon/server/rule_chain_state.hpp>

#include <QSqlError>
#include <QSqlRecord>
#include <QUuid>

namespace {
using namespace storage_035_fixture;
namespace v27 = access_001a_v27;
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
namespace rc = subathon::server::rule_chain_state;
namespace domain = storage_035_domain;

// A disposable store and its ordinary writer, closed before the file goes.
struct Store {
    s3::DisposableFile file;
    SqliteWriter writer;
    QString path() const { return file.path(); }
    void open() {
        require(writer.open(path(), s3::setup_profile) == StorageError::none,
                "The ordinary writer opens the disposable store");
    }
};

// The production fresh-store entry on the store's empty path. It requires only admission; each
// row checks the result itself. The committed entry closes the writer (FS9).
MigrationResult fresh(Store &s) {
    s.open();
    return s3::collect_migration<MigrationResult>(
        [&](auto done) { return sd::enqueue_fresh_store(s.writer, {}, std::move(done)); });
}

// A raw QSQLITE connection on a stopped store. Every cell becomes one whole token:
// "null", "i:<integer>", "r:<real>", "t:<text>" or "x:<hex>".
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
        case QMetaType::Double:
            return "r:" + QString::number(v.toDouble());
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
[[maybe_unused]] QString lit(std::string_view value) { return "t:" + q(value); }

// The schema rows (type, name, tbl_name, sql) of a stopped store, ordered by type and name.
[[maybe_unused]] QList<QStringList> catalog(const QString &path) {
    Raw raw(path);
    return raw.rows("SELECT type,name,tbl_name,sql FROM sqlite_schema ORDER BY type,name");
}
#ifdef SUBATHON_SUCCESSOR_OLD_LIST
QList<QStringList> without_v27(QList<QStringList> rows) {
    rows.removeIf([](const QStringList &r) { return v27::v27_table(r[2].mid(2)); });
    return rows;
}
QList<QStringList> without_v28(QList<QStringList> rows) {
    rows.removeIf([](const QStringList &r) { return v28::v28_table(r[2].mid(2)); });
    return rows;
}
QList<QStringList> without_v29(QList<QStringList> rows) {
    rows.removeIf([](const QStringList &r) { return v29::v29_table(r[2].mid(2)); });
    return rows;
}
#endif
[[maybe_unused]] QList<QStringList> only_v27(QList<QStringList> rows) {
    rows.removeIf([](const QStringList &r) { return !v27::v27_table(r[2].mid(2)); });
    return rows;
}

// The six autoindexes of §5, by name.
const QStringList autoindexes{"sqlite_autoindex_subathon_identity_directory_1",
                              "sqlite_autoindex_subathon_identity_directory_2",
                              "sqlite_autoindex_subathon_identity_enrollment_control_1",
                              "sqlite_autoindex_subathon_identity_recovery_codes_1",
                              "sqlite_autoindex_subathon_identity_recovery_sets_1",
                              "sqlite_autoindex_subathon_identity_security_audit_1"};

// The near-miss probes of a name: a suffix, upper case and empty. Each is one assertion that
// the store holds no schema object of that exact name.
[[maybe_unused]] void name_probes(Raw &raw, const QString &name) {
    for (const auto &miss : {name + "_x", name.toUpper(), QString()})
        require(raw.rows("SELECT count(*) FROM sqlite_schema WHERE name='" + miss + "'") ==
                    QList<QStringList>{{"i:0"}},
                "Near miss '" + miss + "' of " + name + " is no schema object");
}

#ifdef SUBATHON_SUCCESSOR_OLD_LIST
// Null RULES-007 ports (session_016/catalog_host_tests.cpp:181-207): start() reads none of them.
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
#endif

// The exact-head gates of §6 on one owner-thread session.
struct Gates {
    bool routed = false, rate_sync = false, carriers = false, v26 = false, v27 = false;
};
[[maybe_unused]] Gates gates(SqliteWriter &writer) {
    Gates g;
    in_session(writer, [&g](const auto &s) {
        g.routed = sd::routed_successor(s);
        g.rate_sync = sd::rate_sync_relation(s);
        g.carriers = subathon::server::sqlite_row_values::settlement_carriers(s);
        g.v26 = sd::CatalogWriterAccess::verified_v26(s);
        g.v27 = sd::CatalogWriterAccess::verified_v27(s);
    });
    return g;
}

// Readable synthetic SQL values for A5.
[[maybe_unused]] QString b(const QString &text) { return "CAST('" + text + "' AS BLOB)"; }
[[maybe_unused]] QString repeated(char c, int n) {
    return "CAST(replace(hex(zeroblob(" + QString::number(n) + ")),'00','" + QChar(c) +
           "') AS BLOB)";
}
} // namespace

class Access001aStorageTests final : public QObject {
    Q_OBJECT

#ifdef SUBATHON_SUCCESSOR_OLD_LIST
    s3::DisposableFile empty_v22_, empty_v23_, v26_, v27_, v28_;

    std::unique_ptr<Store> open_v26() {
        auto s = std::make_unique<Store>();
        v26_.copy_to(s->file);
        s->open();
        return s;
    }
    // K17 (882.11): head-27 coverage through the built v27 store.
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
#endif

  private slots:
#ifdef SUBATHON_SUCCESSOR_OLD_LIST
    void initTestCase() {
        row([this] {
            build_empty_v22(empty_v22_);
            empty_v22_.copy_to(empty_v23_);
            rebuild_v23(empty_v23_);
            empty_v23_.copy_to(v26_);
            rates_015::build_v24(v26_);
            acct_012_v26::build_v25(v26_);
            v27::build_v26(v26_);
            v26_.copy_to(v27_);
            v28::build_v27(v27_);
            v27_.copy_to(v28_);
            v29::build_v28(v28_);
        });
    }

    // A1: the production list's fourth entry is v27 with the I1-I3 literals and the §3
    // statements (index-based since #882; api_882 S1 pins the v28 entry).
    void a1_production_entry_is_v27() {
        row([] {
            const auto &entries = production().entries;
            require(entries.size() == 15, "The production list holds v24 through v38 (P1)");
            const auto &e = entries[3];
            require(e.version == 27, "The fourth entry is version 27");
            require(e.version != 26, "Near miss: the fourth entry is not version 26");
            require(e.version != 28, "Near miss: the fourth entry is not version 28");
            const auto id = q(e.id);
            require(id == q(v27::id), "The entry ID is identity-enrollment-storage-v1");
            require(id != q(v27::id) + "_x", "Near miss: the ID is not the suffixed ID");
            require(id != q(v27::id).toUpper(), "Near miss: the ID is not the upper-case ID");
            require(!id.isEmpty(), "Near miss: the ID is not empty");
            require(q(e.step_sha256_hex) == q(v27::digest), "The step digest is I2");
            require(q(e.prefix_sha256_hex) == q(v27::prefix), "The prefix is I3");
            require(e.statements.size() == 5, "The entry has the five §3 statements");
            for (std::size_t i = 0; i < 5; ++i)
                require(q(e.statements[i]) == q(v27::statements[i]),
                        QString("Statement %1 is the contract's, byte for byte").arg(i + 1));
        });
    }

    // A2: the fresh store reaches N (38 since #445) with history 1-N and the §3/§5 schema
    // objects.
    void a2_fresh_store_at_27() {
        row([] {
            Store s;
            const auto result = fresh(s);
            require(result.reason == MigrationReason::none && result.report &&
                        result.report->version == 38 && result.report->applied == 38,
                    "The fresh-store entry takes the empty file to head 38 with 38 applied");
            s3::expect_rows(s3::read_stopped(s.file, s3::select_history, 39), v38::history38(),
                            "History rows 1-38, row 27 the I1 ID and I2 digest, no row 39");
            Raw raw(s.path());
            for (std::size_t i = 0; i < 5; ++i) {
                const auto name = q(v27::tables[i]);
                require(raw.rows("SELECT type,tbl_name,sql FROM sqlite_schema WHERE name='" + name +
                                 "'") ==
                            QList<QStringList>{{"t:table", "t:" + name, lit(v27::statements[i])}},
                        name + " is one table whose stored SQL is its §3 statement");
                name_probes(raw, name);
            }
            QList<QStringList> indexes;
            for (const auto &name : autoindexes)
                indexes << QStringList{"t:" + name, "null"};
            require(raw.rows("SELECT name,sql FROM sqlite_schema WHERE type='index' AND "
                             "tbl_name LIKE 'subathon\\_identity\\_%' ESCAPE '\\' ORDER BY "
                             "name") == indexes,
                    "Exactly the six §5 autoindexes, each with NULL SQL");
            for (const auto &name : autoindexes)
                name_probes(raw, name);
        });
    }

    // A3: a built v26 store advances once to N (38 since #445; M1); it keeps every earlier object
    // (M5) and its v27 objects and history equal the fresh store's (A2).
    void a3_v26_advances_to_27() {
        row([this] {
            const auto before = catalog(v26_.path());
            const auto s = open_v26();
            require(head(s->writer) == 26, "The built v26 store is recognized at head 26");
            const auto result = advance(s->writer);
            require(result.reason == MigrationReason::none && result.report &&
                        result.report->version == 38 && result.report->applied == 12,
                    "The v26 store advances to 38, applying the v27 through v38 entries");
            s->open();
            require(head(s->writer) == 38, "The reopened store is at head 38");
            s3::shutdown_writer(s->writer);
            s3::expect_rows(s3::read_stopped(s->file, s3::select_history, 39), v38::history38(),
                            "History rows 1-38 after the advance");
            const auto after = catalog(s->path());
            const auto at34 =
                v35::without_v35(v36::without_v36(v37::without_v37(v38::without_v38(after))));
            require(without_v29(without_v28(without_v27(v30::without_v30(v31::without_v31(
                        v32::without_v32(v33::without_v33(v34::without_v34(at34)))))))) == before,
                    "Every v26 schema object keeps its bytes");
            Store f;
            (void)fresh(f);
            require(only_v27(after) == only_v27(catalog(f.path())) &&
                        only_v27(after).size() == v27::objects,
                    "The 11 v27 objects equal the fresh store's");
        });
    }
#elif !defined(SUBATHON_SUCCESSOR_FIXTURE_CATALOG)
    // A2: the fresh store reaches release 1 with its history row and the §3/§5 schema objects.
    void a2_fresh_store_at_27() {
        row([] {
            Store s;
            const auto result = fresh(s);
            s3::expect_current(result, 1, 1);
            domain::require_version(s.path(), 1);
            Raw raw(s.path());
            for (std::size_t i = 0; i < 5; ++i) {
                const auto name = q(v27::tables[i]);
                require(raw.rows("SELECT type,tbl_name,sql FROM sqlite_schema WHERE name='" + name +
                                 "'") ==
                            QList<QStringList>{{"t:table", "t:" + name, lit(v27::statements[i])}},
                        name + " is one table whose stored SQL is its §3 statement");
                name_probes(raw, name);
            }
            QList<QStringList> indexes;
            for (const auto &name : autoindexes)
                indexes << QStringList{"t:" + name, "null"};
            require(raw.rows("SELECT name,sql FROM sqlite_schema WHERE type='index' AND "
                             "tbl_name LIKE 'subathon\\_identity\\_%' ESCAPE '\\' ORDER BY "
                             "name") == indexes,
                    "Exactly the six §5 autoindexes, each with NULL SQL");
            for (const auto &name : autoindexes)
                name_probes(raw, name);
        });
    }
#endif

#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    // A3: a store of release 1 advances once to version 3; it keeps every earlier object and row,
    // and its v27 objects equal the fresh store's (A2).
    void a3_v26_advances_to_27() {
        row([] {
            Store s, f;
            domain::build(s.file, 1);
            s.open();
            const auto before = only_v27(catalog(s.path()));
            domain::advance(s.writer, s.path(), 1);
            const auto after = only_v27(catalog(s.path()));
            s3::expect_current(fresh(f), 3, 3);
            require(after == before && after == only_v27(catalog(f.path())) &&
                        after.size() == v27::objects,
                    "The 11 v27 objects equal the earlier and the fresh store's");
        });
    }
#else
    // A4: columns, indexes and foreign keys of the five tables, as §3 declares them.
    void a4_table_shapes() {
        row([] {
            Store s;
            (void)fresh(s);
            Raw raw(s.path());
            const auto columns = [&raw](const QString &table) {
                return raw.rows("SELECT name,type,\"notnull\",pk FROM pragma_table_xinfo('" +
                                table + "') ORDER BY cid");
            };
            const auto c = [](const char *name, const char *type, int nn, int pk) {
                return QStringList{QString("t:") + name, QString("t:") + type,
                                   "i:" + QString::number(nn), "i:" + QString::number(pk)};
            };
            require(columns("subathon_identity_directory") ==
                        QList<QStringList>{
                            c("installation_ref", "BLOB", 1, 1), c("username_key", "BLOB", 1, 2),
                            c("normalization", "INTEGER", 1, 0), c("account_ref", "BLOB", 1, 0),
                            c("binding_ref", "BLOB", 1, 0), c("revision_ref", "BLOB", 1, 0)},
                    "T1 columns");
            require(columns("subathon_identity_enrollment_control") ==
                        QList<QStringList>{
                            c("installation_ref", "BLOB", 1, 1), c("revision_ref", "BLOB", 1, 0),
                            c("bootstrap", "INTEGER", 1, 0), c("code_digest", "BLOB", 0, 0),
                            c("code_issued_utc_ms", "INTEGER", 0, 0),
                            c("code_expires_utc_ms", "INTEGER", 0, 0)},
                    "T2 columns");
            require(columns("subathon_identity_recovery_sets") ==
                        QList<QStringList>{
                            c("installation_ref", "BLOB", 1, 1), c("account_ref", "BLOB", 1, 2),
                            c("generation", "INTEGER", 1, 0), c("revision_ref", "BLOB", 1, 0)},
                    "T3 columns");
            require(columns("subathon_identity_recovery_codes") ==
                        QList<QStringList>{
                            c("installation_ref", "BLOB", 1, 1), c("selector", "BLOB", 1, 2),
                            c("account_ref", "BLOB", 1, 0), c("generation", "INTEGER", 1, 0),
                            c("verifier", "BLOB", 1, 0), c("status", "INTEGER", 1, 0)},
                    "T4 columns");
            require(columns("subathon_identity_security_audit") ==
                        QList<QStringList>{
                            c("installation_ref", "BLOB", 1, 1), c("ordinal", "INTEGER", 1, 2),
                            c("category", "TEXT", 1, 0), c("operation_ref", "BLOB", 1, 0),
                            c("actor_ref", "BLOB", 0, 0), c("target_ref", "BLOB", 0, 0),
                            c("subject_ref", "BLOB", 0, 0), c("utc_ms", "INTEGER", 1, 0)},
                    "T5 columns");

            // Each autoindex: its table, uniqueness, origin and key columns in order.
            QList<QStringList> indexes;
            for (std::size_t i = 0; i < 5; ++i)
                indexes << raw.rows(
                    "SELECT '" + q(v27::tables[i]) +
                    "',l.name,l.\"unique\",l.origin,(SELECT group_concat(name,',') FROM "
                    "(SELECT name FROM pragma_index_info(l.name) ORDER BY seqno)) FROM "
                    "pragma_index_list('" +
                    q(v27::tables[i]) + "') AS l ORDER BY l.name");
            const auto x = [](const char *table, const char *index, const char *origin,
                              const char *keys) {
                return QStringList{QString("t:") + table, QString("t:") + index, "i:1",
                                   QString("t:") + origin, QString("t:") + keys};
            };
            require(
                indexes ==
                    QList<QStringList>{x("subathon_identity_directory",
                                         "sqlite_autoindex_subathon_identity_directory_1", "pk",
                                         "installation_ref,username_key"),
                                       x("subathon_identity_directory",
                                         "sqlite_autoindex_subathon_identity_directory_2", "u",
                                         "installation_ref,account_ref"),
                                       x("subathon_identity_enrollment_control",
                                         "sqlite_autoindex_subathon_identity_enrollment_control_1",
                                         "pk", "installation_ref"),
                                       x("subathon_identity_recovery_sets",
                                         "sqlite_autoindex_subathon_identity_recovery_sets_1", "pk",
                                         "installation_ref,account_ref"),
                                       x("subathon_identity_recovery_codes",
                                         "sqlite_autoindex_subathon_identity_recovery_codes_1",
                                         "pk", "installation_ref,selector"),
                                       x("subathon_identity_security_audit",
                                         "sqlite_autoindex_subathon_identity_security_audit_1",
                                         "pk", "installation_ref,ordinal")},
                "The six autoindexes: table, unique, origin and key columns");

            // Foreign keys: (table, parent, from, to), no actions.
            QList<QStringList> keys;
            for (std::size_t i = 0; i < 5; ++i)
                keys << raw.rows("SELECT '" + q(v27::tables[i]) +
                                 "',\"table\",\"from\",\"to\",on_update,on_delete FROM "
                                 "pragma_foreign_key_list('" +
                                 q(v27::tables[i]) + "') ORDER BY id,seq");
            const auto k = [](const char *table, const char *parent, const char *column) {
                return QStringList{QString("t:") + table,  QString("t:") + parent,
                                   QString("t:") + column, QString("t:") + column,
                                   "t:NO ACTION",          "t:NO ACTION"};
            };
            require(
                keys ==
                    QList<QStringList>{
                        k("subathon_identity_directory", "subathon_accounts", "installation_ref"),
                        k("subathon_identity_directory", "subathon_accounts", "account_ref"),
                        k("subathon_identity_enrollment_control", "subathon_account_installation",
                          "installation_ref"),
                        k("subathon_identity_recovery_sets", "subathon_accounts",
                          "installation_ref"),
                        k("subathon_identity_recovery_sets", "subathon_accounts", "account_ref"),
                        k("subathon_identity_recovery_codes", "subathon_identity_recovery_sets",
                          "installation_ref"),
                        k("subathon_identity_recovery_codes", "subathon_identity_recovery_sets",
                          "account_ref"),
                        k("subathon_identity_security_audit", "subathon_account_installation",
                          "installation_ref")},
                "The eight foreign key columns of §3");
        });
    }

    // A5: on a stopped copy of the fresh store, one accepted row per table and each §4 CHECK,
    // key and foreign key refusing a row that violates only it. Installation "I"; accounts A-E
    // and L (257 bytes, longer than T1/T3/T4 accept).
    void a5_constraints() {
        row([] {
            Store s;
            (void)fresh(s);
            Raw raw(s.path());
            require(raw.exec("INSERT INTO subathon_account_installation VALUES(1," + b("I") + "," +
                             b("E") + "," + b("R") + ")"),
                    "Seed the installation");
            for (const auto &account : {b("A"), b("B"), b("C"), b("D"), b("E"), repeated('L', 257)})
                require(raw.exec("INSERT INTO subathon_accounts VALUES(" + b("I") + "," + account +
                                 ",1," + b("E") + "," + b("R") + ")"),
                        "Seed an account");

            struct Case {
                bool accepted;
                const char *what;
                QString sql;
            };
            const auto dir = [](const QString &key, const QString &norm, const QString &account,
                                const QString &binding, const QString &revision) {
                return "INSERT INTO subathon_identity_directory VALUES(" + b("I") + "," + key +
                       "," + norm + "," + account + "," + binding + "," + revision + ")";
            };
            const auto control = [](const QString &revision, const QString &bootstrap,
                                    const QString &digest, const QString &issued,
                                    const QString &expires, const QString &installation) {
                return "INSERT INTO subathon_identity_enrollment_control VALUES(" + installation +
                       "," + revision + "," + bootstrap + "," + digest + "," + issued + "," +
                       expires + ")";
            };
            const auto set = [](const QString &account, const QString &generation,
                                const QString &revision) {
                return "INSERT INTO subathon_identity_recovery_sets VALUES(" + b("I") + "," +
                       account + "," + generation + "," + revision + ")";
            };
            const auto code = [](const QString &selector, const QString &account,
                                 const QString &generation, const QString &verifier,
                                 const QString &status) {
                return "INSERT INTO subathon_identity_recovery_codes VALUES(" + b("I") + "," +
                       selector + "," + account + "," + generation + "," + verifier + "," + status +
                       ")";
            };
            const auto audit = [](const QString &installation, const QString &ordinal,
                                  const QString &category, const QString &operation,
                                  const QString &actor, const QString &subject,
                                  const QString &utc) {
                return "INSERT INTO subathon_identity_security_audit VALUES(" + installation + "," +
                       ordinal + "," + category + "," + operation + "," + actor + "," + actor +
                       "," + subject + "," + utc + ")";
            };
            const auto d32 = repeated('d', 32);
            const QList<Case> cases{
                // T1
                {true, "T1 accepts a folded key", dir(b("streamer"), "1", b("A"), b("b"), b("r"))},
                {true, "T1 accepts a 32-byte key",
                 dir(repeated('b', 32), "1", b("B"), b("b"), b("r"))},
                {true, "T1 accepts a 3-byte key", dir(b("abc"), "1", b("C"), b("b"), b("r"))},
                {true, "T1 accepts '.', '_' and '-' after the first byte",
                 dir(b("x.y_z-0"), "1", b("D"), b("b"), b("r"))},
                {false, "T1 refuses a 2-byte key", dir(b("ab"), "1", b("E"), b("b"), b("r"))},
                {false, "T1 refuses a 33-byte key",
                 dir(repeated('a', 33), "1", b("E"), b("b"), b("r"))},
                {false, "T1 refuses an upper-case byte",
                 dir(b("Streamer"), "1", b("E"), b("b"), b("r"))},
                {false, "T1 refuses a first byte '-'", dir(b("-abc"), "1", b("E"), b("b"), b("r"))},
                {false, "T1 refuses a space", dir(b("ab c"), "1", b("E"), b("b"), b("r"))},
                {false, "T1 refuses a non-ASCII byte",
                 dir("X'61c3a962'", "1", b("E"), b("b"), b("r"))},
                {false, "T1 refuses a NUL byte", dir("X'61620063'", "1", b("E"), b("b"), b("r"))},
                {false, "T1 refuses a TEXT key", dir("'streamer'", "1", b("E"), b("b"), b("r"))},
                {false, "T1 refuses normalization 2", dir(b("eve"), "2", b("E"), b("b"), b("r"))},
                {false, "T1 refuses a 257-byte account",
                 dir(b("eve"), "1", repeated('L', 257), b("b"), b("r"))},
                {false, "T1 refuses an empty binding", dir(b("eve"), "1", b("E"), "X''", b("r"))},
                {false, "T1 refuses a 4,097-byte revision",
                 dir(b("eve"), "1", b("E"), b("b"), repeated('r', 4097))},
                {false, "T1 refuses a second account for one key",
                 dir(b("streamer"), "1", b("E"), b("b"), b("r"))},
                {false, "T1 refuses a second key for one account",
                 dir(b("eve"), "1", b("A"), b("b"), b("r"))},
                {false, "T1 refuses an unknown account",
                 dir(b("eve"), "1", b("Z"), b("b"), b("r"))},
                // T2: one installation, so the refusals run before the accepted row.
                {false, "T2 refuses bootstrap 2",
                 control(b("r"), "2", "NULL", "NULL", "NULL", b("I"))},
                {false, "T2 refuses a 31-byte digest",
                 control(b("r"), "0", repeated('d', 31), "1000", "2000", b("I"))},
                {false, "T2 refuses a digest without times",
                 control(b("r"), "0", d32, "NULL", "NULL", b("I"))},
                {false, "T2 refuses times without a digest",
                 control(b("r"), "0", "NULL", "1000", "2000", b("I"))},
                {false, "T2 refuses issued equal to expiry",
                 control(b("r"), "0", d32, "1000", "1000", b("I"))},
                {false, "T2 refuses a REAL issue time",
                 control(b("r"), "0", d32, "1000.5", "2000", b("I"))},
                {false, "T2 refuses a closed record with a code",
                 control(b("r"), "1", d32, "1000", "2000", b("I"))},
                {false, "T2 refuses an empty revision",
                 control("X''", "0", "NULL", "NULL", "NULL", b("I"))},
                {false, "T2 refuses an unknown installation",
                 control(b("r"), "0", "NULL", "NULL", "NULL", b("J"))},
                {true, "T2 accepts an open record with a code",
                 control(b("r"), "0", d32, "1000", "2000", b("I"))},
                {false, "T2 refuses a second record",
                 control(b("r"), "0", "NULL", "NULL", "NULL", b("I"))},
                {false, "T2 refuses closing with the code kept",
                 "UPDATE subathon_identity_enrollment_control SET bootstrap=1"},
                {true, "T2 accepts closing that removes the code",
                 "UPDATE subathon_identity_enrollment_control SET bootstrap=1,code_digest=NULL,"
                 "code_issued_utc_ms=NULL,code_expires_utc_ms=NULL"},
                // T3
                {true, "T3 accepts generation 1", set(b("A"), "1", b("r"))},
                {false, "T3 refuses generation 0", set(b("B"), "0", b("r"))},
                {false, "T3 refuses an empty revision", set(b("B"), "1", "X''")},
                {false, "T3 refuses a 257-byte account", set(repeated('L', 257), "1", b("r"))},
                {false, "T3 refuses an unknown account", set(b("Z"), "1", b("r"))},
                {false, "T3 refuses a second set for one account", set(b("A"), "2", b("r"))},
                // T4
                {true, "T4 accepts a selector of alphabet A",
                 code(b("0ABC9Z"), b("A"), "1", b("v"), "0")},
                {true, "T4 accepts a 127-byte verifier",
                 code(b("0ABC9Y"), b("A"), "1", repeated('v', 127), "1")},
                {false, "T4 refuses a 5-byte selector", code(b("0ABC9"), b("A"), "1", b("v"), "0")},
                {false, "T4 refuses a 7-byte selector",
                 code(b("0ABC9XW"), b("A"), "1", b("v"), "0")},
                {false, "T4 refuses I in a selector", code(b("0ABC9I"), b("A"), "1", b("v"), "0")},
                {false, "T4 refuses L in a selector", code(b("0ABC9L"), b("A"), "1", b("v"), "0")},
                {false, "T4 refuses O in a selector", code(b("0ABC9O"), b("A"), "1", b("v"), "0")},
                {false, "T4 refuses U in a selector", code(b("0ABC9U"), b("A"), "1", b("v"), "0")},
                {false, "T4 refuses a lower-case selector",
                 code(b("0abc9x"), b("A"), "1", b("v"), "0")},
                {false, "T4 refuses a NUL in a selector",
                 code("X'304142430039'", b("A"), "1", b("v"), "0")},
                {false, "T4 refuses a TEXT selector", code("'0ABC9X'", b("A"), "1", b("v"), "0")},
                {false, "T4 refuses a 128-byte verifier",
                 code(b("0ABC9X"), b("A"), "1", repeated('v', 128), "0")},
                {false, "T4 refuses an empty verifier", code(b("0ABC9X"), b("A"), "1", "X''", "0")},
                {false, "T4 refuses status 2", code(b("0ABC9X"), b("A"), "1", b("v"), "2")},
                {false, "T4 refuses generation 0", code(b("0ABC9X"), b("A"), "0", b("v"), "0")},
                {false, "T4 refuses an account without a set",
                 code(b("0ABC9X"), b("B"), "1", b("v"), "0")},
                {false, "T4 refuses a second code with one selector",
                 code(b("0ABC9Z"), b("A"), "1", b("v"), "0")},
                // T5
                {true, "T5 accepts setup_code_issued without actor or subject",
                 audit(b("I"), "1", "'setup_code_issued'", b("op"), "NULL", "NULL", "1000")},
                {true, "T5 accepts initial_owner_enrolled with actor, target and subject",
                 audit(b("I"), "2", "'initial_owner_enrolled'", b("op"), b("A"), b("s"), "2000")},
                {false, "T5 refuses ordinal 0",
                 audit(b("I"), "0", "'setup_code_issued'", b("op"), "NULL", "NULL", "1000")},
                {false, "T5 refuses an empty category",
                 audit(b("I"), "3", "''", b("op"), "NULL", "NULL", "1000")},
                {false, "T5 refuses a 65-byte category",
                 audit(b("I"), "3", "CAST(" + repeated('c', 65) + " AS TEXT)", b("op"), "NULL",
                       "NULL", "1000")},
                {false, "T5 refuses a BLOB category",
                 audit(b("I"), "3", b("setup_code_issued"), b("op"), "NULL", "NULL", "1000")},
                {false, "T5 refuses an empty operation",
                 audit(b("I"), "3", "'setup_code_issued'", "X''", "NULL", "NULL", "1000")},
                {false, "T5 refuses a 257-byte actor",
                 audit(b("I"), "3", "'setup_code_issued'", b("op"), repeated('a', 257), "NULL",
                       "1000")},
                {false, "T5 refuses a 4,097-byte subject",
                 audit(b("I"), "3", "'setup_code_issued'", b("op"), "NULL", repeated('s', 4097),
                       "1000")},
                {false, "T5 refuses a NULL time",
                 audit(b("I"), "3", "'setup_code_issued'", b("op"), "NULL", "NULL", "NULL")},
                {false, "T5 refuses a REAL time",
                 audit(b("I"), "3", "'setup_code_issued'", b("op"), "NULL", "NULL", "1.5")},
                {false, "T5 refuses an unknown installation",
                 audit(b("J"), "3", "'setup_code_issued'", b("op"), "NULL", "NULL", "1000")},
                {false, "T5 refuses a second row with one ordinal",
                 audit(b("I"), "1", "'setup_code_issued'", b("op"), "NULL", "NULL", "1000")},
            };
            for (const auto &c : cases)
                require(raw.exec(c.sql) == c.accepted, c.what);
            require(raw.rows("SELECT (SELECT count(*) FROM subathon_identity_directory),"
                             "(SELECT count(*) FROM subathon_identity_enrollment_control),"
                             "(SELECT count(*) FROM subathon_identity_recovery_sets),"
                             "(SELECT count(*) FROM subathon_identity_recovery_codes),"
                             "(SELECT count(*) FROM subathon_identity_security_audit)") ==
                        QList<QStringList>{{"i:4", "i:1", "i:1", "i:2", "i:2"}},
                    "Only the accepted rows are stored");
            require(raw.rows("SELECT bootstrap,code_digest FROM "
                             "subathon_identity_enrollment_control") ==
                        QList<QStringList>{{"i:1", "null"}},
                    "The record is closed and holds no code");
        });
    }
#endif

#ifdef SUBATHON_SUCCESSOR_OLD_LIST
    // A6: the exact-head gates hold at N (38 since #445), at a built 28, at a built 27 and at a
    // built 26; each witness holds only at its head.
    void a6_exact_head_gates() {
        row([this] {
            Store s;
            (void)fresh(s);
            s.open();
            require(head(s.writer) == 38, "The fresh store is at head 38");
            const auto at38 = gates(s.writer);
            require(at38.routed, "routed_successor holds at 38");
            require(at38.rate_sync, "rate_sync_relation holds at 38");
            require(at38.carriers, "settlement_carriers holds at 38");
            require(!at38.v27, "verified_v27 is false at 38");
            require(!at38.v26, "verified_v26 is false at 38");
            s3::shutdown_writer(s.writer);
            const auto built28 = open_v28();
            require(head(built28->writer) == 28, "The built v28 store is at head 28");
            const auto at28 = gates(built28->writer);
            require(at28.routed, "routed_successor holds at 28");
            require(at28.rate_sync, "rate_sync_relation holds at 28");
            require(at28.carriers, "settlement_carriers holds at 28");
            require(!at28.v27, "verified_v27 is false at 28");
            require(!at28.v26, "verified_v26 is false at 28");
            s3::shutdown_writer(built28->writer);
            const auto built27 = open_v27();
            require(head(built27->writer) == 27, "The built v27 store is at head 27");
            const auto at27 = gates(built27->writer);
            require(at27.routed, "routed_successor holds at 27");
            require(at27.rate_sync, "rate_sync_relation holds at 27");
            require(at27.carriers, "settlement_carriers holds at 27");
            require(at27.v27, "verified_v27 holds at 27");
            require(!at27.v26, "verified_v26 is false at 27");
            s3::shutdown_writer(built27->writer);
            const auto built = open_v26();
            require(head(built->writer) == 26, "The built v26 store is at head 26");
            const auto at26 = gates(built->writer);
            require(at26.routed, "routed_successor holds at 26");
            require(at26.rate_sync, "rate_sync_relation holds at 26");
            require(at26.carriers, "settlement_carriers holds at 26");
            require(at26.v26, "verified_v26 holds at 26");
            require(!at26.v27, "verified_v27 is false at 26");
            s3::shutdown_writer(built->writer);
        });
    }

    // A7: the RULES-007 host starts only on the current head: a built 26 under the list ending at
    // N is unsupported_version, the fresh N starts (W3; N = 38 since #445).
    void a7_rule_chain_host_head() {
        row([this] {
            const auto built = open_v26();
            require(head(built->writer) == 26, "The built v26 store is at head 26");
            const auto at26 = host_start(built->writer);
            require(at26 == rc::ChainRefusal::unsupported_version,
                    QString("start() at a built 26 answers unsupported_version (got %1)")
                        .arg(static_cast<int>(at26)));
            s3::shutdown_writer(built->writer);
            Store s;
            (void)fresh(s);
            s.open();
            require(head(s.writer) == 38, "The fresh store is at head 38");
            const auto at38 = host_start(s.writer);
            require(at38 == rc::ChainRefusal::none,
                    QString("start() at 38 answers none (got %1)").arg(static_cast<int>(at38)));
            s3::shutdown_writer(s.writer);
        });
    }

    // A8: recognition at N (38 since #445) within the unchanged caps; the row field is 453, I7's
    // 391 plus v28's 7 schema rows and 1 history row plus three v29, six v30, five v31, six
    // v32, nine v33, three v34, three v35, three v36, seven v37 and nine v38 rows. The built
    // v27 store keeps I7's 391 and the built v28 store 399.
    void a8_recognition_charge() {
        row([this] {
            const auto built27 = open_v27();
            require(head(built27->writer) == 27, "The built v27 store is recognized at head 27");
            const auto at27 = Fixture::recognition_charge(built27->writer);
            s3::shutdown_writer(built27->writer);
            require(at27[2] == 391, QString("Recognition rows 391 (got %1)").arg(at27[2]));
            const auto built28 = open_v28();
            require(head(built28->writer) == 28, "The built v28 store is recognized at head 28");
            const auto at28 = Fixture::recognition_charge(built28->writer);
            s3::shutdown_writer(built28->writer);
            require(at28[2] == 399, QString("Recognition rows 399 (got %1)").arg(at28[2]));
            Store s;
            (void)fresh(s);
            s.open();
            require(head(s.writer) == 38, "The fresh store is recognized at head 38");
            const auto charge = Fixture::recognition_charge(s.writer);
            s3::shutdown_writer(s.writer);
            require(charge[2] == 453, QString("Recognition rows 453 (got %1)").arg(charge[2]));
            constexpr std::array<qsizetype, 5> caps{12, 1322, 634, 7334, 693'858};
            for (std::size_t i = 0; i < caps.size(); ++i)
                require(charge[i] <= caps[i],
                        QString("Recognition field %1 within its cap %2 (got %3)")
                            .arg(i)
                            .arg(caps[i])
                            .arg(charge[i]));
        });
    }
#elif defined(SUBATHON_SUCCESSOR_DOMAIN_LIST)
    // A7: the RULES-007 host starts only on the last version of the list: an authentic version 1 is
    // unsupported_version, the fresh version 3 starts (W3).
    void a7_rule_chain_host_head() {
        row([] {
            Store first, s;
            domain::build(first.file, 1);
            domain::require_release(first.path(), 1, false);
            s3::expect_current(fresh(s), 3, 3);
            domain::require_version(s.path(), 3);
        });
    }

    // A8: recognition at each version within the unchanged caps. Each version is its own release
    // identity, the gates of §6 are open there, and no witness of format 1 holds.
    void a8_recognition_charge() {
        row([] {
            domain::require_seals(domain::sealed, domain::fresh);
            for (const auto &want :
                 {sd::release_v1_identity, sd::SuccessorIdentity{2, domain::id_2, domain::digest_2},
                  sd::SuccessorIdentity{3, domain::id_3, domain::digest_3}}) {
                Store s;
                if (want.version == 3)
                    (void)fresh(s);
                else
                    domain::build(s.file, want.version);
                s.open();
                require(head(s.writer) == want.version, "The store is at its version");
                domain::require_recognition(s.writer, want.version);
                const auto g = gates(s.writer);
                require(g.routed && g.rate_sync && g.carriers && !g.v26 && !g.v27,
                        QString("The gates at version %1").arg(want.version));
                in_session(s.writer, [&want](const auto &session) {
                    const auto *own = sd::CatalogWriterAccess::verified_release(session);
                    require(own && own->version == want.version && own->id == want.id &&
                                own->step_sha256_hex == want.step_sha256_hex,
                            "The matching identity alone");
                });
                s3::shutdown_writer(s.writer);
            }
        });
    }
#endif
};

QTEST_GUILESS_MAIN(Access001aStorageTests)
#include "storage_tests.moc"
