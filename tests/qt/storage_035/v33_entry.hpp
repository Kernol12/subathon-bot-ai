// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "v32_entry.hpp"

// #1574. sqlite-historical-display-v1.md §§2, 5, derived independently from the frozen v1-v32
// steps.
namespace history_v33 {
namespace sd = subathon::server::detail;
namespace s3 = storage_003_fixture;
inline constexpr std::string_view id = "historical-display-v1";
inline constexpr std::string_view digest =
    "14089ebb1f6769fae537bee5b739c39b1042eb7029066e5cd2954667a9836fe3";
inline constexpr std::string_view prefix =
    "2c708c6596d078e142520c0263628940373c7149762fdd8d24e0a3e835bd2bb5";
inline constexpr sd::SealedSuccessorLimits seal{{33, 55, 388, 3'986'689}, {64, 3564, 848, 900'768}};
inline constexpr sd::SuccessorAllowance fresh{233, 8804, 426, 450'407};
inline constexpr qsizetype objects = 8;
inline constexpr std::string_view tables[]{"subathon_reporting_currency", "subathon_manual_history",
                                           "subathon_history_days"};
// clang-format off
inline constexpr std::string_view statements[]{R"sql(CREATE TABLE subathon_reporting_currency(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>=1),
 currency BLOB NOT NULL CHECK(typeof(currency)='blob' AND length(currency)=3 AND CAST(currency AS TEXT) GLOB '[A-Z][A-Z][A-Z]'),
 actor BLOB NOT NULL CHECK(typeof(actor)='blob' AND length(actor) BETWEEN 1 AND 256),
 utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'),
 operation BLOB NOT NULL CHECK(typeof(operation)='blob' AND length(operation) BETWEEN 1 AND 256),
 PRIMARY KEY(installation_ref,revision),
 UNIQUE(installation_ref,operation),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql",
R"sql(CREATE TABLE subathon_manual_history(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 day INTEGER NOT NULL CHECK(typeof(day)='integer'),
 src BLOB NOT NULL CHECK(typeof(src)='blob' AND length(src) BETWEEN 1 AND 64),
 dst BLOB NOT NULL CHECK(typeof(dst)='blob' AND length(dst) BETWEEN 1 AND 64 AND dst<>src),
 revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>=1),
 decimal BLOB CHECK(decimal IS NULL OR (typeof(decimal)='blob' AND length(decimal) BETWEEN 1 AND 512)),
 actor BLOB NOT NULL CHECK(typeof(actor)='blob' AND length(actor) BETWEEN 1 AND 256),
 utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'),
 operation BLOB NOT NULL CHECK(typeof(operation)='blob' AND length(operation) BETWEEN 1 AND 256),
 PRIMARY KEY(installation_ref,day,src,dst,revision),
 UNIQUE(installation_ref,operation),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql",
R"sql(CREATE TABLE subathon_history_days(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 provider BLOB NOT NULL CHECK(typeof(provider)='blob' AND length(provider) BETWEEN 1 AND 256),
 configuration BLOB NOT NULL CHECK(typeof(configuration)='blob' AND length(configuration) BETWEEN 1 AND 256),
 requested_day INTEGER NOT NULL CHECK(typeof(requested_day)='integer'),
 batch BLOB NOT NULL CHECK(typeof(batch)='blob' AND length(batch) BETWEEN 1 AND 532480),
 PRIMARY KEY(installation_ref,provider,configuration,requested_day),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql"};
// clang-format on
// Build the frozen predecessor from a stopped donor at `from`, preserving its rows.
inline void build_v32(const s3::DisposableFile &f, int from = 23) {
    if (from != 31)
        scene_v32::build_v31(f, from);
    session_016_v26::apply_step(f, scene_v32::statements, 32, scene_v32::id, scene_v32::digest);
}
inline void upgrade(const s3::DisposableFile &file) {
    build_v32(file);
    subathon::server::SqliteWriter writer;
    qt_test_support::require(writer.open(file.path(), s3::setup_profile) ==
                                     subathon::server::StorageError::none &&
                                 storage_035_fixture::head(writer) == 32,
                             "Open populated v32");
    s3::expect_current(storage_035_fixture::advance(writer), 33, 1);
}
inline bool owns(const QString &table) {
    return std::ranges::any_of(tables, [&](auto t) { return table == rates_015::qtext(t); });
}
inline subathon::server::SqlRows history33() {
    auto rows = scene_v32::history32();
    rows.append(
        {s3::integer(33), rates_015::qtext(id), s3::blob(QByteArray::fromHex(digest.data()))});
    return rows;
}
inline QList<QStringList> without_v33(QList<QStringList> rows) {
    qsizetype removed = 0;
    for (int i : {0, 1, 2}) {
        const auto name = "t:" + rates_015::qtext(tables[i]);
        removed += rows.removeAll({"t:table", name, name, "t:" + rates_015::qtext(statements[i])});
        for (const auto *n : {"_1", "_2"})
            removed +=
                rows.removeAll({"t:index", "t:sqlite_autoindex_" + name.mid(2) + n, name, "null"});
    }
    qt_test_support::require(
        removed == objects &&
            std::ranges::none_of(rows, [](const auto &r) { return owns(r[2].mid(2)); }),
        "Eight exact past-day objects");
    return rows;
}
} // namespace history_v33
