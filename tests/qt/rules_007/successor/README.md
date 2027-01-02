# RULES-007 fixture successor list

Advisor decision 776.60 on [#776](https://github.com/Kernol12/subathon-bot-ai/issues/776).
The contract basis is `docs/contracts/sqlite-successor-catalog-v1.md`, §8 B2 and B3 as
corrected by K18.

## What is here

- `rule_chain_vn_ddl.hpp` holds fixture vN. It is the intended RULES-007 schema
  (`docs/contracts/rule-chain-state-v1.md` §3), followed by four test-only synthetic owner
  tables (`rules007_*`). The fakes write their state there inside the RULES-007 unit's own
  transaction.

The list of format 1 that stood here (`fixture-rates-v24` and fixture vN at v25, K18 to K20) is
retired (#738, K25). The programs use the list of `../domain`, release 1 and two steps with the
synthetic tables. `../successor_fixture_tests.cpp` still checks these statements against release 1.

The production list and every production target are unchanged.

## DDL choices beyond §3 (I776F-1)

§3 is a table, not DDL text. Through the drift gate, fixture vN becomes the authoritative
encoding of it. These choices go beyond what §3 states, and the drift gate freezes them as
reviewed:

- **Added FKs:**
  - `roots.first_unit_ref` references `units`, DEFERRABLE INITIALLY DEFERRED, because the
    roots row and its first unit commit together.
  - `ends` references `roots`.
  - `cancellations.event_ref` references `events`.
  - `events` references `roots` (`installation_ref, root_ref`), DEFERRABLE INITIALLY DEFERRED.
  - `events.capture_ref` references `captures`, DEFERRABLE INITIALLY DEFERRED.
  - `events.unit_ref` references `units`, DEFERRABLE INITIALLY DEFERRED.
  - `events.receipt_id` references `subathon_receipts`.
  - `units(operation_scope, operation_ref)` references `subathon_app_operations`.
  - `_occurrences.event_ref` references `events`, DEFERRABLE INITIALLY DEFERRED (see the
    occurrence-FK note below).
- **The milestone-cause partial UNIQUE** on `events` is
  `(installation_ref, root_ref, source_unit_ref, occurrence_ref) WHERE cause_kind=1`. It
  leaves out `occurrence_ordinal`. That is stricter, and equivalent on valid data given the
  `_occurrences` primary key.
- **The occurrence FK checks only that the event exists** (`_occurrences.event_ref` →
  `events`). The RULES-007 owner code must verify that the event's milestone cause matches the
  occurrence: the same source unit, occurrence and ordinal. That invariant is also what makes
  the milestone index above equivalent without the ordinal (V776F-4).
- **"Rows are insert-only" (§3) is not enforced in the DDL.** There are no triggers. The
  RULES-007 owner code must enforce it.

## Drift gate (776.60 (3)), recorded at this step

When #776's implementation adds its production successor literal for this schema, a test
asserts that the literal's statements equal `rules_007_successor::vn_statements`: the
non-synthetic statements of fixture vN, in order and byte for byte. The implementation
review and the RULES-007 proof do not close without that test.

Any change to `vn_statements` before then is a test change, reviewed as one.
