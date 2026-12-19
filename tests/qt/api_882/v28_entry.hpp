// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// API-882 (#882) v28 entry (docs/contracts/connector-intake-holds-v1.md §1 (d), §4; successor
// catalog K17) as independent test literals. The author's script (evidence derive_v28.py) took the
// projection and history from real stopped stores (empty v23, built v26, fresh v27) and the §4
// statements from the contract text, and derived the digest, prefix and seals with the §4, §5 and
// FS6 formulas of sqlite-successor-catalog-v1.md, after the same script reproduced the shipped v27
// digest, prefix and seals; never from a build of the v28 leaf.
#include "../access_001a/v27_entry.hpp"

namespace api_882_v28 {
namespace s3 = storage_003_fixture;
namespace sd = subathon::server::detail;

inline constexpr std::string_view id = "connector-intake-holds-v1";
inline constexpr std::string_view digest =
    "37393d14150f9891ec0418a2af4301499e0b6be9139cabe2a63dfa36191976f4";
inline constexpr std::string_view prefix =
    "6598fc36dd4d996b563f96570b613705f2e65877985f176af61433c5192faec1";
// §4: versions 28, ID bytes 55 (unchanged), objects 357 + 7, manifest 2,801,882 + 195,442.
// §5 at h = 23: statements 48 + (4 + 2), width 3,564 (the v28 statements are 2,656 bytes at
// most), rows 2,045 - (357 + 27 + 3) + 364 + (364 + 28 + 3), value bytes 2,757,373.
inline constexpr sd::SealedSuccessorLimits seal{{28, 55, 364, 2'997'324},
                                                {54, 3'564, 2'417, 2'757'373}};
// FS6 at N = 28: statements 213 + (4 + 1), width 8,804, rows 2 + (364 + 28 + 3), value bytes
// 23 + 427,743.
inline constexpr sd::SuccessorAllowance fresh{218, 8'804, 397, 427'766};
// The v28 step adds 7 schema objects: two tables, three autoindexes (the holds primary key and
// UNIQUE(receipt_id), the registry primary key) and the two named partial indexes.
inline constexpr qsizetype objects = 7;
inline constexpr std::string_view tables[]{"subathon_intake_holds", "subathon_intake_payment_keys"};
inline constexpr std::string_view indexes[]{"subathon_intake_hold_identity",
                                            "subathon_intake_hold_budget"};
inline constexpr std::string_view autoindexes[]{"sqlite_autoindex_subathon_intake_holds_1",
                                                "sqlite_autoindex_subathon_intake_holds_2",
                                                "sqlite_autoindex_subathon_intake_payment_keys_1"};
inline bool v28_table(const QString &table) {
    for (const auto name : tables)
        if (table == rates_015::qtext(name))
            return true;
    return false;
}
// The contract's §4 block, statement for statement: the text before each ';' that ends a line.
// clang-format off
inline constexpr std::string_view statements[]{
    R"sql(CREATE TABLE subathon_intake_holds(
 installation BLOB NOT NULL, provider BLOB NOT NULL, account BLOB NOT NULL, stream BLOB NOT NULL,
 intake_ref BLOB NOT NULL CHECK(typeof(intake_ref)='blob' AND length(intake_ref) BETWEEN 1 AND 4096),
 reason INTEGER NOT NULL CHECK(typeof(reason)='integer' AND reason IN (0,1)),
 receipt_id BLOB REFERENCES subathon_receipts(receipt_id),
 origin_provider BLOB, origin_account BLOB, identifier_namespace BLOB, opaque_id BLOB, payment_namespace BLOB, payment_opaque_id BLOB,
 arrival_ms INTEGER, connection_ref BLOB,
 configuration_ref BLOB REFERENCES subathon_retained_configurations(reference), modifier_context_ref BLOB REFERENCES subathon_retained_contexts(reference),
 currency BLOB, amount_length INTEGER, amount_head BLOB, amount_sha256 BLOB,
 PRIMARY KEY(installation,provider,account,stream,intake_ref), UNIQUE(receipt_id),
 FOREIGN KEY(installation,provider,account,stream) REFERENCES subathon_intake_sources(installation,provider,account,stream),
 CHECK((payment_namespace IS NULL AND payment_opaque_id IS NULL) OR
  (typeof(payment_namespace)='blob' AND length(payment_namespace) BETWEEN 1 AND 4096 AND
   typeof(payment_opaque_id)='blob' AND length(payment_opaque_id) BETWEEN 1 AND 4096)),
 CHECK((reason=0 AND typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000'
   AND origin_provider IS NULL AND origin_account IS NULL AND identifier_namespace IS NULL AND opaque_id IS NULL AND payment_namespace IS NULL
   AND arrival_ms IS NULL AND connection_ref IS NULL AND configuration_ref IS NULL AND modifier_context_ref IS NULL AND currency IS NULL
   AND amount_length IS NULL AND amount_head IS NULL AND amount_sha256 IS NULL) OR
  (reason=1 AND receipt_id IS NULL
   AND typeof(origin_provider)='blob' AND length(origin_provider) BETWEEN 1 AND 4096 AND typeof(origin_account)='blob'
   AND length(origin_account) BETWEEN 1 AND 4096 AND typeof(identifier_namespace)='blob'
   AND length(identifier_namespace) BETWEEN 1 AND 4096 AND typeof(opaque_id)='blob' AND length(opaque_id) BETWEEN 1 AND 4096
   AND typeof(arrival_ms)='integer' AND typeof(connection_ref)='blob' AND length(connection_ref)<=4096
   AND typeof(configuration_ref)='blob' AND length(configuration_ref) BETWEEN 1 AND 4096 AND typeof(modifier_context_ref)='blob'
   AND length(modifier_context_ref) BETWEEN 1 AND 4096 AND typeof(currency)='blob' AND length(currency) BETWEEN 1 AND 4096
   AND typeof(amount_length)='integer' AND amount_length BETWEEN 1 AND 262144
   AND typeof(amount_head)='blob' AND length(amount_head)=min(amount_length,512)
   AND typeof(amount_sha256)='blob' AND length(amount_sha256)=32))))sql",
    R"sql(CREATE UNIQUE INDEX subathon_intake_hold_identity ON subathon_intake_holds(
  origin_provider,origin_account,identifier_namespace,opaque_id) WHERE reason=1)sql",
    R"sql(CREATE INDEX subathon_intake_hold_budget ON subathon_intake_holds(installation,provider,account,stream) WHERE reason=1)sql",
    R"sql(CREATE TABLE subathon_intake_payment_keys(
 origin_provider BLOB NOT NULL CHECK(typeof(origin_provider)='blob' AND length(origin_provider) BETWEEN 1 AND 4096),
 origin_account BLOB NOT NULL CHECK(typeof(origin_account)='blob' AND length(origin_account) BETWEEN 1 AND 4096),
 payment_namespace BLOB NOT NULL CHECK(typeof(payment_namespace)='blob' AND length(payment_namespace) BETWEEN 1 AND 4096),
 payment_opaque_id BLOB NOT NULL CHECK(typeof(payment_opaque_id)='blob' AND length(payment_opaque_id) BETWEEN 1 AND 4096),
 receipt_id BLOB REFERENCES subathon_receipts(receipt_id),
 installation BLOB, provider BLOB, account BLOB, stream BLOB, intake_ref BLOB,
 PRIMARY KEY(origin_provider,origin_account,payment_namespace,payment_opaque_id),
 FOREIGN KEY(installation,provider,account,stream,intake_ref)
   REFERENCES subathon_intake_holds(installation,provider,account,stream,intake_ref),
 CHECK((typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000'
   AND installation IS NULL AND provider IS NULL AND account IS NULL AND stream IS NULL AND intake_ref IS NULL) OR
  (receipt_id IS NULL AND installation IS NOT NULL AND provider IS NOT NULL AND account IS NOT NULL AND stream IS NOT NULL AND intake_ref IS NOT NULL))))sql",
};
// clang-format on

// 776.95 at v28: the sealed v27 head, built on a stopped built-v26 store outside the writer from
// the production v27 entry's statements (access_001a A1 holds that entry to its independent
// digest) and its sealed history row, in one transaction with foreign keys on and every
// constraint checked. Each user reopens the result through the shipped writer.
inline void build_v27(const s3::DisposableFile &stopped_v26) {
    using qt_test_support::require;
    namespace v27 = access_001a_v27;
    const auto &entries = sd::sqlite_successor_catalog().entries;
    require(entries.size() >= 4 && entries[3].version == 27 && entries[3].id == v27::id &&
                entries[3].step_sha256_hex == v27::digest,
            "The production list's fourth entry is ACCESS-001a's sealed v27");
    const auto name = QStringLiteral("api_882_build_v27");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(stopped_v26.path());
        require(db.open(), "Open the stopped v26 store");
        QSqlQuery q(db);
        require(q.exec("PRAGMA foreign_keys=ON") && db.transaction(), "Begin the v27 build");
        for (const auto statement : entries[3].statements)
            require(q.exec(rates_015::qtext(statement)), "Apply one sealed v27 statement");
        require(q.prepare("INSERT INTO subathon_migration_history(version,migration_id,"
                          "content_sha256) VALUES (27,?,?)"),
                "Prepare the sealed v27 history row");
        q.addBindValue(rates_015::qtext(v27::id));
        q.addBindValue(
            QByteArray::fromHex(QByteArray(v27::digest.data(), qsizetype(v27::digest.size()))));
        require(q.exec(), "Append the sealed v27 history row");
        require(q.exec("PRAGMA foreign_key_check") && !q.next(), "No foreign key violation");
        require(db.commit(), "Commit the v27 build");
    }
    QSqlDatabase::removeDatabase(name);
}

// The v1-v27 history plus (28, id, digest).
inline subathon::server::SqlRows history28() {
    auto rows = access_001a_v27::history27();
    rows.append(
        {s3::integer(28), rates_015::qtext(id),
         s3::blob(QByteArray::fromHex(QByteArray(digest.data(), qsizetype(digest.size()))))});
    return rows;
}
} // namespace api_882_v28
