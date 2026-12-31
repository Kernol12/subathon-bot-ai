// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #738, data only: three synthetic steps of catalog format 2, which start at version 1. The two
// executables of storage-035-format share them for their raw stores, and the fixture list
// (successor_fixture_entries.inc) for its entries. Digests, prefixes and seals are derived by a
// separate script from migration-catalog-v1.md and sqlite-successor-catalog-v1.md §§4, 5 and 8a.
#include "../successor_fixture_digests.hpp"

namespace storage_035_format2 {
using subathon::server::detail::V23SchemaObject;
using subathon::server::detail::V23StepData;
using Sql = std::string_view;

// tests/fixtures/migration_catalog_vectors.json, metadata_sql.
inline constexpr Sql header_ddl =
    "CREATE TABLE subathon_catalog(singleton INTEGER PRIMARY KEY, catalog_format INTEGER NOT "
    "NULL, store_identity TEXT NOT NULL)";
inline constexpr Sql history_ddl =
    "CREATE TABLE subathon_migration_history(version INTEGER PRIMARY KEY, migration_id TEXT NOT "
    "NULL UNIQUE, content_sha256 BLOB NOT NULL)";

inline constexpr Sql sql_1[]{
    "CREATE TABLE fixture_clock(id INTEGER PRIMARY KEY, main_ms INTEGER NOT NULL, grace_ms "
    "INTEGER NOT NULL)",
    "CREATE TABLE fixture_evidence(id INTEGER PRIMARY KEY, body BLOB NOT NULL)"};
inline constexpr Sql sql_2[]{storage_035_fixture::fixture_a_table};
inline constexpr Sql sql_3[]{storage_035_fixture::fixture_b_table,
                             storage_035_fixture::fixture_b_index};

inline constexpr V23SchemaObject header_table{"table", "subathon_catalog", "subathon_catalog",
                                              header_ddl};
inline constexpr V23SchemaObject history_table{"table", "subathon_migration_history",
                                               "subathon_migration_history", history_ddl};
inline constexpr V23SchemaObject history_index{"index",
                                               "sqlite_autoindex_subathon_migration_history_1",
                                               "subathon_migration_history", std::nullopt};
inline constexpr V23SchemaObject clock_table{"table", "fixture_clock", "fixture_clock", sql_1[0]};
inline constexpr V23SchemaObject evidence_table{"table", "fixture_evidence", "fixture_evidence",
                                                sql_1[1]};
inline constexpr auto a_table = storage_035_fixture::fixture_a_object;
inline constexpr auto b_table = storage_035_fixture::fixture_b_objects[0];
inline constexpr auto b_index = storage_035_fixture::fixture_b_objects[1];

// The full projection after each step, in the catalog's order.
inline constexpr V23SchemaObject objects_1[]{history_index, clock_table, evidence_table,
                                             header_table, history_table};
inline constexpr V23SchemaObject objects_2[]{history_index, clock_table,  evidence_table,
                                             a_table,       header_table, history_table};
inline constexpr V23SchemaObject objects_3[]{b_index, history_index, clock_table,  evidence_table,
                                             a_table, b_table,       header_table, history_table};

inline constexpr V23StepData steps[]{
    {1, "fixture-clock-v1", sql_1, objects_1,
     "b695b05efd124d90a0d363729e2bba895119aecc990b8b531dd60df8e7018c6c",
     "984aa4015955d9961c38576aa63460385c7748b06c808cd941a72b82da99c1f2"},
    {2, storage_035_fixture::fixture_a_id, sql_2, objects_2,
     "205b3e23597ddda49287d24886966d982f46c43e40bbb845c758b7ab12fa403d",
     "3a6771cdb374fbd0c4cd8bcdbc4a4d5f8add49925551ed11ae7042c75eb656a0"},
    {3, storage_035_fixture::fixture_b_id, sql_3, objects_3,
     "b53cb1d8f9b3359591b7cd67841962cb5815940a016a40bf0f2b41a88c90f3ed",
     "d45e096c0e68cc58a0e20fd36acedb4b76aa5d780bf72a5dc8ae1c82eb78e824"}};
} // namespace storage_035_format2
