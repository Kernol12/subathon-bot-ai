// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "v30_entry.hpp"

// #484. Contract §3, MC framing, SC §§4–5 and FS6, independently replayed through v30.
namespace overlay_v31 {
namespace sd = subathon::server::detail;
namespace s3 = storage_003_fixture;
inline constexpr std::string_view id = "overlay-grants-v1";
inline constexpr std::string_view digest =
    "28f12036a1a5f6050007aa2f71423205e7323407365eb6a0b69730b7fee45a4a";
inline constexpr std::string_view prefix =
    "0622d6c4314bb08520e90ba9e2fa50c8174af2e7ba532e61f25460d1703e4656";
inline constexpr sd::SealedSuccessorLimits seal{{31, 55, 375, 3'583'515},
                                                {65, 3'564, 3'543, 4'057'382}};
inline constexpr sd::SuccessorAllowance fresh{226, 8'804, 411, 438'263};
inline constexpr qsizetype objects = 4;
inline constexpr std::string_view tables[]{"subathon_overlay_grants",
                                           "subathon_overlay_grant_audit"};
// clang-format off
inline constexpr std::string_view statements[]{
    R"sql(CREATE TABLE subathon_overlay_grants(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 projection INTEGER NOT NULL CHECK(typeof(projection)='integer' AND projection IN (1,2)),
 generation INTEGER NOT NULL CHECK(typeof(generation)='integer' AND generation>=1),
 digest BLOB NOT NULL CHECK(typeof(digest)='blob' AND length(digest)=32),
 PRIMARY KEY(installation_ref,projection),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql",
    R"sql(CREATE TABLE subathon_overlay_grant_audit(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 projection INTEGER NOT NULL CHECK(typeof(projection)='integer' AND projection IN (1,2)),
 generation INTEGER NOT NULL CHECK(typeof(generation)='integer' AND generation>=1),
 actor_kind TEXT NOT NULL CHECK(typeof(actor_kind)='text' AND actor_kind='local-console'),
 operation TEXT NOT NULL CHECK(typeof(operation)='text' AND ((generation=1 AND operation='create') OR (generation>1 AND operation='replace'))),
 utc_ms INTEGER NOT NULL CHECK(typeof(utc_ms)='integer'),
 PRIMARY KEY(installation_ref,projection,generation),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref)))sql"};
// clang-format on

inline bool owns(const QString &table) {
    return table == rates_015::qtext(tables[0]) || table == rates_015::qtext(tables[1]);
}
inline subathon::server::SqlRows history31() {
    auto rows = rule_intake_v30::history30();
    rows.append(
        {s3::integer(31), rates_015::qtext(id), s3::blob(QByteArray::fromHex(digest.data()))});
    return rows;
}

inline QList<QStringList> without_v31(QList<QStringList> rows) {
    QList<QStringList> actual, expected;
    for (int i : {1, 0}) {
        const auto name = rates_015::qtext(tables[i]);
        expected.append({"t:index", "t:sqlite_autoindex_" + name + "_1", "t:" + name, "null"});
    }
    for (int i : {1, 0}) {
        const auto n = "t:" + rates_015::qtext(tables[i]);
        expected.append({"t:table", n, n, "t:" + rates_015::qtext(statements[i])});
    }
    for (const auto &r : rows)
        if (owns(r[2].mid(2)))
            actual.append(r);
    qt_test_support::require(actual == expected, "Four exact overlay objects");
    rows.removeIf([](const QStringList &r) { return owns(r[2].mid(2)); });
    return rows;
}
} // namespace overlay_v31
