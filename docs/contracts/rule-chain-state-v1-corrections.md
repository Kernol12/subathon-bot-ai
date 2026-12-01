# Durable rule-chain state — numbered corrections from later tasks

Corrections to [rule-chain-state-v1.md](rule-chain-state-v1.md) (RULES-007, [#776](https://github.com/Kernol12/subathon-bot-ai/issues/776))
that later tasks make. This file exists because the contract would exceed 300 lines with them. Each
correction is numbered after the contract's own [1]–[64] and is reviewed in the owning task's packet.

## [65] — §6 step 1 and `advance()` at the v26 head (730.6)

Owner: SESSION-016 [#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), Tier A, in its v26 re-pin packet
([credential-removal-repin-v26.md](credential-removal-repin-v26.md), D15–D17). Advisor decision 730.6, option (A).
Bound to main `28124ac0`.

**Problem.** `startup_scope` (`server/src/rule_chain_host.cpp:56–58`) refuses `unsupported_version` unless
`verified_rules007` holds **and** the RULES-007 entry is the successor list's last entry (`rules007_step().last`,
`:41–52`). Once #730 appends v26 to the production list, no production store passes: at head 26
`verified_rules007` is false, and at head 25 the RULES-007 entry is no longer last. `advance()` (`:81–86`)
hands the port the v25 step whatever the head is. No CI row shows this, because every rules_007
executable compiles its own `fixture-` list (K18–K20 in [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md)).

**§6 step 1, old:**

> 1. vN is recognized (R1) and inspection reports current. Otherwise the host refuses and writes nothing.

**§6 step 1, new:**

> 1. The verified head is in the exact set `verified_rules007 || verified_v26` and is the successor list's last entry
>    [65]. Otherwise the host refuses (`unsupported_version`) and writes nothing. Each later step appends its own witness.

- **Exact set, never a range.** The set is written as named witnesses, never as "any head ≥ 25" or
  "any later head". This follows the sibling rule in
  [rate-sync-codecs-v1.md:96](rate-sync-codecs-v1.md): "exact heads only; a later step that keeps the
  relation appends its own exact head in its own change". RATES-016 applied that rule in the same way
  (I016A-1, PR #1030). A later successor step adds its own witness to this set in its own change.
- **Current-head boundary kept (776.93).** The verified head must also be the version of the list's
  last entry. So a store whose head is in the set but is not current (head 25 under a v26 binary)
  still refuses. The rest of 776.93 is unchanged: any chain row, restore marker, clearance or
  pending intake gives `unavailable`, and the session only reads and is rolled back.
- **Fixture builds.** In a rules_007 fixture build the list ends at fixture vN (v25), and
  `verified_v26` never holds. Step 1 therefore behaves exactly as today there, and no rules_007 row changes.
- **Header comment.** `server/include/subathon/server/rule_chain_state.hpp:257–261` ("unless the head
  is the current RULES-007 head") is updated in #730's implementation to name the exact set.

**`advance()`, new.** `advance()` keeps its §3.4 role: the vN step goes through the shared successor
mechanism. First it reads the verified head, in an owner-thread session that it rolls back, as `start()`
does. Then:

| Verified head under the binary's list | `advance()` | Writes |
| --- | --- | --- |
| In the set and the list's last entry. (a) Head 26 under a v26 binary; head 25 under a list that ends at v25 | Calls the port. #943's guarded advance is verify-only at N (A3; §8 row 2): it applies no step, appends no history row, and the writer stays open. Returns the port's result (`none`) | None |
| In the set but not the last entry. (b) Head 25 under a v26 binary | Refuses `unsupported_version` without calling the port. It reapplies no step, and v26 is not applied by the RULES-007 host. Advancing past its own head is the mechanism owner's job (#943 production advance under OPS-02, #855) | None |
| Below the set (23, 24) | Unchanged. The port's guarded advance applies every entry above the head, in version order (A3) | As today |

Any recognition, drift or admission refusal of the mechanism stays typed and writes nothing (#943 §7,
A3). The production entry's gate (#943 §8 [C2], `resource_limit` until 609.16 and #855) is unchanged.
The tests reach the real admission through the testing friend, as `FakeSuccessorCatalog` does.

**Tests-stage rows.** These run in #730's tests stage, in an executable that links the **production**
successor list (no `SUBATHON_SUCCESSOR_FIXTURE_CATALOG`). Each row compares the main-file digest and
WAL before and after.

| Row | Store under the v26 production list | Expected |
| --- | --- | --- |
| T730-1 | Head 26, empty chain state, advanced from v23 and reopened | `start()` returns `none`; nothing written |
| T730-2 | Head 25, built as in D9 (776.95 pattern) | `start()` returns `unsupported_version`; nothing written |
| T730-3 | Head 26 with one seeded `subathon_rule_chain_roots` row | `start()` returns `unavailable` (776.93); nothing written |
| T730-4 | Head 26, `advance()` with the testing-friend port | `none`; report `applied` 0; history unchanged; writer open; nothing written |
| T730-5 | Head 25, `advance()` with a recording port | `unsupported_version`; the port is not called (no admission, no completion); history ends at 25; nothing written |
