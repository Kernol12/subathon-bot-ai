// SPDX-License-Identifier: GPL-3.0-or-later
// #738 rows F1-F7: a fresh store of release 1 equals its stored reference: what the production
// entry wrote at the merged v38 revision before any installation or business write, under the
// header and the one history row of catalog format 2. Each row makes its store before it reads the
// file. F1 and F2 show that equality on the tested driver only; F3-F7 change one place of an
// in-memory copy and show that its own comparison names it. The expected data are the file and the
// independent test literals, never the shipped list.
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

// The production entry; at release 1 it only verifies and leaves the writer open.
void to_release_1(SqliteWriter &writer, const QString &path, qsizetype applied) {
    require(writer.open(path, s3::setup_profile) == StorageError::none, "Open the store");
    s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                           return sd::enqueue_fresh_store(writer, {}, std::move(done));
                       }),
                       1, applied);
}
Contents create(const QString &path) {
    SqliteWriter writer;
    to_release_1(writer, path, 1);
    require(writer.enqueue({{"PRAGMA foreign_keys", {}}}, [](auto) {}) == StorageError::not_open,
            "The commit closed the writer");
    return observe(path);
}

// The file against the independent literals: the release step framed here (migration-catalog-v1.md)
// from its 195 statements and the 408 stored objects, its history row and the four seeds. It
// returns the 38 history rows of format 1 from history38(), checked against their prefixes.
Rows require_literals(const Contents &file) {
    std::map<QByteArray, int> kinds;
    QByteArray payload;
    const auto frame = [&payload](const QByteArray &bytes) {
        payload += QByteArray::number(bytes.size()) + ':' + bytes;
    };
    for (const auto &field : {QByteArray("migration-catalog-v1"), QByteArray("1"),
                              literal(release_id), QByteArray("195")})
        frame(field);
    for (const auto &statement : release_statements(file.objects))
        frame(statement.toUtf8());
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
    const auto raw = QByteArray::fromHex(literal(release_digest));
    require(sha256_hex(payload) == literal(release_digest) &&
                sha256_hex(raw) == literal(release_prefix),
            "The step hashes to its digest and prefix");

    Contents want;
    want.header = {{{'i', "1"}, {'i', "2"}, {'t', "subathon.sqlite-store"}}};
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
    const auto old =
        std::exchange(want.history, {{{'i', "1"}, {'t', literal(release_id)}, {'b', raw}}});
    const auto root = "RSV1" + QByteArray::fromHex("00000001") + 'E' + QByteArray(18, '\0');
    want.tables["subathon_receipt_allocator"] = {{{'i', "1"}, {}}};
    want.tables["subathon_contribution_allocator"] = {{{'i', "1"}, {}}};
    want.tables["subathon_rate_head"] = {{{'b', "H"}, {'b', "E"}}};
    want.tables["subathon_rate_revisions"] = {
        {{'b', "E"}, {}, {'b', "subathon.internal.valuation-snapshot.v1"}, {'b', root}}};
    const auto differences = compare_catalog(file, want) + compare_seeds(file, want);
    require(differences.isEmpty(), "The file and the literals: " + differences.join('\n'));
    return old;
}
} // namespace

class FrozenV38Tests final : public QObject {
    Q_OBJECT

    mutable Contents file_;
    mutable Rows old_;

    QStringList differences(const Contents &store) const {
        if (old_.empty()) {
            file_ = read_reference(QFINDTESTDATA("../fixtures/frozen_v38.jsonl"), text(v38::digest),
                                   text(v38::prefix));
            old_ = require_literals(file_);
        }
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
            to_release_1(writer, store.path(), 0);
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
            const auto report = [](int version, const QString &sealed, const QString &flipped) {
                return QString(
                           "history version %1 column 3 content_sha256: found b %2, expected b %3")
                    .arg(QString::number(version), sealed.chopped(1) + flipped, sealed);
            };
            const auto flip = [](Rows &history, std::size_t at) { // The last bit of one digest.
                auto &digest = history.at(at).at(2).bytes;
                digest[31] = static_cast<char>(digest[31] ^ 1);
                require(digest.size() == 32, "The digest keeps its length");
            };
            control(compare_catalog, report(1, text(release_digest), "6"),
                    [&](Contents &store, bool) { flip(store.history, 0); });
            // The same comparison names a row before the last of the 38 of format 1.
            Contents old, changed;
            old.history = changed.history = old_;
            flip(changed.history, 36);
            require(changed.history.size() == 38 && changed.history[37][0] == Cell{'i', "38"} &&
                        compare_catalog(changed, old) ==
                            QStringList{report(37, text(v37::digest), "d")},
                    "Exactly version 37 is named, and the head stays 38");
        });
    }
};

// suite_tests.cpp's main runs this class before HistoryDayTests.
int run_frozen_v38_tests(int argc, char **argv) {
    FrozenV38Tests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "frozen_v38_tests.moc"
