// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #738: raw stores of catalog format 2 and their exact contents, for both executables of
// storage-035-format. A store is written by SQL alone, without the code under test.
#include "../successor_support.hpp"
#include "format2_literals.hpp"

#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QUuid>
#include <map>
#include <optional>

#ifdef SUBATHON_COPY_CASES
#include "../../support/credential_key_fixture.hpp"
#include "program/unfinished_copy.hpp"

#include <QDir>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

// The only caller of the private step in this program, as in api_009a/restore_tests.cpp.
namespace subathon::server::program::testing {
class UnfinishedCopyFixture {
  public:
    using End = UnfinishedCopy::End;
    using Setup = UnfinishedCopy::Setup;
    static UnfinishedCopy::Outcome run(const QString &db, int from, const Setup &setup) {
        return UnfinishedCopy::run(db, from, setup);
    }
};
} // namespace subathon::server::program::testing
#endif

namespace storage_035_format2 {
using namespace storage_035_fixture;

// Runs statements on a separate Qt SQL connection. A row is its values, each as text.
class Raw final {
  public:
    explicit Raw(const QString &path) : name_(QUuid::createUuid().toString()) {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name_);
        db.setDatabaseName(path);
        require(db.open(), "Open a raw connection on the disposable store");
    }
    ~Raw() {
        QSqlDatabase::database(name_, false).close();
        QSqlDatabase::removeDatabase(name_);
    }
    Raw(const Raw &) = delete;
    Raw &operator=(const Raw &) = delete;
    QList<QStringList> run(const QString &sql) {
        QSqlQuery query(QSqlDatabase::database(name_, false));
        require(query.exec(sql), sql + ": " + query.lastError().text());
        QList<QStringList> rows;
        while (query.next()) {
            rows.append(QStringList{});
            for (int i = 0; i < query.record().count(); ++i)
                rows.back().append(query.value(i).toString());
        }
        return rows;
    }
    void append(int version, const QString &id, const QByteArray &digest) {
        run("INSERT INTO main.subathon_migration_history(version,migration_id,content_sha256) "
            "VALUES (" +
            QString::number(version) + ',' + quoted(id) + ",X'" + digest.toHex() + "')");
    }
    // One genuine step: its statements, then its history row.
    void apply(int version) {
        const auto &step = steps[version - 1];
        for (const auto sql : step.statements)
            run(text(sql));
        append(version, text(step.id), QByteArray::fromHex(literal(step.step_sha256_hex)));
    }
    static QString quoted(QString value) { return '\'' + value.replace("'", "''") + '\''; }

  private:
    QString name_;
};

// Every table's rows as quote() spells them, which shows each type and every byte, the schema in
// the catalog's order, the persistent settings and the schema cookie.
using Image = std::map<QString, QStringList>;
inline Image image(const QString &path) {
    Raw raw(path);
    const auto read = [&raw](const QStringList &columns, const QString &from) {
        QStringList rows;
        for (const auto &row :
             raw.run("SELECT quote(" + columns.join("),quote(") + ") FROM " + from))
            rows << row.join(',');
        return rows;
    };
    Image out{{"schema",
               read({"type", "name", "tbl_name", "sql"}, "main.sqlite_schema ORDER BY type,name")},
              {"cookie", raw.run("PRAGMA main.schema_version").value(0)}};
    for (const char *setting :
         {"user_version", "application_id", "journal_mode", "page_size", "auto_vacuum", "encoding"})
        out["settings"] += raw.run(QString("PRAGMA main.") + setting).value(0);
    for (const auto &table : raw.run("SELECT name FROM main.sqlite_schema WHERE type='table'")) {
        QStringList columns;
        for (const auto &column : raw.run("SELECT name FROM pragma_table_info('" + table[0] + "')"))
            columns << column[0];
        out["table " + table[0]] = read(columns, "main." + table[0] + " ORDER BY rowid");
    }
    return out;
}

// What a format-2 store holds after `head` genuine steps, from the literals alone.
inline Image expected_image(int head, const Image &settings, const QStringList &a_rows = {}) {
    Image out{{"settings", settings.at("settings")},
              {"table subathon_catalog", {"1,2,'subathon.sqlite-store'"}},
              {"table fixture_clock", {"1,3600000,120000"}},
              {"table fixture_evidence", {"1,X'410042'"}}};
    if (head >= 2)
        out["table fixture_successor_a"] = a_rows;
    if (head >= 3)
        out["table fixture_successor_b"] = {};
    for (const auto &o : steps[head - 1].projection)
        out["schema"] << QStringList{Raw::quoted(text(o.type)), Raw::quoted(text(o.name)),
                                     Raw::quoted(text(o.table_name)),
                                     o.sql ? Raw::quoted(text(*o.sql)) : QString("NULL")}
                             .join(',');
    for (int i = 0; i < head; ++i)
        out["table subathon_migration_history"]
            << QString::number(i + 1) + ',' + Raw::quoted(text(steps[i].id)) + ",X'" +
                   text(steps[i].step_sha256_hex).toUpper() + '\'';
    return out;
}
// Everything but the cookie, which each statement of a step moves.
inline void require_image(const QString &path, int head, const QStringList &a_rows = {}) {
    auto actual = image(path);
    actual.erase("cookie");
    require(actual.at("settings") == QStringList{"0", "0", "wal", "4096", "0", "UTF-8"},
            "The persistent settings of the store");
    require(actual == expected_image(head, actual, a_rows),
            QString("The store holds exactly the format-2 contents of version %1").arg(head));
}

// A disposable format-2 store. `seed` leaves a stopped file whose WAL is checkpointed, after its
// exact contents and types were read back.
struct Store {
    s3::DisposableFile file;
    SqliteWriter writer;
    QString path() const { return file.path(); }
    void seed(int head, const QStringList &a_rows = {}) {
        {
            Raw raw(path());
            raw.run("PRAGMA journal_mode=WAL");
            raw.run(text(header_ddl));
            raw.run(text(history_ddl));
            raw.run("INSERT INTO subathon_catalog VALUES (1,2,'subathon.sqlite-store')");
            for (int version = 1; version <= head; ++version) {
                raw.apply(version);
                if (version == 1) {
                    raw.run("INSERT INTO fixture_clock VALUES (1,3600000,120000)");
                    raw.run("INSERT INTO fixture_evidence VALUES (1,X'410042')");
                }
            }
            for (const auto &row : a_rows)
                raw.run("INSERT INTO fixture_successor_a VALUES (" + row + ')');
        }
        require_image(path(), head, a_rows);
        (void)file.seal();
    }
    void open() {
        require(writer.open(path(), s3::setup_profile) == StorageError::none, "Open the store");
    }
};

// The probe sequence as (checkpoint, version, statement).
using Probe = std::tuple<MigrationCheckpoint, qint32, qsizetype>;
using At = MigrationCheckpoint;
using Log = std::shared_ptr<QList<Probe>>;
inline sd::V23Cancellation recording(const Log &log, std::optional<At> veto = {}) {
    return [log, veto](const MigrationProgress &p) {
        log->append({p.checkpoint, p.version, p.statement});
        return p.checkpoint == veto;
    };
}
inline const QList<Probe> only_begin{{At::before_begin, 0, 0}};

// The production fresh entry on `writer`, with its probe log.
inline MigrationResult fresh(SqliteWriter &writer, const Log &log) {
    const auto calls = std::make_shared<int>(0);
    auto result = s3::collect_migration<MigrationResult>([&](auto done) {
        return sd::enqueue_fresh_store(writer, recording(log), [calls, done](MigrationResult r) {
            ++*calls;
            done(std::move(r));
        });
    });
    QCoreApplication::processEvents();
    require(*calls == 1, "Exactly one completion");
    return result;
}

inline const WriteBatch probe_batch{{"PRAGMA foreign_keys", {}}};
inline void require_closed_unstopped(SqliteWriter &writer) {
    require(writer.enqueue(probe_batch, [](auto) {}) == StorageError::not_open,
            "The writer is closed without stopping");
}
} // namespace storage_035_format2
