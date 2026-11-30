// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// RATES-015 (#872) tests stage: the v24 successor entry of docs/contracts/
// rate-sync-publication-v1.md r2 ("The v24 step entry") as independent test literals. The
// digest and prefix are re-derived by the author's script over the shipped v23 literals and
// the contract DDL (PR body), never read from a build. Shared by the RATES-015 controls
// (SUBATHON_RATES_015_V24), storage-035 and storage-036-readers.
#include "../storage_035/successor_support.hpp"

namespace rates_015 {
namespace s3 = storage_003_fixture;
namespace sd = subathon::server::detail;
using namespace subathon::server;

inline constexpr std::string_view id = "rate-sync-publications-v1";
inline constexpr std::string_view digest =
    "add365e2e34bca62754db656035a1f0599365809f292bb8fea4a8ea9a5bb8f3a";
inline constexpr std::string_view prefix =
    "de2ac39f12d110fc9d2f1cb8ac61ea23b812c735118e41aef3491573d259dbc7";
inline constexpr std::string_view table = "subathon_rate_sync_publication_occurrences";
// The contract DDL block without its terminal ";\n": 812 UTF-8 bytes; with ";\n" its
// SHA-256 is 3b80b74c3bc798d0450bdfb0fc7210e41fb85e34882493f334e689d0e393a121.
// clang-format off
inline constexpr std::string_view statement = R"sql(CREATE TABLE subathon_rate_sync_publication_occurrences(
    decision_ref BLOB PRIMARY KEY NOT NULL
        REFERENCES subathon_rate_decisions(decision_ref)
        CHECK(typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 256),
    revision_ref BLOB NOT NULL UNIQUE
        REFERENCES subathon_rate_revisions(snapshot_ref)
        CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 256),
    observation_ref BLOB NOT NULL
        REFERENCES subathon_rate_observations(observation_ref)
        CHECK(typeof(observation_ref)='blob' AND length(observation_ref) BETWEEN 1 AND 256),
    format BLOB NOT NULL
        CHECK(typeof(format)='blob' AND length(format) BETWEEN 1 AND 128),
    body BLOB NOT NULL
        CHECK(typeof(body)='blob' AND length(body) BETWEEN 4 AND 32768)
))sql";
// clang-format on

inline QString qtext(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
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
