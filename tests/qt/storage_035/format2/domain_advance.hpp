// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #738: the versions 1 and 2 of the domain list (K23 of sqlite-successor-catalog-v1.md) as stopped
// stores, made by SQL alone from the frozen reference and the literals of domain.hpp, and the real
// advance of such a store to version 3. The upgrade rows of access_001a, access_001b, api_882,
// api_009a, api_009a_4a and scene_drafts_1262 use them.
#include "../../session_016/v26_entry.hpp"
#include "../successor_support.hpp"
#include "domain_checks.hpp"

namespace storage_035_domain {
namespace s3 = storage_003_fixture;
namespace s35 = storage_035_fixture;
using account_sessions_fixture::Observer;
using Tables = std::map<QByteArray, frozen_v38::Rows>;

// What one open reads at the versions 1 to 3 {attempts, SQL bytes, rows, cells, value bytes}, each
// field within its unchanged cap.
inline void require_recognition(const SqliteWriter &writer, int head) {
    using Charge = std::array<qsizetype, 5>;
    constexpr Charge caps{12, 1322, 634, 7334, 693'858}, first{6, 661, 412, 4912, 470'676},
        second{6, 661, 415, 4943, 471'439}, third{6, 661, 430, 5118, 477'506};
    const Charge charge = s35::Fixture::recognition_charge(writer);
    require(charge == (head == 1   ? first
                       : head == 2 ? second
                                   : third),
            QString("The exact recognition charge of version %1").arg(head));
    for (std::size_t i = 0; i < caps.size(); ++i)
        require(charge[i] <= caps[i], QString("Recognition field %1 within its cap").arg(i));
}

// The linked list has these seals, computed afresh and in the compilation that the program keeps.
inline void require_seals(const sd::SealedSuccessorLimits &limits,
                          const sd::SuccessorAllowance &fresh_store) {
    const auto &list = sd::sqlite_successor_catalog();
    const auto computed = sd::compile_successor_catalog(list);
    for (const auto *result : {&computed, &sd::compiled_successor_catalog()}) {
        s35::shipped_list_gate(list, limits, result);
        const auto &own = std::get<sd::CompiledSuccessorCatalog>(*result).fresh;
        require(own && list.fresh && s35::same(*own, fresh_store) &&
                    s35::same(*list.fresh, fresh_store),
                "The allowance of a new store");
    }
}

// Every application table, each row as its rowid and then the storage class and bytes of each
// column.
inline Tables contents(const QString &path) {
    Observer db(path);
    Tables out;
    for (const auto &table :
         db.rows("SELECT name FROM sqlite_schema WHERE type='table' AND name NOT IN "
                 "('subathon_catalog','subathon_migration_history')")) {
        const auto name = table[0].toString();
        QStringList cells{"typeof(rowid),CAST(rowid AS BLOB)"};
        for (const auto &column : db.rows("SELECT name FROM pragma_table_info('" + name + "')"))
            cells << QString("typeof(\"%1\"),CAST(\"%1\" AS BLOB)").arg(column[0].toString());
        auto &rows = out[name.toUtf8()];
        for (const auto &row :
             db.rows("SELECT " + cells.join(',') + " FROM " + name + " ORDER BY rowid")) {
            auto &to = rows.emplace_back();
            for (qsizetype i = 0; i < row.size(); i += 2)
                to.push_back({row[i].toString().at(0).toLatin1(), row[i + 1].toByteArray()});
        }
    }
    return out;
}

// The store is exactly version `head`: header, history and whole schema.
inline void require_store(const QString &path, int head) {
    Observer db(path);
    s3::expect_rows(db.rows("SELECT * FROM subathon_catalog"),
                    {{s3::integer(1), s3::integer(2), "subathon.sqlite-store"}}, "The header");
    s3::expect_rows(db.rows(s3::select_history), history(head), "The exact history");
    require(db.rows(schema) == whole_schema(head), "The whole schema, NULL SQL included");
}
// Also an exact release for a new writer of the stopped store. The rule host starts on it only at
// the last version of the list that this program is built for.
inline void require_version(const QString &path, int head) {
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    constexpr int last = 3;
#else
    constexpr int last = 1;
#endif
    require_store(path, head);
    require_release(path, head, head == last);
}

// Version 2 on a stopped version 1: the literal step and its history row.
inline void add_second(const s3::DisposableFile &file, Sql digest = digest_2) {
    session_016_v26::apply_step(file, sql_2, 2, id_2, digest);
}

// Release 1 without a writer in the empty file: the frozen objects, header, history and seeds.
inline void write_first(const QString &path) {
    static const auto reference = frozen();
    {
        Observer db(path);
        QStringList sql{"PRAGMA journal_mode=WAL", "BEGIN"};
        for (const char *type : {"table", "index", "trigger"})
            for (const auto &o : reference.objects)
                if (o[0].bytes == type && o[3].type == 't')
                    sql << o[3].bytes;
        const auto release = history(1).front();
        sql << "INSERT INTO subathon_catalog VALUES (1,2,'subathon.sqlite-store')"
            << QString("INSERT INTO subathon_migration_history VALUES (1,'%1',X'%2')")
                   .arg(release[1].toString(), release[2].toByteArray().toHex());
        for (const auto &statement :
             sql + frozen_v38::release_statements(reference.objects).sliced(191) +
                 QStringList{"COMMIT"})
            (void)db.rows(statement);
    }
    frozen_v38::Contents made;
    made.tables = contents(path);
    for (auto &[name, rows] : made.tables)
        for (auto &row : rows)
            row.erase(row.begin()); // The reference has no rowids.
    require(frozen_v38::compare_seeds(made, reference).isEmpty(), "Exactly the four seeds");
}
// A new stopped store of version 1 or 2, recognized by the linked list.
inline void build(const s3::DisposableFile &file, int version) {
    require_entries(sd::sqlite_successor_catalog(), 3);
    write_first(file.path());
    if (version == 2)
        add_second(file);
    require_version(file.path(), version);
}

// The real advance of `path` from version `from` to 3 on its open writer, which closes after the
// commit. Every earlier object and row keeps its type and bytes beside the new empty tables.
inline void advance(SqliteWriter &writer, const QString &path, int from) {
    require(s35::head(writer) == from, "The writer recognizes the earlier version");
    require_store(path, from);
    auto expected = contents(path);
    s3::expect_current(s35::advance(writer), 3, 3 - from);
    require(writer.enqueue_work({}, {}) == StorageError::not_open, "The advance closes its writer");
    for (const auto *table : {"fixture_domain_a", "fixture_domain_b", "fixture_domain_c"})
        expected.try_emplace(table);
    require(contents(path) == expected, "Every earlier row is kept and the new tables are empty");
    require_version(path, 3);
}
} // namespace storage_035_domain
