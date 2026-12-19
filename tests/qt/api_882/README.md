# API-882 connector intake review holds

Tests for [connector-intake-holds-v1.md](../../../docs/contracts/connector-intake-holds-v1.md) and its
[order file](../../../docs/contracts/connector-intake-holds-v1-order.md) (#882). Expected values
come from the contract, the order file, PR #1155's examples table, K17 and the advisor rulings,
never from a run of the code.

## Running

The suites build only with `SUBATHON_BUILD_API_882_TESTS=ON` in the
`sqlite-reference-capture-debug` tree (the CI qt job turns it on). Label `api-882`:

```sh
cmake --preset sqlite-reference-capture-debug -DSUBATHON_BUILD_API_882_TESTS=ON
cmake --build --preset sqlite-reference-capture-debug
ctest --preset sqlite-reference-capture-debug -L api-882
```

## Files

| File | Rows |
| --- | --- |
| `v28_entry.hpp` | The §4 statements as independent literals, the v28 digest, prefix and sealed and fresh budgets (derived by script from the contract text, not from the code) |
| `step_tests.cpp` | Step v28: S1–S4, S6 (catalog entry, fresh store, W1, head gates, forged row, one past the list), U1 and U3 (upgrade of a v27 store); since #963 they follow head N = 29, and the #963 rows M1 and M2 pin the v29 tail (`../twitch_001/v29_entry.hpp`) |
| `fixture.hpp` | api_006's intake fixture on the production fresh head (`Holds`; `Holds::Below` keeps api_006's default store below 28), whole-row builders for both tables, storage-level managed arrivals (api_036 shape), lanes, catch-up, seeding |
| `repeat_tests.cpp` | Half 1: R1–R16, E3, E8, E10–E13b, E17, E18, K1, U2; B2 |
| `overflow_tests.cpp` | Half 2: O1–O15c, C1–C4, E9, E13, E14a–E14i; B3 |
| `order_tests.cpp` | Key ownership and order: P1–P8, P11, P12, L1–L9, L11–L17 |
| `sweep_tests.cpp` | Refusal sweep: every `ManagedKind` × `IntakeAdmission` cell on both entry points, `HoldReason` both values and empty, every H4/H6/H7 refusal per entry point of lists A–C |

Below head 28 (CD-4, owner DV = A): B2 and B3 expect `unavailable` with no write. B1 is the
api_006 suites themselves; their one row that sends a CD-4 input (`exactReceiptIdentityAndUnprovedOverlap`)
runs on the production head with unchanged assertions (882.15). P9, P10, P13 and L10 need a
receipt an earlier release wrote below 28 and go to #882's follow-up (owner DW = A, 7785606413):
"The four tests must be done before any database from an older version is upgraded, and before
the first real subathon at the latest."

## Conventions

- "Hold r" and "hold o" are `IntakeResult::hold` equal to `repeated_payment_reference` and
  `numeric_overflow`. Hold and registry tables are compared whole, ordered by key.
- "No write" compares five counted tables (holds, registry, receipts, attempts, entries) before
  and after the row's own input. A table that does not exist reads -1.
- Attempt and credit checks are relative to the state before the row's own input.
- A row's state steps are named "Given …" or carry the state row's name (R1, R2, O1).
- O12 follows correction CD-6 (882.10): the scope refusal reports `conflict`; its twin
  (identity inside the scope, same start) is held, which pins the `conflict` to the scope check.

## Author readings

Provisional readings (882.10): each is a named review check and changes no expected value.

- E3: the fixture's `Item` has no provider-label field; B's other label is carried in its
  normalized observation only.
- E12: A and H arrive in one catch-up page; A at 12 registers the reference first.
- E14f: the audit-only `held` is the receipt unit's return, which the page route does not
  report; the row checks the writes and Inspect's empty hold.
- O11: `AmountOverflow` has no `before_commit` route; the veto runs on the overflowing `Item`'s
  receipt phase.
- L5, L7, L13: "a policy revision makes that lane non-primary" is the new-only handoff to O′
  (`policy_tests.cpp:1027–1044`).
- L6: the cut moved past I is O's profile answering `BeforeCut` (the #1348 outside-profile seam).
- U2 (accepted by 882.10): the pre-upgrade receipt P is written through
  `SqliteReceiptRepository` on the intake fixture's store, so P has no registry row. That is
  the post-upgrade state U1 pins: `step_tests.cpp:419` upgrades a real v27 store with such
  receipts to v29 (since #963) and requires zero rows in both v28 tables and the v29 table.
- P3, P7, P12: G's identity uses the storage-level namespace so a managed arrival can name it;
  P12's managed arrival carries the fixture's ordinary amount.
