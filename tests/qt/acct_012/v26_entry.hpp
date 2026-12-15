// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// ACCT-012 (#1046) v26 entry (docs/contracts/sqlite-contributions-v1.md C1046-L, advisor 1046.14)
// as independent test literals. The author's probe derives them from the shipped v1-v25 literals
// and the C1046-L DDL with the §5 and FS6 formulas of sqlite-successor-catalog-v1.md, after the
// same probe reproduced the shipped N = 25 seals; never from a build of the v26 leaf. Shared by
// storage-035, storage-021, RATES-015/016 and the ACCT-012 suites.
#include "../rules_007/successor/rule_chain_vn_ddl.hpp"
#include "../rules_007/v25_entry.hpp"

#include <QSqlDatabase>
#include <QSqlQuery>

namespace acct_012_v26 {
namespace s3 = storage_003_fixture;
namespace sd = subathon::server::detail;

inline constexpr std::string_view id = "contribution-settlement-admission-v1";
inline constexpr std::string_view digest =
    "2a7009e5e3c586d44c409550d6c756455dae75d8eedd8501d6e0edb5dcbe3d9a";
inline constexpr std::string_view prefix =
    "3d80a364d8bb6f7f5a3d6c488ca43f7e6f4cc2557cae3aacfc4a2a6fb7b977e3";
inline constexpr sd::SealedSuccessorLimits seal{{26, 55, 346, 2'610'902},
                                                {41, 3'564, 1'676, 1'898'879}};
// FS6 at N = 26: statements 4 + 3 + (168 + 26) + 6, width 8,804, rows 2 + (346 + 26 + 3),
// value bytes 23 + 405,839.
inline constexpr sd::SuccessorAllowance fresh{207, 8'804, 377, 405'862};
// The v26 step adds 8 schema objects: four side tables and their primary-key autoindexes.
inline constexpr qsizetype objects = 8;
inline constexpr std::string_view tables[]{
    "subathon_contribution_settlements", "subathon_observation_settlements",
    "subathon_plan_revision_settlements", "subathon_app_contribution_settlements"};
inline bool v26_table(const QString &table) {
    for (const auto name : tables)
        if (table == rates_015::qtext(name))
            return true;
    return false;
}

// 776.95 (K17): the sealed v25 head, built on a stopped built-v24 store outside the writer from
// RULES-007's statements (the drift gate keeps them equal to the production v25 entry) and its
// sealed history row, in one transaction with foreign keys on and every constraint checked.
// Since v26 the production advance no longer stops at 25, so each user reopens the result
// through the shipped writer, whose recognition (L6) checks it against the compiled list.
inline void build_v25(const s3::DisposableFile &stopped_v24) {
    using qt_test_support::require;
    const auto name = QStringLiteral("acct_012_build_v25");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(stopped_v24.path());
        require(db.open(), "Open the stopped v24 store");
        QSqlQuery q(db);
        require(q.exec("PRAGMA foreign_keys=ON") && db.transaction(), "Begin the v25 build");
        for (const auto statement : rules_007_successor::vn_statements)
            require(q.exec(rates_015::qtext(statement)), "Apply one sealed v25 statement");
        require(q.prepare("INSERT INTO subathon_migration_history(version,migration_id,"
                          "content_sha256) VALUES (25,?,?)"),
                "Prepare the sealed v25 history row");
        q.addBindValue(rates_015::qtext(rules_007_v25::id));
        q.addBindValue(QByteArray::fromHex(
            QByteArray(rules_007_v25::digest.data(), qsizetype(rules_007_v25::digest.size()))));
        require(q.exec(), "Append the sealed v25 history row");
        require(q.exec("PRAGMA foreign_key_check") && !q.next(), "No foreign key violation");
        require(db.commit(), "Commit the v25 build");
    }
    QSqlDatabase::removeDatabase(name);
}

// The v1-v25 history plus (26, id, digest).
inline subathon::server::SqlRows history26() {
    auto rows = rules_007_v25::history25();
    rows.append(
        {s3::integer(26), rates_015::qtext(id),
         s3::blob(QByteArray::fromHex(QByteArray(digest.data(), qsizetype(digest.size()))))});
    return rows;
}
} // namespace acct_012_v26
