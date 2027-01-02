// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #738: release 1 as a stopped store, for the programs on the domain list (K23 of
// sqlite-successor-catalog-v1.md) whose subject is not an advance. SQL alone writes it, never the
// upgrade of an older store. Each program makes one, checks it and copies it.
#include "../storage_035/format2/domain_advance.hpp"
#include "w2_w4_observer.hpp"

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
inline void create_release(const DisposableFile &file) { release_master().copy_to(file); }

// The stopped `file` is the release with exactly these typed rows, given without their rowids 1, 2
// and so on, in these tables. Every other table still has exactly the rows of the release.
using Added = std::map<QByteArray, SqlRows>;
inline void expect_added(const DisposableFile &file, const Added &added) {
    static const auto empty = release::contents(release_master().path());
    release::require_store(file.path(), 1);
    auto expected = empty;
    for (const auto &[table, rows] : added) {
        auto &to = expected.at(table);
        to.clear();
        for (const auto &row : rows) {
            auto &cells = to.emplace_back();
            for (const auto &cell : SqlRow{integer(qint64(to.size()))} + row) {
                const bool blob = cell.typeId() == QMetaType::QByteArray;
                cells.push_back(cell.isNull()
                                    ? frozen_v38::Cell{}
                                    : frozen_v38::Cell{blob ? 'b' : 'i', cell.toByteArray()});
            }
        }
    }
    const auto actual = release::contents(file.path());
    QStringList wrong;
    for (const auto &[table, rows] : actual)
        wrong += frozen_v38::compare_rows(QString(table) + " row ", rows, expected[table]);
    require(wrong.isEmpty() && actual == expected, "The rows of the store: " + wrong.join(", "));
}
// What W1 writes for A and K: configuration, state, root, slot and head.
inline Added w1_rows(const SqlRow &state) {
    return {{"subathon_retained_configurations", initial_configuration},
            {"subathon_app_states", {state}},
            {"subathon_clock_evidence", {seed_evidence}},
            {"subathon_clock_checkpoint", {seed_slot}},
            {"subathon_app_head", initial_head}};
}
// And then the three source units of the W2–W4 seed: the rows that its observer expects, and those
// of the four tables that it does not read.
inline Added sas1_rows() {
    namespace w2 = storage_003_w2_w4;
    const auto none = sql_null();
    Added rows;
    const auto old = w2::oracle(w2::Cut::old);
    for (std::size_t i = 0; i < old.size(); ++i) // SELECT columns FROM table
        rows[QByteArray(w2::observer_recipes[i].sql).split(' ').at(3)] = old[i];
    rows["subathon_contributions"] = {w2::row_condition_full(0)};
    rows["subathon_plan_revisions"][0] += SqlRow{integer(0), none, none, none}; // the defaults
    rows["subathon_receipt_allocator"] = {{integer(1), w2::id8(1)}};
    rows["subathon_contribution_allocator"] = {{integer(1), w2::id8(0)}};
    // Attempt 1 repeats the facts and the arrival of receipt 1, with disposition 0, created.
    rows["subathon_receipt_attempts"] = {SqlRow{w2::id8(1), integer(1)} +
                                         w2::row_original_receipt.sliced(5) + SqlRow{integer(0)}};
    // The support of receipt 1, evidence not_applicable 3, no activity and no verification.
    rows["subathon_contribution_observations"] = {
        SqlRow{w2::id8(1), w2::id8(0), integer(0), integer(3), none, none, none, none, none} +
        w2::row_condition_full(0).sliced(7)};
    return rows;
}

// The release with configuration, state and head of a stopped v21 store and no slot. The triggers
// admit no such head, so they come back after the rows, each with its own SQL.
inline void create_slotless(const DisposableFile &file, const DisposableFile &donor) {
    const Added copied{{"subathon_retained_configurations", initial_configuration},
                       {"subathon_app_states", {ready_state}},
                       {"subathon_app_head", initial_head}};
    create_release(file);
    {
        release::Observer db(file.path()), old(donor.path());
        const auto triggers =
            db.rows("SELECT name,sql FROM sqlite_schema WHERE type='trigger' ORDER BY rowid");
        for (const auto &trigger : triggers)
            (void)db.rows("DROP TRIGGER " + trigger[0].toString());
        for (const auto &[table, expected] : copied) {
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
    for (const auto &[table, expected] : copied)
        require(now.at(table) == then.at(table), QString(table) + " keeps its row");
}

// Exactly one change of the stopped release: one more index, or bit zero of byte zero of its
// digest. The expected damage comes from the unchanged store, not from the SQL that makes it.
inline void drift_release(const DisposableFile &file, bool index) {
    const auto read = [&file] {
        release::Observer db(file.path());
        return std::tuple{release::contents(file.path()), db.rows("SELECT * FROM subathon_catalog"),
                          db.rows(release::schema), db.rows(select_history)};
    };
    const QString added = "CREATE INDEX subathon_test_v22_drift ON subathon_clock_evidence(kind)",
                  bad = "44248f907e42e94f6dec4028281cd6a2447246171b37647ef25537e0fda2ca17";
    require(file.seal() == release_master().seal(), "The stopped copy is still the master");
    auto expected = read();
    auto digest = std::get<3>(expected)[0][2].toByteArray();
    digest[0] = char(digest.at(0) ^ 1);
    if (!index)
        std::get<3>(expected)[0][2] = digest;
    const auto changed =
        release::Observer(file.path())
            .rows(index ? added
                        : "UPDATE subathon_migration_history SET content_sha256=X'" + bad +
                              "' WHERE version=1 RETURNING version");
    require(changed == (index ? SqlRows{} : SqlRows{{1}}), "The digest of one history row");
    auto actual = read();
    const SqlRow object{"index", "subathon_test_v22_drift", "subathon_clock_evidence",
                        "CREATE INDEX subathon_test_v22_drift ON subathon_clock_evidence(kind)", 0};
    require(std::get<2>(actual).removeOne(object) == index && actual == expected,
            "Exactly the one change");
}
} // namespace storage_003_fixture
