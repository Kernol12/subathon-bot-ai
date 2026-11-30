// SPDX-License-Identifier: GPL-3.0-or-later
// Tests-stage stand-in for sqlite_successor_entries.cpp (contract r5 §8 B1-B3, 943.5): the
// same two strong external definitions and the same macro switch. Built without the macro it
// is the archive storage_035_entries_stub; server_storage_035_fixture compiles it with the
// macro ahead of that archive, so its link is B3's member-selection check (E32 vs E00).
#include "sqlite_successor_catalog.hpp"

#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
#include "successor_fixture_entries.inc"
#endif

namespace subathon::server::detail {
#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
const SuccessorCatalog &sqlite_successor_catalog() noexcept { return fixture_successor_catalog(); }
#else
namespace {
// Poisoned sentinel (943.7): no real or fixture list holds this ID.
constexpr SuccessorEntry sentinel{0, "stub-not-implemented", {}, {}, {}, {}};
const SuccessorCatalog stub_catalog{{&sentinel, 1}, {}};
} // namespace
const SuccessorCatalog &sqlite_successor_catalog() noexcept { return stub_catalog; }
#endif

// Stub: the L4 literal check belongs to the implementation; it refuses every list.
bool check_successor_literals(const SuccessorCatalog &) noexcept { return false; }

} // namespace subathon::server::detail
