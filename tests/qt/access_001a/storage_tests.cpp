// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001a (#1387, Part 1 under advisor 1387.1): the v27 migration rows A1-A8 of
// docs/contracts/identity-storage-v1.md §9 on real SQL. Expected values come from the contract
// (§3 DDL, §5 identity, §6 gates, §7 paths), never from a run. Stores: the production fresh-store
// entry on an empty file. SQL text, names and version tokens are compared as whole tokens; each
// compared token has near-miss probes, one assertion each. Two programs share the rows (#738): A2,
// A4 and A5 run on the shipped release 1, and A3, A7 and A8 on the three versions of the domain
// list. A1 and A6 pinned heads of format 1 and left with its list.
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

// The exact-head gates of §6 on one owner-thread session.
struct Gates {
    bool routed = false, rate_sync = false, carriers = false;
};
[[maybe_unused]] Gates gates(SqliteWriter &writer) {
    Gates g;
    in_session(writer, [&g](const auto &s) {
        g.routed = sd::routed_successor(s);
        g.rate_sync = sd::rate_sync_relation(s);
        g.carriers = subathon::server::sqlite_row_values::settlement_carriers(s);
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

  private slots:
#ifndef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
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
                            QList<QStringList>{
                                { "t:table",
                                  "t:" + name,
                                  lit(v27::statements[i]) }},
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
            s.open();
            require(head(s.writer) == 3, "The reopened store is at version 3 and refuses DDL");
            s3::shutdown_writer(s.writer);
            const auto after = only_v27(catalog(s.path()));
            s3::expect_current(fresh(f), 3, 3);
            require(after == before && after == only_v27(catalog(f.path())) &&
                        after.size() == v27::objects,
                    "The 11 v27 objects equal the earlier and the fresh store's");
        });
    }
#elif !defined(SUBATHON_SUCCESSOR_FIXTURE_CATALOG)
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

#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    // A7: the RULES-007 host starts only on the last version of the list: an authentic version 1 is
    // unsupported_version, the fresh version 3 starts (W3).
    void a7_rule_chain_host_head() {
        row([] {
            Store first, s;
            domain::build(first.file, 1);
            first.open();
            require(head(first.writer) == 1, "The store is at version 1 and refuses DDL");
            s3::shutdown_writer(first.writer);
            domain::require_release(first.path(), 1, false);
            s3::expect_current(fresh(s), 3, 3);
            s.open();
            require(head(s.writer) == 3, "The fresh store is at version 3 and refuses DDL");
            s3::shutdown_writer(s.writer);
            domain::require_version(s.path(), 3);
        });
    }

    // A8: recognition at each version within the unchanged caps. Each version is its own release
    // identity, and the gates of §6 are open there.
    void a8_recognition_charge() {
        row([] {
            domain::require_seals(domain::sealed, domain::fresh);
            for (const auto &want :
                 {sd::release_v1_identity, sd::SuccessorIdentity{2, domain::id_2, domain::digest_2},
                  sd::SuccessorIdentity {
                      3,
                      domain::id_3,
                      domain::digest_3
                  }}) {
                Store s;
                if (want.version == 3)
                    (void)fresh(s);
                else
                    domain::build(s.file, want.version);
                s.open();
                require(head(s.writer) == want.version, "The store is at its version");
                domain::require_recognition(s.writer, want.version);
                const auto g = gates(s.writer);
                require(g.routed && g.rate_sync && g.carriers,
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
