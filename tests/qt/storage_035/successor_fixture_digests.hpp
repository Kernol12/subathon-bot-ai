// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Data only (contract r5 §8 B4): the fixture entries' identities, statements and objects,
// included by the fixture list (successor_fixture_entries.inc) and read by the suite (E16, E34)
// and the fixture variants. Digests and prefixes are script-derived (B5).
#include "v23_executor/step_data.hpp"

namespace storage_035_fixture {

inline constexpr auto fixture_a_id = "fixture-successor-a-v1";
inline constexpr auto fixture_a_digest =
    "1fdd4dcc34488e661e91f807ed7752deaad64404c5551d52608eba088895edbb";
inline constexpr auto fixture_a_prefix =
    "da974af17a9908680fdbbe925fb69ef13ee3cf0d6e73d15a63c9aa505f117866";

inline constexpr auto fixture_b_id = "fixture-successor-b'quoted'%3-v1";
inline constexpr auto fixture_b_digest =
    "19708887f1abaf4ba5fec34241da4ba95c952cf0f86238e1e597bcba9b861bb5";
inline constexpr auto fixture_b_prefix =
    "cfba2164da5a1c2ea68d2d25dbfeea814981fcee7b70829b5d104fd18db86050";

// Every fixture DDL statement is at most 187 bytes (B2); each creates one object.
inline constexpr std::string_view fixture_a_table =
    "CREATE TABLE fixture_successor_a(id INTEGER PRIMARY KEY, label TEXT NOT NULL)";
inline constexpr std::string_view fixture_b_table =
    "CREATE TABLE fixture_successor_b(id INTEGER PRIMARY KEY, "
    "a_id INTEGER NOT NULL REFERENCES fixture_successor_a(id))";
inline constexpr std::string_view fixture_b_index =
    "CREATE INDEX fixture_successor_b_a ON fixture_successor_b(a_id)";
using Object = subathon::server::detail::V23SchemaObject;
inline constexpr Object fixture_a_object{"table", "fixture_successor_a", "fixture_successor_a",
                                         fixture_a_table};
inline constexpr Object fixture_b_objects[]{
    {"table", "fixture_successor_b", "fixture_successor_b", fixture_b_table},
    {"index", "fixture_successor_b_a", "fixture_successor_b", fixture_b_index}};

} // namespace storage_035_fixture
