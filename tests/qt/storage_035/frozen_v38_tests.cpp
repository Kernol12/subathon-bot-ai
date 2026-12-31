// SPDX-License-Identifier: GPL-3.0-or-later
// #738 rows F1-F7: a fresh v38 store equals its stored reference, what the production entry wrote
// at the merged v38 revision before any installation or business write. F1 and F2 show that
// equality on the tested driver only; F3-F7 change one place of an in-memory copy and show that
// its own comparison names it. The expected data are the file and the independent test literals,
// never the shipped list.
#include "../access_001a/v27_entry.hpp"
#include "../acct_012/v26_entry.hpp"
#include "../api_882/v28_entry.hpp"
#include "../storage_035/v38_entry.hpp"
#include "frozen_v38_compare.hpp"
#include "successor_support.hpp"

#include <QScopeGuard>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringDecoder>
#include <QUuid>

namespace {
using namespace storage_035_fixture;
using namespace frozen_v38;
namespace v37 = timer_adjustments_v37;
namespace v38 = scene_publications_v38;

QByteArray sha256_hex(const QByteArray &bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}

// One column by typeof, value and CAST AS BLOB.
Cell cell(const QString &type, const QVariant &value, const QByteArray &bytes) {
    if (type == "null" && value.isNull())
        return {};
    require(!value.isNull(), "Only SQL NULL reads as null");
    if (type == "text") {
        QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
        const QString text = utf8(bytes);
        require(!utf8.hasError() && text.toUtf8() == bytes && !bytes.contains('\0') &&
                    value.toString() == text,
                "Exact UTF-8 TEXT without NUL");
    } else {
        require((type == "integer" && QByteArray::number(value.toLongLong()) == bytes) ||
                    (type == "blob" && value.toByteArray() == bytes),
                "Exact INTEGER or BLOB, no other type: " + type);
    }
    return {type.at(0).toLatin1(), bytes};
}

// Everything in a stopped store, in one read transaction of a separate read-only connection.
Contents observe(const QString &path) {
    const auto connection = QUuid::createUuid().toString();
    const auto remove = qScopeGuard([&] { QSqlDatabase::removeDatabase(connection); });
    auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
    db.setConnectOptions("QSQLITE_OPEN_READONLY");
    db.setDatabaseName(path);
    require(db.open() && db.transaction(), "Open one read transaction on the stopped store");
    const auto read = [&db](const QStringList &columns, const QString &from) {
        QStringList fields;
        for (const auto &c : columns)
            fields << QString("typeof(%1),%1,CAST(%1 AS BLOB)").arg(c);
        QSqlQuery query(db);
        query.setForwardOnly(true);
        require(query.exec("SELECT " + fields.join(',') + " FROM " + from),
                from + ": " + query.lastError().text());
        Rows rows;
        while (query.next()) {
            auto &row = rows.emplace_back();
            for (int i = 0; i < 3 * columns.size(); i += 3)
                row.push_back(cell(query.value(i).toString(), query.value(i + 1),
                                   query.value(i + 2).toByteArray()));
        }
        require(query.lastError().type() == QSqlError::NoError, "Read every row of " + from);
        return rows;
    };
    const auto quoted = [](QString name, QChar mark) {
        return mark + name.replace(mark, QString(2, mark)) + mark;
    };
    require(read({"encoding"}, "pragma_encoding()") == Rows{{{'t', "UTF-8"}}} &&
                read({"integrity_check"}, "pragma_integrity_check()") == Rows{{{'t', "ok"}}} &&
                read({"parent"}, "pragma_foreign_key_check()").empty(),
            "UTF-8, integrity_check is one ok and foreign_key_check is empty");
    Contents out;
    out.objects = read({"type", "name", "tbl_name", "sql"}, "main.sqlite_schema");
    std::ranges::sort(out.objects);
    for (const auto &object : out.objects) {
        if (object[0].bytes != "table")
            continue;
        const auto name = QString::fromUtf8(object[1].bytes);
        QStringList columns;
        for (const auto &c : read({"name", "hidden"}, "pragma_table_xinfo(" + quoted(name, '\'') +
                                                          ",'main') ORDER BY cid")) {
            require(c[1] == Cell{'i', "0"}, "No hidden column in " + name);
            columns << quoted(QString::fromUtf8(c[0].bytes), '"');
        }
        (name == "subathon_catalog"             ? out.header
         : name == "subathon_migration_history" ? out.history
                                                : out.tables[object[1].bytes]) =
            read(columns, "main." + quoted(name, '"') + " ORDER BY " + columns[0]);
    }
    return out;
}

// The production entry; at 38 it only verifies and leaves the writer open.
void advance_to_38(SqliteWriter &writer, const QString &path, qsizetype applied) {
    require(writer.open(path, s3::setup_profile) == StorageError::none, "Open the store");
    s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                           return sd::enqueue_fresh_store(writer, {}, std::move(done));
                       }),
                       38, applied);
}
Contents create(const QString &path) {
    SqliteWriter writer;
    advance_to_38(writer, path, 38);
    require(writer.enqueue({{"PRAGMA foreign_keys", {}}}, [](auto) {}) == StorageError::not_open,
            "The commit closed the writer");
    return observe(path);
}

// The file against the independent literals: step 38 framed here (migration-catalog-v1.md) from
// its four test SQL literals and the 408 stored objects, history38() and the four seeds.
void require_literals(const Contents &file) {
    std::map<QByteArray, int> kinds;
    QByteArray payload;
    const auto frame = [&payload](const QByteArray &bytes) {
        payload += QByteArray::number(bytes.size()) + ':' + bytes;
    };
    for (const auto &field :
         {QByteArray("migration-catalog-v1"), QByteArray("38"), literal(v38::id), QByteArray("4")})
        frame(field);
    for (const auto statement : v38::statements)
        frame(literal(statement));
    frame("408");
    for (const auto &object : file.objects) {
        const bool sql = object[3].type == 't';
        ++kinds[object[0].bytes + (sql ? " with sql" : " without")];
        for (int i = 0; i < 3; ++i)
            frame(object[i].bytes);
        frame(sql ? "1" : "0");
        if (sql)
            frame(object[3].bytes);
    }
    require(kinds == std::map<QByteArray, int>{{"table with sql", 151},
                                               {"index with sql", 31},
                                               {"index without", 215},
                                               {"trigger with sql", 11}},
            "151 tables, 31 explicit and 215 automatic indexes and 11 triggers");
    require(sha256_hex(payload) == literal(v38::digest), "Step 38 hashes to its digest");

    Contents want;
    want.header = {{{'i', "1"}, {'i', "1"}, {'t', "subathon.sqlite-store"}}};
    QByteArray digests;
    for (const auto &r : v38::history38()) {
        require(want.history.size() != 37 || sha256_hex(digests) == literal(v37::prefix),
                "The prefix of v37");
        digests += r[2].toByteArray();
        want.history.push_back({{'i', QByteArray::number(r[0].toLongLong())},
                                {'t', r[1].toString().toUtf8()},
                                {'b', r[2].toByteArray()}});
    }
    require(sha256_hex(digests) == literal(v38::prefix), "The prefix of v38");
    const auto root = "RSV1" + QByteArray::fromHex("00000001") + 'E' + QByteArray(18, '\0');
    want.tables["subathon_receipt_allocator"] = {{{'i', "1"}, {}}};
    want.tables["subathon_contribution_allocator"] = {{{'i', "1"}, {}}};
    want.tables["subathon_rate_head"] = {{{'b', "H"}, {'b', "E"}}};
    want.tables["subathon_rate_revisions"] = {
        {{'b', "E"}, {}, {'b', "subathon.internal.valuation-snapshot.v1"}, {'b', root}}};
    const auto differences = compare_catalog(file, want) + compare_seeds(file, want);
    require(differences.isEmpty(), "The file and the literals: " + differences.join('\n'));
}
} // namespace

class FrozenV38Tests final : public QObject {
    Q_OBJECT

    Contents file_;

    QStringList differences(const Contents &store) const {
        return compare_objects(store, file_) + compare_seeds(store, file_) +
               compare_catalog(store, file_);
    }
    void require_equal(const Contents &store) const {
        require(differences(store).isEmpty(), "Differences:\n" + differences(store).join('\n'));
    }

    // One control. `set(copy, true)` edits one place of a copy of a clean store that equals the
    // file, and `set(copy, false)` restores that place, which gives the clean input back. The
    // comparison that owns the place names it, and nothing else is reported.
    template <class Compare, class Set>
    void control(Compare owner, const QString &report, Set set) const {
        const s3::DisposableFile store;
        const auto clean = create(store.path());
        require_equal(clean);
        auto changed = clean;
        set(changed, true);
        auto restored = changed;
        set(restored, false);
        require(changed != clean && restored == clean, "Exactly the intended edit");
        const auto found = owner(changed, file_);
        require(found == QStringList{report} && differences(changed) == found,
                "Expected: " + report + "\nFound: " + differences(changed).join('\n'));
        qInfo().noquote() << report;
    }
    static Rows::iterator find(Contents &store, const QByteArray &name) {
        const auto at =
            std::ranges::find_if(store.objects, [&](const Row &o) { return o[1].bytes == name; });
        require(at != store.objects.end(), "Find the object to edit");
        return at;
    }

  private slots:
    void initTestCase() {
        row([this] {
            file_ = read_reference(QFINDTESTDATA("../fixtures/frozen_v38.jsonl"), text(v38::digest),
                                   text(v38::prefix));
            require_literals(file_);
        });
    }

    void f1_fresh_store() {
        row([this] {
            const s3::DisposableFile store;
            require_equal(create(store.path()));
        });
    }

    void f2_reopened_store() {
        row([this] {
            const s3::DisposableFile store;
            require_equal(create(store.path()));
            SqliteWriter writer;
            advance_to_38(writer, store.path(), 0);
            s3::shutdown_writer(writer);
            require_equal(observe(store.path()));
        });
    }

    void f3_space_in_table_sql() {
        row([this] {
            const auto at = literal(v38::statements[0]).lastIndexOf("FOREIGN KEY(") + 7;
            control(compare_objects,
                    QString("table subathon_scene_publications: sql differs at byte %1: found "
                            "\"\\tKEY(install\", expected \" KEY(install\"")
                        .arg(at),
                    [&](Contents &store, bool edit) {
                        (*find(store, "subathon_scene_publications"))[3].bytes[at] =
                            edit ? '\t' : ' ';
                    });
        });
    }

    void f4_missing_automatic_index() {
        row([this] {
            const QByteArray name = "sqlite_autoindex_subathon_scene_publications_1";
            control(
                compare_objects,
                "index sqlite_autoindex_subathon_scene_publications_1 (sql NULL) is missing",
                [&](Contents &store, bool edit) {
                    if (edit) {
                        store.objects.erase(find(store, name));
                        return;
                    }
                    store.objects.push_back(
                        {{'t', "index"}, {'t', name}, {'t', "subathon_scene_publications"}, {}});
                    std::ranges::sort(store.objects);
                });
        });
    }

    void f5_abort_text() {
        row([this] {
            const auto at = literal(v38::statements[2]).indexOf("delete');");
            control(compare_objects,
                    QString("trigger subathon_scene_publications_no_delete: sql differs at byte "
                            "%1: found \"remove'); EN\", expected \"delete'); EN\"")
                        .arg(at),
                    [&](Contents &store, bool edit) {
                        (*find(store, "subathon_scene_publications_no_delete"))[3].bytes.replace(
                            at, 6, edit ? "remove" : "delete");
                    });
        });
    }

    void f6_rate_head_seed() {
        row([this] {
            control(compare_seeds,
                    "seed subathon_rate_head row 1 column 2: found b 46, expected b 45",
                    [](Contents &store, bool edit) {
                        store.tables.at("subathon_rate_head").at(0).at(1).bytes = edit ? "F" : "E";
                    });
        });
    }

    void f7_history_digest() {
        row([this] {
            const auto sealed = text(v37::digest); // ends in c, and in d with its last bit flipped
            control(compare_catalog,
                    "history version 37 column 3 content_sha256: found b " + sealed.chopped(1) +
                        "d, expected b " + sealed,
                    [](Contents &store, bool) {
                        auto &digest = store.history.at(36).at(2).bytes;
                        digest[31] = static_cast<char>(digest[31] ^ 1);
                        require(digest.size() == 32 && store.history.size() == 38 &&
                                    store.history[37][0] == Cell{'i', "38"},
                                "The digest keeps its length and the head stays 38");
                    });
        });
    }
};

// suite_tests.cpp's main runs this class before HistoryDayTests.
int run_frozen_v38_tests(int argc, char **argv) {
    FrozenV38Tests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "frozen_v38_tests.moc"
