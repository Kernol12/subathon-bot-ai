// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #738: release 1 as a stopped store, for the programs on the domain list (K23 of
// sqlite-successor-catalog-v1.md) whose subject is not an advance. SQL alone writes it, never the
// upgrade of an older store. Each program makes one, checks it and copies it.
#include "../storage_035/format2/domain_advance.hpp"

namespace storage_003_fixture {
namespace release = storage_035_domain;

// The session works on exactly release 1.
inline bool on_release(const SqliteWorkSession &session) {
    const auto *now = detail::CatalogWriterAccess::verified_release(session);
    return detail::CatalogWriterAccess::governing(session) && now && now->version == 1 &&
           now->id == "release-bootstrap-v1" &&
           now->step_sha256_hex ==
               "45248f907e42e94f6dec4028281cd6a2447246171b37647ef25537e0fda2ca17";
}

inline const DisposableFile &release_master() {
    static const DisposableFile file;
    static const bool made = [] {
        release::require_entries(detail::sqlite_successor_catalog(), 3);
        release::write_first(file.path()); // compares the four seeds and the empty tables
        release::require_store(file.path(), 1);
        {
            release::Observer db(file.path());
            account_sessions_fixture::healthy(db);
            require(db.rows("PRAGMA journal_mode") == SqlRows{{"wal"}} &&
                        db.rows("SELECT count(*) FROM sqlite_schema") == SqlRows{{408}},
                    "The release keeps WAL and has its 408 objects");
        }
        const auto seal = file.seal();
        SqliteWriter writer;
        require(writer.open(file.path(), setup_profile) == StorageError::none, "Open the release");
        release::require_recognition(writer, 1);
        account_sessions_fixture::run(writer, [](auto context) {
            const auto session = context.begin();
            require(on_release(session), "The writer recognizes exactly release 1");
            session.commit();
            return QVariant(1);
        });
        shutdown_writer(writer);
        require(file.seal() == seal, "The open changes nothing");
        return true;
    }();
    static_cast<void>(made);
    return file;
}
// `file` names no store yet.
inline void create_release(const DisposableFile &file) { release_master().copy_to(file); }

// The stopped `file` is the release with these numbers of rows in these tables. Every other table,
// also an empty one, still has exactly the rows of the release.
inline void expect_added(const DisposableFile &file, const std::map<QByteArray, int> &added) {
    static const auto empty = release::contents(release_master().path());
    release::require_store(file.path(), 1);
    const auto tables = release::contents(file.path());
    require(tables.size() == empty.size(), "The tables of the release");
    for (const auto &[table, rows] : tables)
        require(added.contains(table) ? int(rows.size()) == added.at(table)
                                      : rows == empty.at(table),
                QString("%1 with %2 rows").arg(QString(table)).arg(rows.size()));
}
// What W1 writes, one row each.
inline const std::map<QByteArray, int> w1_rows{{"subathon_retained_configurations", 1},
                                               {"subathon_app_states", 1},
                                               {"subathon_clock_evidence", 1},
                                               {"subathon_clock_checkpoint", 1},
                                               {"subathon_app_head", 1}};
// And then the three source units of the W2–W4 seed: context, receipt, contribution and plan F.
inline const std::map<QByteArray, int> sas1_rows = [] {
    auto rows = w1_rows;
    for (const auto *table :
         {"subathon_retained_contexts", "subathon_receipts", "subathon_receipt_attempts",
          "subathon_receipt_allocator", "subathon_contributions",
          "subathon_contribution_observations", "subathon_contribution_allocator",
          "subathon_plan_headers", "subathon_plan_revisions", "subathon_plan_requests",
          "subathon_plan_rules"})
        rows[table] = 1;
    return rows;
}();

// The release with configuration, state and head of a stopped v21 store and no slot. The triggers
// admit no such head, so they come back after the rows, each with its own SQL.
inline void create_slotless(const DisposableFile &file, const DisposableFile &donor) {
    const std::map<QByteArray, int> copied{{"subathon_retained_configurations", 1},
                                           {"subathon_app_states", 1},
                                           {"subathon_app_head", 1}};
    create_release(file);
    {
        release::Observer db(file.path()), old(donor.path());
        const auto triggers =
            db.rows("SELECT name,sql FROM sqlite_schema WHERE type='trigger' ORDER BY rowid");
        for (const auto &trigger : triggers)
            (void)db.rows("DROP TRIGGER " + trigger[0].toString());
        for (const auto &[table, count] : copied) {
            QStringList cells;
            for (const auto &column :
                 old.rows("SELECT name FROM pragma_table_info('" + QString(table) + "')"))
                cells << "quote(" + column[0].toString() + ')';
            for (const auto &row :
                 old.rows("SELECT " + cells.join("||','||") + " FROM " + QString(table)))
                (void)db.rows("INSERT INTO " + QString(table) + " VALUES(" + row[0].toString() +
                              ')');
        }
        for (const auto &trigger : triggers)
            (void)db.rows(trigger[1].toString());
        account_sessions_fixture::healthy(db);
    }
    expect_added(file, copied);
    const auto now = release::contents(file.path()), then = release::contents(donor.path());
    for (const auto &[table, count] : copied)
        require(now.at(table) == then.at(table), QString(table) + " keeps its row");
}

// Exactly one change of the stopped release: one more index, or the first bit of its digest.
inline void drift_release(const DisposableFile &file, bool index) {
    const auto read = [&file] {
        release::Observer db(file.path());
        return std::tuple{release::contents(file.path()), db.rows("SELECT * FROM subathon_catalog"),
                          db.rows(release::schema), db.rows(select_history)};
    };
    const QString added = "CREATE INDEX subathon_test_v22_drift ON subathon_clock_evidence(kind)",
                  bad = "44248f907e42e94f6dec4028281cd6a2447246171b37647ef25537e0fda2ca17";
    auto expected = read();
    if (!index)
        std::get<3>(expected)[0][2] = QByteArray::fromHex(bad.toLatin1());
    const auto changed =
        release::Observer(file.path())
            .rows(index ? added
                        : "UPDATE subathon_migration_history SET content_sha256=X'" + bad +
                              "' WHERE version=1 RETURNING version");
    require(changed == (index ? SqlRows{} : SqlRows{{1}}), "The digest of one history row");
    auto actual = read();
    const SqlRow object{"index", "subathon_test_v22_drift", "subathon_clock_evidence", added, 0};
    require(std::get<2>(actual).removeOne(object) == index && actual == expected,
            "Exactly the one change");
}
} // namespace storage_003_fixture
