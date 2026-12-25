// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "v34_entry.hpp"

// #1682. sqlite-setup-sections-v1.md §2, derived independently from the frozen v1-v34 steps.
namespace setup_sections_v35 {
namespace sd = subathon::server::detail;
namespace s3 = storage_003_fixture;
inline constexpr std::string_view id = "setup-sections-v1";
inline constexpr std::string_view digest =
    "9a2649f51477c164dae0c4feb879608e10a21e8edeb38b9ab97dd9e23edb8ffd";
inline constexpr std::string_view prefix =
    "a37f23e276fed724da3037e95459b74aa5676982e8f58de11642a402c2d4fa12";
inline constexpr sd::SealedSuccessorLimits seal{{35, 55, 392, 4'391'528}, {68, 3564, 860, 907'856}};
inline constexpr sd::SuccessorAllowance fresh{237, 8804, 432, 453'951};
inline constexpr qsizetype objects = 2;
inline constexpr std::string_view table = "subathon_setup_sections";
// clang-format off
inline constexpr std::string_view statements[]{R"sql(CREATE TABLE subathon_setup_sections(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 section TEXT NOT NULL CHECK(typeof(section)='text' AND length(CAST(section AS BLOB)) BETWEEN 1 AND 64),
 revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0),
 document TEXT NOT NULL CHECK(typeof(document)='text' AND length(CAST(document AS BLOB)) BETWEEN 1 AND 262144),
 account_ref BLOB NOT NULL CHECK(typeof(account_ref)='blob' AND length(account_ref) BETWEEN 1 AND 4096),
 saved_utc_ms INTEGER NOT NULL CHECK(typeof(saved_utc_ms)='integer' AND saved_utc_ms>=0),
 PRIMARY KEY(installation_ref,section,revision),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql"};
// clang-format on
// Build the frozen predecessor from a stopped donor at `from`, preserving its rows.
inline void build_v34(const s3::DisposableFile &f, int from = 23) {
    if (from != 33)
        rate_state_v34::build_v33(f, from);
    session_016_v26::apply_step(f, rate_state_v34::statements, 34, rate_state_v34::id,
                                rate_state_v34::digest);
}
inline void upgrade(const s3::DisposableFile &file) {
    build_v34(file);
    subathon::server::SqliteWriter writer;
    qt_test_support::require(writer.open(file.path(), s3::setup_profile) ==
                                     subathon::server::StorageError::none &&
                                 storage_035_fixture::head(writer) == 34,
                             "Open populated v34");
    s3::expect_current(storage_035_fixture::advance(writer), 35, 1);
}
inline bool owns(const QString &name) { return name == rates_015::qtext(table); }
inline subathon::server::SqlRows history35() {
    auto rows = rate_state_v34::history34();
    rows.append(
        {s3::integer(35), rates_015::qtext(id), s3::blob(QByteArray::fromHex(digest.data()))});
    return rows;
}
inline QList<QStringList> without_v35(QList<QStringList> rows) {
    const auto name = "t:" + rates_015::qtext(table);
    const auto removed =
        rows.removeAll({"t:table", name, name, "t:" + rates_015::qtext(statements[0])}) +
        rows.removeAll({"t:index", "t:sqlite_autoindex_" + name.mid(2) + "_1", name, "null"});
    qt_test_support::require(
        removed == objects &&
            std::ranges::none_of(rows, [](const auto &r) { return owns(r[2].mid(2)); }),
        "Two exact setup-section objects");
    return rows;
}
} // namespace setup_sections_v35
