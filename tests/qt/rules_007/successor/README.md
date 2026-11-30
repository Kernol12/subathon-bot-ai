# RULES-007 fixture successor list

Advisor decision 776.60 on [#776](https://github.com/Kernol12/subathon-bot-ai/issues/776).
The contract basis is `docs/contracts/sqlite-successor-catalog-v1.md`, §8 B2 and B3 as
corrected by K17.

## What is here

- `rule_chain_vn_ddl.hpp` holds fixture vN. It is the intended RULES-007 schema
  (`docs/contracts/rule-chain-state-v1.md` §3), followed by four test-only synthetic owner
  tables (`rules007_*`). The fakes write their state there inside the RULES-007 unit's own
  transaction.
- `successor_fixture_entries.inc` is the list itself. `sqlite_successor_entries.cpp`
  includes it only under `SUBATHON_SUCCESSOR_FIXTURE_CATALOG`. That macro is set only on the
  `rules_007` targets (and on #943's own `server_storage_035_fixture`).
  - It holds one `fixture-` entry, placed by L2 at v23 + 1.
  - Its digest, prefix, limits and allowance are derived in code from shipped data. None is
    a handwritten seal.
  - `successor_fixture_tests.cpp` checks the list against the shipped compiler and against
    SQLite's own schema.

The production list and every production target are unchanged.

## Drift gate (776.60 (3)), recorded at this step

When #776's implementation adds its production successor literal for this schema, a test
asserts that the literal's statements equal `rules_007_successor::vn_statements`: the
non-synthetic statements of fixture vN, in order and byte for byte. The implementation
review and the RULES-007 proof do not close without that test.

Any change to `vn_statements` before then is a test change, reviewed as one.
