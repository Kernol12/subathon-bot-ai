// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #738: the populated stores of reader_stores.hpp on the domain list (K23 of
// sqlite-successor-catalog-v1.md). No program has made a populated store of format 2 from one of
// format 1, so version 1 is written here by SQL alone: the frozen objects, the header and history
// of release 1 and every business row of the stopped v21 store. Version 2 adds the literal step of
// format2/domain.hpp, and only the real guarded advance makes version 3. The routing suite, the
// reader controls of acct_012 and the head writers of storage_003 use them.
#include "../storage_035/format2/domain_checks.hpp"
#include "reader_stores.hpp"

namespace {
namespace domain = storage_035_domain;

// Runs one statement of the fixture and returns its rows.
SqlRows fetch(QSqlQuery &q, const QString &sql) {
    require(q.exec(sql), "Fixture statement: " + sql.left(200) + ": " + q.lastError().text());
    SqlRows rows;
    while (q.next()) {
        rows.append(SqlRow{});
        for (int i = 0; i < q.record().count(); ++i)
            rows.back().append(q.value(i));
    }
    return rows;
}
QStringList names(QSqlQuery &q, const QString &sql) {
    QStringList out;
    for (const auto &row : fetch(q, sql))
        out << row[0].toString();
    return out;
}
// The tables of an open database with the rows of the application, and the columns of one.
QStringList tables(QSqlQuery &q, const QString &db) {
    return names(q, "SELECT name FROM " + db +
                        ".sqlite_schema WHERE type='table' AND name NOT IN ('subathon_catalog',"
                        "'subathon_migration_history') ORDER BY name");
}
QStringList columns(QSqlQuery &q, const QString &db, const QString &table) {
    return names(q, QString("SELECT name FROM pragma_table_info('%1','%2')").arg(table, db));
}

// What version 1 adds to the columns of v21, with the values that v23 gave to earlier rows
// (v23_executor/step_data.cpp). No other table has a new column.
const QStringList plan_columns{"valuation_format", "exact_format_ref", "exact_document",
                               "exact_snapshot_ref"},
    plan_values{"0", "NULL", "NULL", "NULL"};
QStringList added_columns(QSqlQuery &q, const QString &table) {
    auto added = columns(q, "main", table);
    for (const auto &column : columns(q, "donor", table))
        require(added.removeOne(column), table + " keeps the column " + column);
    require(added == (table == "subathon_plan_revisions" && !added.isEmpty() ? plan_columns
                                                                             : QStringList{}),
            table + " has only the known new columns");
    return added;
}

// The stopped `file` holds every row of the stopped `donor` with the same rowid, storage classes
// and bytes, and none besides. Neither file changes.
void expect_rows_kept(const s3::DisposableFile &file, const s3::DisposableFile &donor) {
    const auto before = std::pair{file.seal(), donor.seal()};
    detached(file.path(), [&](QSqlQuery &q) {
        fetch(q, QString("ATTACH '%1' AS donor").arg(donor.path()));
        auto earlier = tables(q, "donor");
        require(earlier.size() > 50, "The donor has the tables of the application");
        for (const auto &table : tables(q, "main")) {
            if (!earlier.removeOne(table)) {
                require(fetch(q, "SELECT 1 FROM main." + table + " LIMIT 1").isEmpty(),
                        table + " is new and empty");
                continue;
            }
            const auto added = added_columns(q, table);
            const auto read = [&](const QString &db, const QStringList &rest) {
                QString cells = "SELECT rowid";
                for (const auto &cell : columns(q, "donor", table) + rest)
                    cells += QString(",typeof(%1),CAST(%1 AS BLOB)").arg(cell);
                return cells + " FROM " + db + '.' + table;
            };
            const auto now = read("main", added),
                       then = read("donor", added.isEmpty() ? added : plan_values);
            require(fetch(q, now + " EXCEPT " + then).isEmpty() &&
                        fetch(q, then + " EXCEPT " + now).isEmpty(),
                    table + " keeps every row, type and byte");
        }
        require(earlier.isEmpty(), "Every table of the donor is still there");
    });
    require(std::pair{file.seal(), donor.seal()} == before, "The comparison changes no file");
}

// Version 1 with the rows of `donor`, or without one the four seeds of a new store. The donor's
// allocators and first rate revision take the place of the seeds.
Owned release_store(const s3::DisposableFile *donor) {
    static const auto reference = domain::frozen();
    const auto before = donor ? donor->seal() : QByteArray{};
    auto out = std::make_unique<s3::DisposableFile>();
    detached(out->path(), [&](QSqlQuery &q) {
        const auto create = [&](const QByteArray &type) {
            for (const auto &o : reference.objects)
                if (o[0].bytes == type && o[3].type == 't')
                    fetch(q, o[3].bytes);
        };
        fetch(q, "PRAGMA journal_mode=WAL");
        if (donor)
            fetch(q, QString("ATTACH '%1' AS donor").arg(donor->path()));
        fetch(q, "BEGIN");
        create("table");
        create("index");
        fetch(q, "INSERT INTO main.subathon_catalog VALUES (1,2,'subathon.sqlite-store')");
        const auto release = frozen_v38::release_history().front();
        fetch(q, QString("INSERT INTO main.subathon_migration_history VALUES (1,'%1',X'%2')")
                     .arg(release[1].toString(), release[2].toByteArray().toHex()));
        if (!donor)
            for (const auto &seed : frozen_v38::release_statements(reference.objects).sliced(191))
                fetch(q, seed);
        for (const auto &table : donor ? tables(q, "donor") : QStringList{}) {
            const auto added = added_columns(q, table);
            const auto kept = "rowid," + columns(q, "donor", table).join(',');
            const auto with = [](const QStringList &rest) {
                return rest.isEmpty() ? QString() : ',' + rest.join(',');
            };
            fetch(q, "INSERT INTO main." + table + '(' + kept + with(added) + ") SELECT " + kept +
                         with(added.isEmpty() ? added : plan_values) + " FROM donor." + table);
        }
        create("trigger");
        fetch(q, "COMMIT");
        require(fetch(q, "PRAGMA main.integrity_check") == SqlRows{{"ok"}} &&
                    fetch(q, "PRAGMA main.foreign_key_check").isEmpty(),
                "Version 1 is sound and every reference holds");
    });
    if (donor) {
        require(donor->seal() == before, "The donor keeps its bytes");
        expect_rows_kept(*out, *donor);
    }
    return out;
}

// `file` is exactly version `head` of the domain list: the history, the whole schema, and a real
// writer that governs it as an exact release. The writer opens a copy.
void expect_domain_head(const s3::DisposableFile &file, int head) {
    s3::expect_rows(s3::read_stopped(file, s3::select_history, 4), domain::history(head),
                    "The exact history of the domain list");
    require(s3::read_stopped(file, domain::schema, 500) == domain::whole_schema(head),
            "The whole schema of the version");
    const auto copy = copy_of(file);
    detached(copy->path(), [](QSqlQuery &q) {
        require(fetch(q, "PRAGMA main.journal_mode") == SqlRows{{"wal"}}, "The store keeps WAL");
    });
    SqliteWriter writer;
    require(writer.open(copy->path(), s3::setup_profile) == StorageError::none,
            "Open one version of the domain list");
    in_unit(writer, [](const auto &s) {
        require(sd::CatalogWriterAccess::governing(s) &&
                    sd::CatalogWriterAccess::verified_release(s),
                "The version governs and is an exact release");
    });
    require(storage_035_fixture::head(writer) == head, "The writer has this head and refuses DDL");
    s3::shutdown_writer(writer);
}

// Version 2 with the rows of the stopped version 1.
Owned second_store(const s3::DisposableFile &first) {
    auto out = copy_of(first);
    session_016_v26::apply_step(*out, domain::sql_2, 2, domain::id_2, domain::digest_2);
    expect_rows_kept(*out, first);
    return out;
}

// The real guarded advance of the stopped `file` to version 3, with its report.
MigrationResult advance_domain(const s3::DisposableFile &file) {
    const auto before = copy_of(file);
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
            "Open the store for the advance");
    auto report = storage_035_fixture::advance(writer);
    s3::shutdown_writer(writer);
    expect_rows_kept(file, *before);
    expect_domain_head(file, 3);
    return report;
}

// The stores of one family under the names of format 1, for ReaderStores::derived: S22, S23 and
// S24 hold the versions 1, 2 and 3, and D, U and I are refused at the open for their old reasons.
[[maybe_unused]] Stores derive_domain(Owned p) {
    Stores out;
    out[st::S22] = release_store(p.get());
    expect_domain_head(*out[st::S22], 1);
    out[st::S23] = second_store(*out[st::S22]);
    expect_domain_head(*out[st::S23], 2);
    out[st::S24] = copy_of(*out[st::S23]);
    s3::expect_current(advance_domain(*out[st::S24]), 3, 1);
    out[st::D] = copy_of(*out[st::S22]); // catalog_mismatch
    alter(*out[st::D], forged_step1);
    out[st::U] = copy_of(*out[st::S24]); // unsupported_version
    alter(*out[st::U],
          "INSERT INTO subathon_migration_history VALUES(4,'unknown-future-head',zeroblob(32))");
    out[st::I] = copy_of(*out[st::S22]); // schema_mismatch: one family table's DDL
    alter(*out[st::I], "ALTER TABLE subathon_milestone_groups ADD COLUMN drift INTEGER", false);
    return out;
}
} // namespace
