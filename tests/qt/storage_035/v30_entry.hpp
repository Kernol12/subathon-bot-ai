// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../twitch_001/v29_entry.hpp"

// #1470. The two statements are #1466 plan lines 20–34. The independent
// derive.py replay checks every prior successor seal before deriving these.
namespace rule_intake_v30 {
namespace sd = subathon::server::detail;
namespace s3 = storage_003_fixture;
inline constexpr std::string_view id = "rule-intake-custody-v1";
inline constexpr std::string_view digest =
    "1a3336d1d6dbf373319fb95d323f3837a3a0fa89ccdeee5db07549f40cf9dcad";
inline constexpr std::string_view prefix =
    "bb718a1ce6c1f9633c7c149c247a4829ccf820deb34be75f7075686b49fbbe17";
// §4 adds 194101 projection bytes and 1107 statement bytes. §5 adds
// 371 schema rows and six inspection rows. FS6 executes 180 DDL statements.
inline constexpr sd::SealedSuccessorLimits seal{{30, 55, 371, 3'386'526},
                                                {61, 3'564, 3'163, 3'620'295}};
inline constexpr sd::SuccessorAllowance fresh{223, 8'804, 406, 434'528};
inline constexpr qsizetype objects = 5;
inline constexpr std::string_view table = "subathon_rule_intake";
// clang-format off
inline constexpr std::string_view statements[]{
    R"sql(CREATE TABLE subathon_rule_intake(
  receipt_id BLOB NOT NULL PRIMARY KEY
    CHECK(typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>zeroblob(8)),
  attempt_ordinal INTEGER NOT NULL CHECK(typeof(attempt_ordinal)='integer' AND attempt_ordinal=1),
  installation BLOB NOT NULL CHECK(typeof(installation)='blob' AND length(installation) BETWEEN 1 AND 4096),
  capture_ref BLOB NOT NULL UNIQUE CHECK(typeof(capture_ref)='blob' AND length(capture_ref) BETWEEN 1 AND 4096),
  phase INTEGER NOT NULL CHECK(typeof(phase)='integer' AND phase BETWEEN 0 AND 4),
  contribution_id BLOB UNIQUE,
  CHECK((phase=0 AND contribution_id IS NULL) OR
        (phase BETWEEN 1 AND 4 AND typeof(contribution_id)='blob' AND length(contribution_id)=8)),
  FOREIGN KEY(receipt_id,attempt_ordinal) REFERENCES subathon_intake_entries(receipt_id,attempt_ordinal),
  FOREIGN KEY(capture_ref) REFERENCES subathon_retained_contexts(reference),
  FOREIGN KEY(contribution_id) REFERENCES subathon_contributions(contribution_id)
))sql",
    R"sql(CREATE INDEX subathon_rule_intake_work ON subathon_rule_intake(installation,phase,receipt_id))sql"};
// clang-format on

inline subathon::server::SqlRows history30() {
    auto rows = twitch_963_v29::history29();
    rows.append(
        {s3::integer(30), rates_015::qtext(id), s3::blob(QByteArray::fromHex(digest.data()))});
    return rows;
}

// Raw readers encode text with t: and SQL NULL with null.
inline QList<QStringList> without_v30(QList<QStringList> rows) {
    const auto n = "t:" + rates_015::qtext(table);
    const QString index = "t:sqlite_autoindex_subathon_rule_intake_";
    const QList<QStringList> expected{
        {"t:index", index + "1", n, "null"},
        {"t:index", index + "2", n, "null"},
        {"t:index", index + "3", n, "null"},
        {"t:index", "t:subathon_rule_intake_work", n, "t:" + rates_015::qtext(statements[1])},
        {"t:table", n, n, "t:" + rates_015::qtext(statements[0])}};
    QList<QStringList> actual;
    for (const auto &r : rows)
        if (r[2] == n)
            actual.append(r);
    qt_test_support::require(actual == expected,
                             "The five custody objects match the exact v30 projection");
    rows.removeIf([&](const QStringList &r) { return r[2] == n; });
    return rows;
}
} // namespace rule_intake_v30
