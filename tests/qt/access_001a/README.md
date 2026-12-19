# ACCESS-001a v27 migration tests

Rows A1–A8 of [identity-storage-v1.md §9](../../../docs/contracts/identity-storage-v1.md)
for [#1387](https://github.com/Kernol12/subathon-bot-ai/issues/1387) (Part 1 under advisor
decision 1387.1). One QtTest method per row, on real SQLite. Expected values come from the
contract, never from a run.

| Method | Row | What it checks |
| --- | --- | --- |
| `a1_production_entry_is_v27` | A1 | The list's fourth entry: version, ID, digest, prefix and the five statements |
| `a2_fresh_store_at_27` | A2 | Fresh store at N: history 1–N, each table's stored SQL, the six autoindexes |
| `a3_v26_advances_to_27` | A3 | A built v26 store advances once to N; earlier objects unchanged; v27 objects equal the fresh store's |
| `a4_table_shapes` | A4 | Columns, autoindexes and foreign keys of the five tables |
| `a5_constraints` | A5 | One accepted row per table; each CHECK, key and foreign key refuses a row that breaks only it |
| `a6_exact_head_gates` | A6 | `routed_successor`, `rate_sync_relation`, `settlement_carriers` and the exact witnesses at a built 26, a built 27 and N |
| `a7_rule_chain_host_head` | A7 | RULES-007 `start()`: `unsupported_version` at a built 26, `none` at N |
| `a8_recognition_charge` | A8 | Recognition: 391 rows at a built 27; 399 rows at N, every field within its cap |

**Stores.** The fresh store comes from the production fresh-store entry on an empty file.
The v26 store is built outside the writer (776.95): the empty-v22 route of
`storage_035/w1_heads.hpp`, the private v23 rebuild, then `build_v24`, `build_v25` and
`build_v26` on the stopped file. The v27 store is the v26 store plus api_882's `build_v27`,
and the v28 store the v27 store plus #963's `build_v28` (twitch_001/v29_entry.hpp).
No donor is needed.

**Head N.** The production head N is 29 since #963 (K17; it was 28 since #882, advisor
decision 882.11). A1 checks the v27 entry by its index, and api_882's M1 pins the v29 tail.
Head-27 and head-28 coverage stays through the built v27 and v28 stores.

**Comparisons.** SQL text, names and version tokens are compared whole. Each compared name has
three near-miss probes (suffix, upper case, empty), and the version has v26 and v28.

**Build and run.** `-DSUBATHON_BUILD_ACCESS_001A_TESTS=ON` on `sqlite-reference-capture-debug`,
then `ctest --preset sqlite-reference-capture-debug -L '^access-001a$'`.

`v27_entry.hpp` holds the v27 literals and `build_v26`, shared with the storage suites whose
pinned production head moved from 26 to 27.
