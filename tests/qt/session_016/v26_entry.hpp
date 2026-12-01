// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// SESSION-016 (#730) tests PR1: the v26 entry of docs/contracts/credential-removal-sql-v1.md r2
// (Catalog binding; correction 02 D3-D5) as independent test literals (statements and identity in
// v26_statements.hpp). The seal and recognition charge come from the author's probe over the
// shipped v1-v25 literals and the DDL (credential-removal-repin-v26.md D14), never from a build.
// build_v25/build_v26 follow 776.95.
#include "../rules_007/successor/rule_chain_vn_ddl.hpp"
#include "../rules_007/v25_entry.hpp"
#include "v26_statements.hpp"

namespace session_016_v26 {
namespace s3 = storage_003_fixture;
namespace sd = subathon::server::detail;
using namespace subathon::server;

// D4: limits {26, 55, 342, 2,607,624} and allowance {39, 3,564, 1,668, 1,890,755} at N = 26.
inline constexpr sd::SealedSuccessorLimits seal{{26, 55, 342, 2'607'624},
                                                {39, 3'564, 1'668, 1'890'755}};
// D5: the writer recognition charge at 26 {attempts, sql bytes, rows, cells, value bytes}.
inline constexpr std::array<qsizetype, 5> recognition{10, 1009, 375, 4301, 401'875};

inline QByteArray raw(std::string_view hex) {
    return QByteArray::fromHex(QByteArray(hex.data(), qsizetype(hex.size())));
}

// One sealed step on a stopped store outside the writer, in one transaction with foreign keys
// on and every constraint checked (776.95). Each user reopens the result through the shipped
// writer, whose recognition (L6) checks it against the compiled list.
template <class Statements>
void apply_step(const s3::DisposableFile &stopped, const Statements &sql, qint64 version,
                std::string_view step_id, std::string_view step_digest) {
    using qt_test_support::require;
    const auto name = QStringLiteral("session_016_build_%1").arg(version);
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(stopped.path());
        require(db.open(), "Open the stopped store");
        QSqlQuery q(db);
        require(q.exec("PRAGMA foreign_keys=ON") && db.transaction(), "Begin the step build");
        for (const auto statement : sql)
            require(q.exec(rates_015::qtext(statement)), "Apply one sealed statement");
        require(q.prepare("INSERT INTO subathon_migration_history(version,migration_id,"
                          "content_sha256) VALUES (?,?,?)"),
                "Prepare the sealed history row");
        q.addBindValue(version);
        q.addBindValue(rates_015::qtext(step_id));
        q.addBindValue(raw(step_digest));
        require(q.exec(), "Append the sealed history row");
        require(q.exec("PRAGMA foreign_key_check") && !q.next(), "No foreign key violation");
        require(db.commit(), "Commit the step build");
    }
    QSqlDatabase::removeDatabase(name);
}

// The sealed v25 head on a stopped built-v24 store: RULES-007's statements, which the drift gate
// keeps equal to the production v25 entry, and its sealed history row.
inline void build_v25(const s3::DisposableFile &stopped_v24) {
    apply_step(stopped_v24, rules_007_successor::vn_statements, 25, rules_007_v25::id,
               rules_007_v25::digest);
}
inline void build_v26(const s3::DisposableFile &stopped_v25) {
    apply_step(stopped_v25, statements, 26, id, digest);
}
} // namespace session_016_v26
