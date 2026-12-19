// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #963 v29 entry (docs/contracts/twitch-management-audit-v1.md §7, Correction C4; successor
// catalog K17) as independent test literals. The author's script (evidence derive_v29.py of phase
// B author 8d500e45) took the projection and history from a real stopped fresh v28 store and the
// §7 statement from the contract text. The same script first reproduced the shipped v28 digest,
// prefix and seals (api_882/v28_entry.hpp) from them, then derived v29 with the §4, §5 and FS6
// formulas of sqlite-successor-catalog-v1.md; never from a build of a v29 leaf.
#include "../api_882/v28_entry.hpp"

namespace twitch_963_v29 {
namespace s3 = storage_003_fixture;
namespace sd = subathon::server::detail;

inline constexpr std::string_view id = "twitch-management-audit-v1";
inline constexpr std::string_view digest =
    "4e1a959ba1c7e9f2105d4e6a2c0ece79e862fa89729f7675e1ff572af497ec4d";
inline constexpr std::string_view prefix =
    "e1b98581dadc550dc88f390eeecf726a0becd62c46c316e750acda208e4e54d5";
// §4: versions 29, ID bytes 55 (unchanged), objects 364 + 2, manifest 2,997,324 + 1,287 (the
// statement) + 192,707 (the v29 projection's text). §5 at h = 23: statements 54 + (1 + 2), width
// 3,564 (the statement is 1,287 bytes, its append 189), rows 2,417 - (364 + 28 + 3) + 366 +
// (366 + 29 + 3), value bytes 2,757,373 + 426,406 + 3,267.
inline constexpr sd::SealedSuccessorLimits seal{{29, 55, 366, 3'191'318},
                                                {57, 3'564, 2'786, 3'187'046}};
// FS6 at N = 29: statements 4 + 3 + (178 + 29) + 6, width 8,804, rows 2 + (366 + 29 + 3), value
// bytes 23 + 431,010.
inline constexpr sd::SuccessorAllowance fresh{220, 8'804, 400, 431'033};
// The v29 step adds 2 schema objects: the table and its primary-key autoindex (963.6).
inline constexpr qsizetype objects = 2;
inline constexpr std::string_view table = "subathon_twitch_management_audit";
inline constexpr std::string_view autoindex = "sqlite_autoindex_subathon_twitch_management_audit_1";
inline bool v29_table(const QString &name) { return name == rates_015::qtext(table); }
// The contract's §7 block (Correction C4), byte for byte: one statement, no trailing ';'.
// clang-format off
inline constexpr std::string_view statement =
    R"sql(CREATE TABLE subathon_twitch_management_audit(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 connector_ref BLOB NOT NULL CHECK(typeof(connector_ref)='blob' AND length(connector_ref) BETWEEN 1 AND 4096),
 ordinal INTEGER NOT NULL CHECK(typeof(ordinal)='integer' AND ordinal>=1),
 operation TEXT NOT NULL CHECK(typeof(operation)='text' AND operation IN ('configure_application','link_grant','disconnect_grant')),
 principal_ref BLOB NOT NULL CHECK(typeof(principal_ref)='blob' AND length(principal_ref) BETWEEN 1 AND 4096),
 decision_ref BLOB NOT NULL CHECK(typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 4096),
 role TEXT CHECK(role IS NULL OR (typeof(role)='text' AND role IN ('broadcaster','bot'))),
 outcome TEXT NOT NULL CHECK(typeof(outcome)='text' AND outcome IN ('application_configured','grant_linked','grant_replaced','grant_disconnected')),
 PRIMARY KEY(installation_ref,connector_ref,ordinal),
 CHECK((operation='configure_application' AND role IS NULL AND outcome='application_configured') OR
  (operation='link_grant' AND role IS NOT NULL AND outcome IN ('grant_linked','grant_replaced')) OR
  (operation='disconnect_grant' AND role IS NOT NULL AND outcome='grant_disconnected'))))sql";
// clang-format on

// 776.95 at v29: the sealed v28 head, built on a stopped built-v27 store outside the writer from
// the production v28 entry's statements (api_882 S1 holds that entry to its independent digest)
// and its sealed history row, in one transaction with foreign keys on and every constraint
// checked. Each user reopens the result through the shipped writer.
inline void build_v28(const s3::DisposableFile &stopped_v27) {
    using qt_test_support::require;
    namespace v28 = api_882_v28;
    const auto &entries = sd::sqlite_successor_catalog().entries;
    require(entries.size() >= 5 && entries[4].version == 28 && entries[4].id == v28::id &&
                entries[4].step_sha256_hex == v28::digest,
            "The production list's fifth entry is API-882's sealed v28");
    const auto name = QStringLiteral("twitch_963_build_v28");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(stopped_v27.path());
        require(db.open(), "Open the stopped v27 store");
        QSqlQuery q(db);
        require(q.exec("PRAGMA foreign_keys=ON") && db.transaction(), "Begin the v28 build");
        for (const auto step : entries[4].statements)
            require(q.exec(rates_015::qtext(step)), "Apply one sealed v28 statement");
        require(q.prepare("INSERT INTO subathon_migration_history(version,migration_id,"
                          "content_sha256) VALUES (28,?,?)"),
                "Prepare the sealed v28 history row");
        q.addBindValue(rates_015::qtext(v28::id));
        q.addBindValue(
            QByteArray::fromHex(QByteArray(v28::digest.data(), qsizetype(v28::digest.size()))));
        require(q.exec(), "Append the sealed v28 history row");
        require(q.exec("PRAGMA foreign_key_check") && !q.next(), "No foreign key violation");
        require(db.commit(), "Commit the v28 build");
    }
    QSqlDatabase::removeDatabase(name);
}

// The v1-v28 history plus (29, id, digest).
inline subathon::server::SqlRows history29() {
    auto rows = api_882_v28::history28();
    rows.append(
        {s3::integer(29), rates_015::qtext(id),
         s3::blob(QByteArray::fromHex(QByteArray(digest.data(), qsizetype(digest.size()))))});
    return rows;
}
} // namespace twitch_963_v29
