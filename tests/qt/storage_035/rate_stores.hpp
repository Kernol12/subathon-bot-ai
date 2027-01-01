// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #738: the stopped stores of the rate and past-day suites (rates_main.cpp and rates_016). Each
// program has the kind of its own list: release 1 as the program makes it (shipped), version 21 of
// format 1 (plain) or the versions 1 and 2 of the domain list.
#include "format2/domain_advance.hpp"

namespace rate_stores {
namespace domain = storage_035_domain;
namespace s3 = storage_003_fixture;
namespace s35 = storage_035_fixture;
using namespace subathon::server;
using domain::Observer;
using qt_test_support::require;
#if defined(SUBATHON_SUCCESSOR_FIXTURE_CATALOG) && !defined(SUBATHON_SUCCESSOR_DOMAIN_LIST)
inline constexpr bool plain = true;
#else
inline constexpr bool plain = false;
#endif

// The first store of the linked list in the empty `file`, stopped and then checked by a new writer.
inline void build(const s3::DisposableFile &file, StorageLimits limits = s3::setup_profile) {
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    (void)limits;
    domain::build(file, 1);
#else
    const auto run = [&file](StorageLimits with, qint32 version, qsizetype applied, auto enqueue) {
        SqliteWriter writer;
        require(writer.open(file.path(), with) == StorageError::none, "Open the store");
        s3::expect_current(s3::collect_migration<MigrationResult>(
                               [&](auto done) { return enqueue(writer, std::move(done)); }),
                           version, applied);
        s3::shutdown_writer(writer);
    };
    if (!plain) {
        run(limits, 1, 1, [](auto &writer, auto done) {
            return domain::sd::enqueue_fresh_store(writer, {}, std::move(done));
        });
        domain::require_version(file.path(), 1);
        SqliteWriter writer;
        require(writer.open(file.path(), limits) == StorageError::none && s35::head(writer) == 1,
                "The reopened writer has this head and refuses DDL");
        s3::shutdown_writer(writer);
        const s3::DisposableFile seeds;
        domain::write_first(seeds.path());
        require(domain::contents(file.path()) == domain::contents(seeds.path()),
                "Exactly the four seeds");
        return;
    }
    const auto manifest = milestone_slot_interruption_repository_manifest();
    s3::verify_manifest(manifest, 21);
    for (const auto mode : {MigrationMode::advance, MigrationMode::inspect}) {
        run(s3::setup_profile, 21, mode == MigrationMode::advance ? 21 : 0,
            [&](auto &writer, auto done) {
                return SqliteMigrationRunner::enqueue(writer, s3::request(mode, manifest),
                                                      std::move(done));
            });
        Observer db(file.path());
        s3::expect_rows(db.rows(s3::select_history), s3::expected_history(21), "The v21 history");
        require(db.rows(domain::schema).size() == 276, "The 276 objects of v21");
    }
#endif
}
// The stopped version 1 of the domain list becomes version 2 by the literal step.
inline void add_second(const s3::DisposableFile &file) {
    domain::add_second(file);
    domain::require_version(file.path(), 2);
}

// The rows with their indexes. `older` runs on the plain list alone, every other row elsewhere.
inline void rows(std::initializer_list<const char *> names, int older) {
    QTest::addColumn<int>("index");
    for (int index = 0; const auto *name : names) {
        if ((index == older) == plain)
            QTest::newRow(name) << index;
        ++index;
    }
}
// Runs `body` on the open v21 store with installation I, where the feature has no `table`. Every
// row, the schema, the header and the history stay as they are, so the version alone refuses.
inline void below(SqliteWriter &writer, const QString &path, const char *table, auto body) {
    const auto before = domain::contents(path);
    Observer db(path);
    const auto objects = db.rows(domain::schema);
    const auto v21 = [&db] {
        s3::expect_rows(db.rows("SELECT * FROM subathon_catalog"),
                        {{s3::integer(1), s3::integer(1), "subathon.sqlite-store"}},
                        "The v21 header");
        s3::expect_rows(db.rows(s3::select_history), s3::expected_history(21), "The v21 history");
    };
    v21();
    s3::expect_rows(db.rows("SELECT * FROM subathon_account_installation"),
                    {{1LL, QByteArray("I"), QByteArray("E"), QByteArray("R")}}, "Installation I");
    s35::in_session(writer, [](const auto &session) {
        require(!domain::sd::CatalogWriterAccess::verified_release(session), "v21 is no release");
    });
    body();
    require(before.size() > 50 && !before.contains(table) && domain::contents(path) == before,
            "The table is absent and nothing is written");
    require(db.rows(domain::schema) == objects, "The schema is unchanged");
    v21();
}
} // namespace rate_stores
