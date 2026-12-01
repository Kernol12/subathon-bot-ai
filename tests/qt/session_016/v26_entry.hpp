// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// SESSION-016 (#730) tests PR1: the v26 entry of docs/contracts/credential-removal-sql-v1.md r2
// (Catalog binding; correction 02 D3-D5) as independent test literals. The statements are the
// contract's DDL block (SHA-256 1a814bb8...6781) split at its two terminal ";\n". The digest,
// prefix and seal come from the author's probe over the shipped v1-v25 literals and that DDL
// (credential-removal-repin-v26.md D14), never from a build. build_v25/build_v26 follow 776.95.
#include "../rules_007/successor/rule_chain_vn_ddl.hpp"
#include "../rules_007/v25_entry.hpp"

namespace session_016_v26 {
namespace s3 = storage_003_fixture;
namespace sd = subathon::server::detail;
using namespace subathon::server;

inline constexpr std::string_view id = "provider-credential-removal-v1";
inline constexpr std::array<std::string_view, 2> statements{
    R"sql(CREATE TABLE subathon_credential_removal_intents(
    installation_ref BLOB NOT NULL REFERENCES subathon_account_installation(installation_ref)
        CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
    intent_ref BLOB NOT NULL CHECK(typeof(intent_ref)='blob' AND length(intent_ref)=25
        AND substr(intent_ref,1,1)=X'01'
        AND substr(intent_ref,18,8) BETWEEN X'0000000000000001' AND X'7FFFFFFFFFFFFFFF'),
    principal_ref BLOB NOT NULL
        CHECK(typeof(principal_ref)='blob' AND length(principal_ref)>0),
    action INTEGER NOT NULL CHECK(typeof(action)='integer' AND action IN (0,1)),
    scope BLOB NOT NULL CHECK(typeof(scope)='blob' AND length(scope) BETWEEN 11 AND 16394),
    selection_ref BLOB NOT NULL CHECK(typeof(selection_ref)='blob' AND length(selection_ref)=25
        AND substr(selection_ref,1,1)=X'02'
        AND substr(selection_ref,18,8) BETWEEN X'0000000000000001' AND X'7FFFFFFFFFFFFFFF'),
    confirmation_ref BLOB CHECK(confirmation_ref IS NULL OR
        (typeof(confirmation_ref)='blob' AND length(confirmation_ref)=25
        AND substr(confirmation_ref,1,1)=X'03'
        AND substr(confirmation_ref,18,8) BETWEEN X'0000000000000001' AND X'7FFFFFFFFFFFFFFF')),
    CHECK((action=0 AND confirmation_ref IS NULL) OR
          (action=1 AND confirmation_ref IS NOT NULL)),
    PRIMARY KEY(installation_ref,intent_ref)
))sql",
    R"sql(CREATE TABLE subathon_credential_removal_audit(
    installation_ref BLOB NOT NULL
        CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
    intent_ref BLOB NOT NULL CHECK(typeof(intent_ref)='blob' AND length(intent_ref)=25),
    authority_ref BLOB NOT NULL
        CHECK(typeof(authority_ref)='blob' AND length(authority_ref) BETWEEN 2 AND 4097
            AND substr(authority_ref,1,1) IN (X'01',X'02',X'03',X'04')),
    accepted_utc_ms INTEGER NOT NULL CHECK(typeof(accepted_utc_ms)='integer'),
    disposition INTEGER NOT NULL CHECK(typeof(disposition)='integer' AND disposition IN (0,1)),
    PRIMARY KEY(installation_ref,intent_ref),
    FOREIGN KEY(installation_ref,intent_ref)
        REFERENCES subathon_credential_removal_intents(installation_ref,intent_ref)
))sql"};
inline constexpr std::string_view intents = "subathon_credential_removal_intents";
inline constexpr std::string_view audit = "subathon_credential_removal_audit";
inline constexpr std::string_view digest =
    "bdeed1cfe9817340010c1ec674c89bfbfd8745cad79b0ffa80aa449f1422f742";
inline constexpr std::string_view prefix =
    "482b1541eaa427b60e6a29dc078883f1e1555d037b6427c36df9bbb519a958c4";
// D4: limits {26, 55, 342, 2,607,624} and allowance {39, 3,564, 1,668, 1,890,755} at N = 26.
inline constexpr sd::SealedSuccessorLimits seal{{26, 55, 342, 2'607'624},
                                                {39, 3'564, 1'668, 1'890'755}};
// D5: the writer recognition charge at 26 {attempts, sql bytes, rows, cells, value bytes}.
inline constexpr std::array<qsizetype, 5> recognition{10, 1009, 375, 4301, 401'875};

inline QByteArray raw(std::string_view hex) {
    return QByteArray::fromHex(QByteArray(hex.data(), qsizetype(hex.size())));
}

// The v1-v25 history plus (26, id, digest).
inline SqlRows history26() {
    auto rows = rules_007_v25::history25();
    rows.append({s3::integer(26), rates_015::qtext(id), s3::blob(raw(digest))});
    return rows;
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
