# Provider credential removal storage — correction 02 (v26 re-pin)

SESSION-016 [#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), Tier A, contract re-pin. This file
holds the numbered corrections D1–D14 that move [credential-removal-sql-v1.md](credential-removal-sql-v1.md)
from revision 1 to revision 2. Revision 1 is the frozen contract stage: PR #947 at `cc809e08`,
merged as `8c48abbf`, PR body SHA-256 `14afc3b2d41dc5db9b1c1375e19de2838b7e5e4c240acd6b147810e9e775ede6`
(corrections M1–M13 and C1–C3). The SQL contract keeps the changed values in place, and this
file keeps the list, the reasons and the open questions, so the contract stays under 300 lines.
The [logical contract](credential-removal-logic-v1.md) stays byte-identical (C2).

Bound to protected main `28124ac0b034616c7bb1dcfda8dadf3085a069fb`. Tags L, K, A, E and § name
the merged [successor catalog](sqlite-successor-catalog-v1.md) (#943, r5 with K17–K20).

## What revision 1 assumed

| Subject | Revision 1 (frozen) | Main `28124ac0` |
| --- | --- | --- |
| Position | v24 (P1) or v25 after #872 (P2); "next free at slot" (M2) | v24 is RATES-015 (#872, PR #1013 `e2f34120`) and v25 is RULES-007 (#776, PR #1022 `5e6ead3b`). The next free version is 26 (L2, advisor board.9) |
| Predecessor | v23, or #872's v24 (M1, M9) | v25, identity `rules007_v25_identity` (`sqlite_successor_catalog.hpp:45–46`) |
| Mechanism | #941's 02.1/02.4/02.7/02.9 text, re-pinned when #943 merges (C3) | #943 merged (PR #998 `6b4472e5`); `sqlite_successor_catalog()` holds v24 and v25, sealed at N = 25 |
| Witness and routing | Capability sets "present at binding": plan and bundle heads (R3), rate routing (R7, "Needs #867") (M11) | #867 merged (PR #966 `90278cfe`). `routed_successor` and the plan and bundle gates are `verified_v22/v23/v24/rules007` sets; `rate_sync_relation` is pending in #1030 |
| Upgrade controls | R1–R16 from a populated v23 store to N (M12) | A production store can be at 23, 24 or 25 before the v26 advance |

## Corrections

- **D1 — position and header.** The step is **v26**, appended last after RULES-007's v25 (L2;
  776.1; board.9). M1–M3 are superseded: the header binds to main `28124ac0`, and the
  #609 and #943 gates are met by their merges. **Reason:** #776 took v25 (776.81).
- **D2 — mechanism references.** The entry cites #943's merged contract in place of
  #941's reviewed source text: 02.4 → L1–L4, 02.1 → §4, §5, A1–A5, 02.7/02.9 → §6–§8. The
  730.3 criteria posted on #943 hold in it: one history append per applied entry in version
  order (A4), re-sealing with recompute and compare (L3, L7), and the sealed, capped
  allowance (§5). **Reason:** C3 required the re-pin when #943 merged. No meaning changes.
- **D3 — entry identity at v26** (provisional, replaces M6 and M7). Projection 342 objects:
  the sealed v25 projection (338) plus the two tables and two NULL-SQL autoindexes. Step digest
  `bdeed1cfe9817340010c1ec674c89bfbfd8745cad79b0ffa80aa449f1422f742`. Prefix
  `482b1541eaa427b60e6a29dc078883f1e1555d037b6427c36df9bbb519a958c4`, over the v1–v23
  digests, the sealed v24 `add365e2…8f3a` and the sealed v25 `4a39e8ae…edf2`. ID, statements
  and DDL are unchanged (M4, M5). **Reason:** the predecessor changed.
- **D4 — limits and allowance** (provisional, replaces M8's limits and the trace estimate).
  `MigrationLimits` at N = 26: {26, 55, 342, 2,607,624}, which is 2,425,738 sealed at N = 25
  plus 181,886 for the step. The step still adds 4,756 bytes over its predecessor projection
  (2,213 statement bytes plus 2,543 growth). Allowance at N = 26 (§5): statements 39, width
  3,564, rows 1,668 and value bytes 1,890,755. All maxima are at h = 23, within the caps
  256/65,536/4,096/4,194,304. **Reason:** #943 seals both from the list (L3, §4, §5).
  Revision 1's trace (1,247 rows, 1,412,390 B) used the pre-#943 schedule.
- **D5 — recognition at v26** (provisional, replaces M8's charge). The charge is 10/187/1,009
  and 375/4,301/401,875. It is within the unchanged caps 12/187/1322 and 634/7334/693858 (L6).
- **D6 — the v26 witness** (L5: "each entry adds its own exact witness"). The implementation adds
  `credential_removal_v26_identity{26, "provider-credential-removal-v1", <D3 digest>}` next to
  the other identities, builds the leaf entry from it, and adds
  `CatalogWriterAccess::verified_v26` on the `verified_entry` pattern (`sqlite_writer.cpp:1471–1494`).
  It is false at 24 and 25 and for any other identity at 26. The names are a routine choice.
- **D7 — capability sets** (V730-3; makes M11 concrete). Every exact set on main that holds at
  the predecessor head v25 gains `verified_v26`, never a range or `>=`:
  - `routed_successor` (`sqlite_successor_readers.hpp:14–19`). This covers the R7–R13 readers and
    the clock follow (R18), so revision 1's "Needs #867" is closed by #867's merge (R730-1);
  - the plan gates (`sqlite_application_plans.cpp:447–449`, `:477–479`) and the bundle gate
    (`sqlite_application_bundle_access.cpp:196–198`) (R3);
  - `rate_sync_relation`, if #1030 has merged by binding (its §4: "a later step that keeps
    the relation appends its own exact head"). Otherwise see OQ-3.

  `verified_v22`, `verified_v23`, `verified_v24` and `verified_rules007` stay exact. The step
  is additive and no existing reader reads its tables, so every gate that holds at v25 also
  holds at v26. **Reason:** L5 (C4) allows only exact sets.
- **D8 — reader table** (contract §"Catalog readers and upgrade controls"). N is 26. The
  predecessor results are v25's (R3, R7, R8–R13, R15, R16). R1 recognizes heads 22–26, a forged
  row 26 gives `catalog_mismatch` and head 27 gives `unsupported_version`. The census sentence
  now covers every `verified_*` witness and `routed_successor`. Line references are refreshed to main `28124ac0`: R2
  `sqlite_application_bundle.cpp:106` (was `:124`) and R14 `api_host.cpp:1055` (was `:1053`).
  New rows: R17 (RULES-007 host, OQ-1) and R18 (clock follow). **Reason:** re-pin only. R730-5,
  V730-1 and V730-2 remain carried to the tests stage.
- **D9 — upgrade path.** The controls and the populated predecessor row (M9) start from a populated
  store at each head that a production store can hold:
  - v25 (the predecessor): applies 26, report `{current, 26, 26, 1}`;
  - v24, built as in 776.95 (`build_v24`): applies 25 and 26 in order, `applied` 2;
  - v23: applies 24, 25 and 26 in order, `applied` 3.

  Each reopens through the shipped writer at head 26. Every predecessor row keeps its bytes,
  and history gains exactly one row per applied entry (A4). A verify-only advance at 26 applies
  nothing and keeps the writer open (§8). A head-25 store is built like `build_v24`: the sealed
  v25 statements and history row go onto a built v24, and the shipped writer must recognize it.
  If recognition refuses a correct build, that goes to the advisor (776.95). **Reason:**
  v24-era stores exist (PR #1013 shipped a list ending at 24). The expected results are
  unchanged.
- **D10 — at-binding check** (R730-3, V730-4; restores the clause that M10 dropped). At
  binding, the implementation re-reads main:
  - the highest list entry must still be RULES-007's v25; if not, the version is re-placed
    by L2 and D3–D5 are re-derived, as an advisor item;
  - the predecessor identity, the populated projection, the limits, the allowance and the
    recognition charge must be confirmed by a selected-driver fixture.

  The shipped-list gate (L7, E01) refuses a stale seal before merge.
- **D11 — supersession** (R730-4). The logical contract's sentence that binding "waits on
  #609" (`credential-removal-logic-v1.md:144–146`) is superseded by the SQL contract's Catalog
  binding. #609 merged as `58512144` and #943 as `6b4472e5`. The logical file is not edited
  (730.2, 29 Nov). The SQL contract header now says this. Revision 1's title change was not
  itemized in #947. It is recorded here: the title now reads "revision 2".
- **D12 — K17 rows** (872.18; 776.95, 776.96 and 776.100 precedent). #730's tests stage updates
  every row that pins the production list or its head. It does so with independently derived
  values, under independent test review and a fresh red. Head-24 and head-25 coverage stays,
  through built stores. Known at `28124ac0`; the full census is the tests stage's:
  - `tests/qt/storage_035/suite_tests.cpp`: E00/E01 (`:150–166`, the list becomes v24, v25
    and v26), E14 (`:324–327`) and the head-25 rows `:136`, `:449`, `:483–485`;
  - `tests/qt/storage_021/control_tests.cpp`: the 776.96 mechanism rows (`:177–183`,
    `:346`, `:382`, `:391–398`, `:561`), which move to v23 → v26;
  - `tests/qt/storage_036/reader_routing_tests.cpp:139`.

  The rules_007 case executables compile their own `fixture-` list (K18–K20), so their rows do
  not pin the production head.
- **D13 — requirement conflicts.** OQ-1 to OQ-3 below. Nothing in them is resolved here.
- **D14 — review packet.** The v26 values come from `build/SESSION-016/repin/v26_probe.py`
  (see Review packet). The probe first reproduces every sealed value on main: the v23 projection
  and digest; the v24 and v25 digests and prefixes; the N = 25 limits and allowance; and E27's
  v23 recognition charge. Then it derives D3–D5.

Unchanged: the DDL (`1a814bb8…6781`), M4, M5, M12, M13, C1–C3, the logical contract and
every behaviour sentence and populated-case expectation. Still carried to the tests stage:
R730-2, R730-5, V730-1, V730-2 and K730-1. Kept evidence: K730-2.

## Open questions (requirement conflicts, for the advisor)

- **OQ-1 — RULES-007 host `start()` at v26.** `startup_scope` (`rule_chain_host.cpp:56–58`)
  refuses `unsupported_version` unless `verified_rules007(session)` holds **and** the RULES-007
  step is the list's last entry. Its header says the same: "unless the head is the current
  RULES-007 head" (`rule_chain_state.hpp:257–261`, 776.93). With v26 appended, no production
  store passes. At head 26 `verified_rules007` is false, and at 25 the step is no longer
  last. So `RuleChainHost::start()` would refuse every production store once #730 binds.
  `advance()` would still hand the port only the v25 step. No CI row turns red, because every
  rules_007 executable uses its own fixture list (K18–K20). The host is not yet composed in
  production. Options:
  - (A) #730 adds `verified_v26` to the `start()` gate and replaces `.last` with "the verified
    head is the list head". That needs a numbered correction to `rule-chain-state-v1.md` §6.
  - (B) RULES-008 (#1026) generalizes §6 step 1 first, and #730 then appends its exact head
    there.
  - (C) #730 binds, and `start()` refuses (fail-closed) until (A) or (B) lands.

  Recommended: (A), as one more exact-set append under L5, with the RULES-007 contract
  correction reviewed in this Tier A cycle.
- **OQ-2 — the operation's own head gate.** Neither frozen contract says what remove or reset
  does when the writer's verified head lacks the two relations. A v26 build recognizes and
  opens heads 22–25 before any advance. The writer would otherwise reach a missing table,
  which gives an untyped SQL failure. Recommended: fail closed. Both operations require the
  exact `verified_v26` set (later entries append theirs) before authority or selection, and
  refuse with a typed refusal and no mutation, as R2's `invalid_statement` does. The refusal
  code goes to the advisor.
- **OQ-3 — #1030 ordering.** If #730 binds before #1030 (RATES-016) merges, D7's
  `rate_sync_relation` term has no set to append to. RATES-016's §4 assigns the append to "a
  later step". Recommended: the coordinator hands the term to whichever of #730 and #1030
  merges second, as a K17 integration item.

## Review packet

The packet is untracked in this task's worktree under `build/SESSION-016/repin/` and was run
with Python 3.14.10 and SQLite 3.54.1 on a disposable scratch file.

| File | SHA-256 |
| --- | --- |
| `v26_probe.py` | `18be6ab2bb472ad0a114f4276c16254b343be42826cb076957017b71eca42c07` |
| `probe-output.txt` | `8b641ad8d4fcd6e9ca07940c5076f34973c3c81474eef305482f278053600428` |
