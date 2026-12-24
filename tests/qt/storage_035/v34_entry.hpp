// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "v33_entry.hpp"

// #1616. sqlite-rate-sync-state-v1.md §2, derived independently from the frozen v1-v33 steps.
namespace rate_state_v34 {
namespace sd = subathon::server::detail;
namespace s3 = storage_003_fixture;
inline constexpr std::string_view id = "rate-sync-state-v1";
inline constexpr std::string_view digest =
    "60fb4fa4e5f8e10c9ccb16eb6f360c5ee83b442deacad4c0d422e96c2e72782a";
inline constexpr std::string_view prefix =
    "81860791a28639a4ce40aa399aafc1cc54419e3d7485c512b920c150f16309ff";
inline constexpr sd::SealedSuccessorLimits seal{{34, 55, 390, 4'188'451}, {66, 3564, 854, 903'506}};
inline constexpr sd::SuccessorAllowance fresh{235, 8804, 429, 451'776};
inline constexpr qsizetype objects = 2;
inline constexpr std::string_view table = "subathon_rate_sync_state";
// clang-format off
inline constexpr std::string_view statements[]{R"sql(CREATE TABLE subathon_rate_sync_state(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 document BLOB NOT NULL CHECK(typeof(document)='blob' AND length(document) BETWEEN 1 AND 65536),
 PRIMARY KEY(installation_ref),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql"};
// clang-format on
// Build the frozen predecessor from a stopped donor at `from`, preserving its rows.
inline void build_v33(const s3::DisposableFile &f, int from = 23) {
    if (from != 32)
        history_v33::build_v32(f, from);
    session_016_v26::apply_step(f, history_v33::statements, 33, history_v33::id,
                                history_v33::digest);
}
inline void upgrade(const s3::DisposableFile &file) {
    build_v33(file);
    subathon::server::SqliteWriter writer;
    qt_test_support::require(writer.open(file.path(), s3::setup_profile) ==
                                     subathon::server::StorageError::none &&
                                 storage_035_fixture::head(writer) == 33,
                             "Open populated v33");
    s3::expect_current(storage_035_fixture::advance(writer), 34, 1);
}
inline bool owns(const QString &name) { return name == rates_015::qtext(table); }
inline subathon::server::SqlRows history34() {
    auto rows = history_v33::history33();
    rows.append(
        {s3::integer(34), rates_015::qtext(id), s3::blob(QByteArray::fromHex(digest.data()))});
    return rows;
}
inline QList<QStringList> without_v34(QList<QStringList> rows) {
    const auto name = "t:" + rates_015::qtext(table);
    const auto removed =
        rows.removeAll({"t:table", name, name, "t:" + rates_015::qtext(statements[0])}) +
        rows.removeAll({"t:index", "t:sqlite_autoindex_" + name.mid(2) + "_1", name, "null"});
    qt_test_support::require(
        removed == objects &&
            std::ranges::none_of(rows, [](const auto &r) { return owns(r[2].mid(2)); }),
        "Two exact rate-state objects");
    return rows;
}
} // namespace rate_state_v34
