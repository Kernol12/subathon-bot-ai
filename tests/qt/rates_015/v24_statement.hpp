// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// RATES-015 (#872) v24 table name and statement, moved unchanged from v24_entry.hpp so that
// the rules_007 fixture list can reuse the reviewed literal without the test fixtures (K19).
#include <string_view>

namespace rates_015 {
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
} // namespace rates_015
