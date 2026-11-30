// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Data only (contract r5 §8 B4): the two fixture entries' identities. The fixture
// list (successor_fixture_entries.inc) includes this header; the suite reads it for
// E16 and E34 without compiling the list. Digests and prefixes are derived by the
// test author's script from the shipped v1-v23 literals (B5), never by a run.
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

} // namespace storage_035_fixture
