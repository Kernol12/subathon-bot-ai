// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "v35_entry.hpp"

// #1875. storage-007-restore-v1.md §2, derived independently from the frozen v1-v35 steps.
namespace restore_review_v36 {
namespace sd = subathon::server::detail;
namespace s3 = storage_003_fixture;
inline constexpr std::string_view id = "restore-review-v1";
inline constexpr std::string_view digest =
    "4ad6add516325518ea47012a59927e4cdcfefda342d4ab7655cb8ce1fe29be7b";
inline constexpr std::string_view prefix =
    "9de4002c2e9f61880ce5f010c1cd21fd24b20a7324e0088ed9c03d153f875698";
inline constexpr sd::SealedSuccessorLimits seal{{36, 55, 394, 4'596'012}, {70, 3564, 866, 913'158}};
inline constexpr sd::SuccessorAllowance fresh{239, 8804, 435, 456'602};
inline constexpr qsizetype objects = 2;
inline constexpr std::string_view table = "subathon_restores";
// clang-format off
inline constexpr std::string_view statements[]{R"sql(CREATE TABLE subathon_restores(
 ordinal INTEGER PRIMARY KEY CHECK(typeof(ordinal)='integer' AND ordinal>0),
 restore_ref BLOB NOT NULL CHECK(typeof(restore_ref)='blob' AND length(restore_ref)=32),
 restored_utc_ms INTEGER NOT NULL CHECK(typeof(restored_utc_ms)='integer'),
 highest_receipt BLOB CHECK(highest_receipt IS NULL OR (typeof(highest_receipt)='blob' AND length(highest_receipt)=8 AND highest_receipt<>zeroblob(8))),
 highest_group INTEGER NOT NULL CHECK(typeof(highest_group)='integer' AND highest_group>=0),
 decision_ref BLOB CHECK(decision_ref IS NULL OR (typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 4096)),
 actor_ref BLOB CHECK(actor_ref IS NULL OR (typeof(actor_ref)='blob' AND length(actor_ref) BETWEEN 1 AND 256)),
 decided_utc_ms INTEGER CHECK(decided_utc_ms IS NULL OR typeof(decided_utc_ms)='integer'),
 UNIQUE(restore_ref),
 CHECK((decision_ref IS NULL)=(actor_ref IS NULL) AND (decision_ref IS NULL)=(decided_utc_ms IS NULL)),
 FOREIGN KEY(restore_ref) REFERENCES subathon_restore_markers(marker_ref)))sql"};
// clang-format on
// Build the frozen predecessor from a stopped donor at `from`, preserving its rows.
inline void build_v35(const s3::DisposableFile &f, int from = 23) {
    if (from != 34)
        setup_sections_v35::build_v34(f, from);
    session_016_v26::apply_step(f, setup_sections_v35::statements, 35, setup_sections_v35::id,
                                setup_sections_v35::digest);
}
inline void upgrade(const s3::DisposableFile &file) {
    build_v35(file);
    subathon::server::SqliteWriter writer;
    qt_test_support::require(writer.open(file.path(), s3::setup_profile) ==
                                     subathon::server::StorageError::none &&
                                 storage_035_fixture::head(writer) == 35,
                             "Open populated v35");
    s3::expect_current(storage_035_fixture::advance(writer), 36, 1);
}
inline bool owns(const QString &name) { return name == rates_015::qtext(table); }
inline subathon::server::SqlRows history36() {
    auto rows = setup_sections_v35::history35();
    rows.append(
        {s3::integer(36), rates_015::qtext(id), s3::blob(QByteArray::fromHex(digest.data()))});
    return rows;
}

inline QList<QStringList> without_v36(QList<QStringList> rows) {
    const auto name = "t:" + rates_015::qtext(table);
    const auto removed =
        rows.removeAll({"t:table", name, name, "t:" + rates_015::qtext(statements[0])}) +
        rows.removeAll({"t:index", "t:sqlite_autoindex_" + name.mid(2) + "_1", name, "null"});
    qt_test_support::require(
        removed == objects &&
            std::ranges::none_of(rows, [](const auto &r) { return owns(r[2].mid(2)); }),
        "Two exact restore objects");
    return rows;
}
} // namespace restore_review_v36
