// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// RATES-015 (#872) tests stage: the v24 successor entry of docs/contracts/
// rate-sync-publication-v1.md r2 ("The v24 step entry") as independent test literals. The
// digest and prefix are re-derived by the author's script over the shipped v23 literals and
// the contract DDL (PR body), never read from a build. Shared by the RATES-015 controls
// (SUBATHON_RATES_015_V24), storage-035 and storage-036-readers.
#include "../storage_035/successor_support.hpp"
#include "v24_statement.hpp"

#include <QSqlDatabase>
#include <QSqlQuery>

namespace rates_015 {
namespace s3 = storage_003_fixture;
namespace sd = subathon::server::detail;
using namespace subathon::server;

inline constexpr std::string_view id = "rate-sync-publications-v1";
inline constexpr std::string_view digest =
    "add365e2e34bca62754db656035a1f0599365809f292bb8fea4a8ea9a5bb8f3a";
inline constexpr std::string_view prefix =
    "de2ac39f12d110fc9d2f1cb8ac61ea23b812c735118e41aef3491573d259dbc7";

inline QString qtext(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

// 776.95 (K17, 872.18): the sealed v24 head, built on a stopped real v23 store outside the writer
// from the sealed v24 statement and its sealed history row, in one transaction with foreign keys
// on and every constraint checked (288.13 seed pattern). Since RULES-007's v25 entry the
// production advance no longer stops at 24, so each user reopens the result through the shipped
// writer, whose recognition (L6) checks the history and catalog against the compiled list.
inline void build_v24(const s3::DisposableFile &stopped_v23) {
    using qt_test_support::require;
    const auto name = QStringLiteral("rates_015_build_v24");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(stopped_v23.path());
        require(db.open(), "Open the stopped v23 store");
        QSqlQuery q(db);
        require(q.exec("PRAGMA foreign_keys=ON") && db.transaction(), "Begin the v24 build");
        require(q.exec(qtext(statement)), "Apply the sealed v24 statement");
        require(q.prepare("INSERT INTO subathon_migration_history(version,migration_id,"
                          "content_sha256) VALUES (24,?,?)"),
                "Prepare the sealed v24 history row");
        q.addBindValue(qtext(id));
        q.addBindValue(QByteArray::fromHex(QByteArray(digest.data(), qsizetype(digest.size()))));
        require(q.exec(), "Append the sealed v24 history row");
        require(q.exec("PRAGMA foreign_key_check") && !q.next(), "No foreign key violation");
        require(db.commit(), "Commit the v24 build");
    }
    QSqlDatabase::removeDatabase(name);
}

// The v1-v23 history plus (24, id, digest).
inline SqlRows history24() {
    auto rows = s3::history23();
    rows.append(
        {s3::integer(24), qtext(id),
         s3::blob(QByteArray::fromHex(QByteArray(digest.data(), qsizetype(digest.size()))))});
    return rows;
}

} // namespace rates_015
