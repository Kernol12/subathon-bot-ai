// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// ACCESS-001a (#1387) v27 entry (docs/contracts/identity-storage-v1.md, advisor 1387.1) as
// independent test literals. The author's script derives the digest, prefix and seals from a
// fresh production store at N = 26 and the contract's DDL with the §4, §5 and FS6 formulas of
// sqlite-successor-catalog-v1.md, after the same script reproduced the shipped v26 digest, prefix
// and seals; never from a build of the v27 leaf. Shared by storage-035, storage-003, storage-021,
// storage-836 and the ACCESS-001a suite.
#include "../acct_012/v26_entry.hpp"

namespace access_001a_v27 {
namespace s3 = storage_003_fixture;
namespace sd = subathon::server::detail;

inline constexpr std::string_view id = "identity-enrollment-storage-v1";
inline constexpr std::string_view digest =
    "1dc0fef2b6428899c71bfa37d56135b22858591fb18581cb300bde62e851e61e";
inline constexpr std::string_view prefix =
    "4755fcaba7a47bada4c0735f3ddb8ae8a930602ea5b09bc204cc7918fbf9d0c0";
inline constexpr sd::SealedSuccessorLimits seal{{27, 55, 357, 2'801'882},
                                                {48, 3'564, 2'045, 2'323'928}};
// FS6 at N = 27: statements 4 + 3 + (173 + 27) + 6, width 8,804, rows 2 + (357 + 27 + 3),
// value bytes 23 + 417,592.
inline constexpr sd::SuccessorAllowance fresh{213, 8'804, 389, 417'615};
// The v27 step adds 11 schema objects: five tables, their five primary-key autoindexes and the
// directory's account autoindex.
inline constexpr qsizetype objects = 11;
inline constexpr std::string_view tables[]{
    "subathon_identity_directory", "subathon_identity_enrollment_control",
    "subathon_identity_recovery_sets", "subathon_identity_recovery_codes",
    "subathon_identity_security_audit"};
inline bool v27_table(const QString &table) {
    for (const auto name : tables)
        if (table == rates_015::qtext(name))
            return true;
    return false;
}
// The contract's DDL, statement for statement (identity-storage-v1.md §3).
// clang-format off
inline constexpr std::string_view statements[]{
    R"sql(CREATE TABLE subathon_identity_directory(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), username_key BLOB NOT NULL CHECK(typeof(username_key)='blob' AND length(username_key) BETWEEN 3 AND 32 AND instr(username_key,X'00')=0 AND CAST(username_key AS TEXT) GLOB '[a-z0-9]*' AND CAST(username_key AS TEXT) NOT GLOB '*[^a-z0-9._-]*'), normalization INTEGER NOT NULL CHECK(typeof(normalization)='integer' AND normalization=1), account_ref BLOB NOT NULL CHECK(typeof(account_ref)='blob' AND length(account_ref) BETWEEN 1 AND 256), binding_ref BLOB NOT NULL CHECK(typeof(binding_ref)='blob' AND length(binding_ref) BETWEEN 1 AND 4096), revision_ref BLOB NOT NULL CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 4096), PRIMARY KEY(installation_ref,username_key), UNIQUE(installation_ref,account_ref), FOREIGN KEY(installation_ref,account_ref) REFERENCES subathon_accounts(installation_ref,account_ref)))sql",
    R"sql(CREATE TABLE subathon_identity_enrollment_control(installation_ref BLOB NOT NULL PRIMARY KEY CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), revision_ref BLOB NOT NULL CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 4096), bootstrap INTEGER NOT NULL CHECK(typeof(bootstrap)='integer' AND bootstrap IN (0,1)), code_digest BLOB CHECK(code_digest IS NULL OR (typeof(code_digest)='blob' AND length(code_digest)=32)), code_issued_utc_ms INTEGER CHECK(code_issued_utc_ms IS NULL OR typeof(code_issued_utc_ms)='integer'), code_expires_utc_ms INTEGER CHECK(code_expires_utc_ms IS NULL OR typeof(code_expires_utc_ms)='integer'), CHECK((code_digest IS NULL)=(code_issued_utc_ms IS NULL) AND (code_digest IS NULL)=(code_expires_utc_ms IS NULL)), CHECK(code_digest IS NULL OR code_issued_utc_ms<code_expires_utc_ms), CHECK(bootstrap=0 OR code_digest IS NULL), FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql",
    R"sql(CREATE TABLE subathon_identity_recovery_sets(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), account_ref BLOB NOT NULL CHECK(typeof(account_ref)='blob' AND length(account_ref) BETWEEN 1 AND 256), generation INTEGER NOT NULL CHECK(typeof(generation)='integer' AND generation>=1), revision_ref BLOB NOT NULL CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 4096), PRIMARY KEY(installation_ref,account_ref), FOREIGN KEY(installation_ref,account_ref) REFERENCES subathon_accounts(installation_ref,account_ref)))sql",
    R"sql(CREATE TABLE subathon_identity_recovery_codes(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), selector BLOB NOT NULL CHECK(typeof(selector)='blob' AND length(selector)=6 AND instr(selector,X'00')=0 AND CAST(selector AS TEXT) NOT GLOB '*[^0-9A-HJKMNP-TV-Z]*'), account_ref BLOB NOT NULL CHECK(typeof(account_ref)='blob' AND length(account_ref) BETWEEN 1 AND 256), generation INTEGER NOT NULL CHECK(typeof(generation)='integer' AND generation>=1), verifier BLOB NOT NULL CHECK(typeof(verifier)='blob' AND length(verifier) BETWEEN 1 AND 127), status INTEGER NOT NULL CHECK(typeof(status)='integer' AND status IN (0,1)), PRIMARY KEY(installation_ref,selector), FOREIGN KEY(installation_ref,account_ref) REFERENCES subathon_identity_recovery_sets(installation_ref,account_ref)))sql",
    R"sql(CREATE TABLE subathon_identity_security_audit(installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref)>0), ordinal INTEGER NOT NULL CHECK(typeof(ordinal)='integer' AND ordinal>=1), category TEXT NOT NULL CHECK(typeof(category)='text' AND length(category) BETWEEN 1 AND 64), operation_ref BLOB NOT NULL CHECK(typeof(operation_ref)='blob' AND length(operation_ref) BETWEEN 1 AND 4096), actor_ref BLOB CHECK(actor_ref IS NULL OR (typeof(actor_ref)='blob' AND length(actor_ref) BETWEEN 1 AND 256)), target_ref BLOB CHECK(target_ref IS NULL OR (typeof(target_ref)='blob' AND length(target_ref) BETWEEN 1 AND 256)), subject_ref BLOB CHECK(subject_ref IS NULL OR (typeof(subject_ref)='blob' AND length(subject_ref) BETWEEN 1 AND 4096)), utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'), PRIMARY KEY(installation_ref,ordinal), FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql",
};
// clang-format on

// 776.95 at v27: the sealed v26 head, built on a stopped built-v25 store outside the writer from
// the production v26 entry's statements (the e00 and e01 rows hold that entry to ACCT-012's
// independent digest) and its sealed history row, in one transaction with foreign keys on and
// every constraint checked. Each user reopens the result through the shipped writer.
inline void build_v26(const s3::DisposableFile &stopped_v25) {
    using qt_test_support::require;
    const auto &entries = sd::sqlite_successor_catalog().entries;
    require(entries.size() >= 3 && entries[2].version == 26 && entries[2].id == acct_012_v26::id &&
                entries[2].step_sha256_hex == acct_012_v26::digest,
            "The production list's third entry is ACCT-012's sealed v26");
    const auto name = QStringLiteral("access_001a_build_v26");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(stopped_v25.path());
        require(db.open(), "Open the stopped v25 store");
        QSqlQuery q(db);
        require(q.exec("PRAGMA foreign_keys=ON") && db.transaction(), "Begin the v26 build");
        for (const auto statement : entries[2].statements)
            require(q.exec(rates_015::qtext(statement)), "Apply one sealed v26 statement");
        require(q.prepare("INSERT INTO subathon_migration_history(version,migration_id,"
                          "content_sha256) VALUES (26,?,?)"),
                "Prepare the sealed v26 history row");
        q.addBindValue(rates_015::qtext(acct_012_v26::id));
        q.addBindValue(QByteArray::fromHex(
            QByteArray(acct_012_v26::digest.data(), qsizetype(acct_012_v26::digest.size()))));
        require(q.exec(), "Append the sealed v26 history row");
        require(q.exec("PRAGMA foreign_key_check") && !q.next(), "No foreign key violation");
        require(db.commit(), "Commit the v26 build");
    }
    QSqlDatabase::removeDatabase(name);
}

// The v1-v26 history plus (27, id, digest).
inline subathon::server::SqlRows history27() {
    auto rows = acct_012_v26::history26();
    rows.append(
        {s3::integer(27), rates_015::qtext(id),
         s3::blob(QByteArray::fromHex(QByteArray(digest.data(), qsizetype(digest.size()))))});
    return rows;
}
} // namespace access_001a_v27
