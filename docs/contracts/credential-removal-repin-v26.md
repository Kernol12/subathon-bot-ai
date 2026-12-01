# Provider credential removal storage — correction 02 (v26 re-pin)

SESSION-016 [#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), Tier A, contract re-pin. This file
holds the numbered corrections D1–D20 and F1–F15 that move [credential-removal-sql-v1.md](credential-removal-sql-v1.md)
from revision 1 to revision 2. Revision 1 is the frozen contract stage: PR #947 at `cc809e08`,
merged as `8c48abbf`, PR body SHA-256 `14afc3b2d41dc5db9b1c1375e19de2838b7e5e4c240acd6b147810e9e775ede6`
(corrections M1–M13 and C1–C3). The SQL contract keeps the changed values in place, and this
file keeps the list, the reasons and the open questions, so the contract stays under 300 lines.
The [logical contract](credential-removal-logic-v1.md) stays byte-identical (C2).

Bound to protected main `28124ac0b034616c7bb1dcfda8dadf3085a069fb`. Tags L, K, A, E and § name
the merged [successor catalog](sqlite-successor-catalog-v1.md) (#943, r5 with K17–K20). In D13–D20 and F1–F15,
730.6–730.9 are the 1 Dec decisions ([730.6–730.8](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7303589027), [730.9](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7303885384)), not the 26 Nov ones with the same numbers.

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
  - `rate_sync_relation`, appended now that RATES-016 (#1030, `963e48ae`) is on main (its §4: "a later step
    that keeps the relation appends its own exact head"; 730.8, 1 Dec, D20).

  `verified_v22`, `verified_v23`, `verified_v24` and `verified_rules007` stay exact. The step
  is additive and no existing reader reads its tables, so every gate that holds at v25 also
  holds at v26. **Reason:** L5 (C4) allows only exact sets.
- **D8 — reader table** (contract §"Catalog readers and upgrade controls"). N is 26. The
  predecessor results are v25's (R3, R7, R8–R13, R15, R16). R1 recognizes heads 22–26, a forged
  row 26 gives `catalog_mismatch` and head 27 gives `unsupported_version`. The census sentence
  now covers every `verified_*` witness and `routed_successor`. Line references are refreshed to main `28124ac0`: R2
  `sqlite_application_bundle.cpp:106` (was `:124`) and R14 `api_host.cpp:1053–1062`.
  New rows: R17 (RULES-007 host, D15) and R18 (clock follow). **Reason:** re-pin only. R730-5,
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
- **D13 — requirement conflicts.** OQ-1 to OQ-3, decided by 730.6–730.8 and applied in re-pin r2 below.
- **D14 — review packet.** The v26 values come from `build/SESSION-016/repin/v26_probe.py`
  (see Review packet). The probe first reproduces every sealed value on main: the v23 projection
  and digest; the v24 and v25 digests and prefixes; the N = 25 limits and allowance; and E27's
  v23 recognition charge. Then it derives D3–D5.

Unchanged: the DDL (`1a814bb8…6781`), M4, M5, M12, M13, C1–C3, the logical contract and
every behaviour sentence and populated-case expectation, except the D19 head gate and its row (730.7, 1 Dec). Still carried to the tests stage:
R730-2, R730-5, V730-1, V730-2 and K730-1. Kept evidence: K730-2.

## Re-pin r2 (730.6–730.8)

- **D15 — RULES-007 §6 step 1** (730.6 (A), closes OQ-1). Numbered correction [65] to
  [rule-chain-state-v1.md](rule-chain-state-v1.md), with step 1 edited in place and the old and new text, reasons and rows
  in [rule-chain-state-v1-corrections.md](rule-chain-state-v1-corrections.md). `start()` step 1 holds only when the verified
  head is in the exact set `verified_rules007 || verified_v26` **and** is the list's last entry
  (776.93's current-head boundary). It is never written as "any later head", and each later step
  appends its own witness ([rate-sync-codecs-v1.md:96](rate-sync-codecs-v1.md); I016A-1). The comments at
  `rule_chain_state.hpp:257–261` and `rule_chain_host.cpp:79–80` and `:88–91` are updated in the implementation.
- **D16 — RULES-007 `advance()`** (730.6 item 2 as corrected by 730.9). `advance()` is a pure
  delegate to the shared guarded mechanism and adds no per-head logic. Under a v26 binary, heads 23,
  24 and 25 reach 26 (A3). Head 26 is verify-only, with no write (A3, §8 row 2, E14). Below 23, or on
  drift, the mechanism's own refusals apply. Rows T730-4a to T730-4d are in [65].
- **D17 — production-list rows** (730.6 item 3). T730-1 to T730-3 run `start()` against the
  production list at heads 26 and 25 in #730's tests stage, because no rules_007 executable would
  see the break.
- **D18 — gate audit and packet** (730.6 items 4–5). The uncommitted
  `build/SESSION-016/repin/gate_audit.py` scans every C++ file under `server/` line by line
  with a token regex. The regex tolerates spacing, `::`, `.`/`->` and comments, but not a comparison
  split over two lines. It looks for exact-head witnesses, routed sets, identity constants, head and
  version literals 22–30, `case` labels and last-entry reads. It maps every hit to a D-row, an R-row,
  the #943 mechanism, or a stated non-gate reason, and it fails on any unmapped hit. Its file-level
  catch-all rules are hand-audited, and the script prints them. Section C (F8, F12) adds a whole-file
  census of comparisons, membership calls and SQL text. The script and its output are in the PR body. The contract packet now binds
  `rule-chain-state-v1.md` and `rule-chain-state-v1-corrections.md` beside the #730 files.
- **D19 — the operation's own head gate** (730.7, closes OQ-2). Remove and reset require the
  exact `verified_v26` set (later entries append theirs) before authority, selection or any read
  of the new relations. Otherwise they refuse `unsupported_version`, with no mutation, no audit
  and no receipt. This is the siblings' code: `rule_chain_host.cpp:57` and rows R1, R4–R6. It is
  stated in the SQL contract's writer closure, with the populated row "Head without the relations".
  Tests row T730-6: heads 22–25 under a v26 build are refused, and the store is unchanged.
- **D20 — #1030 first** (730.8, closes OQ-3). D7's `rate_sync_relation` term is appended once
  RATES-016 is on main. #730's tests stage starts from a main that contains #1030. The condition is
  met: #1030 merged as `963e48ae` (F11).

| Row | Store under the v26 production list | Expected |
| --- | --- | --- |
| T730-6 | Heads 22, 23, 24 and 25, populated, with and without fresh authority | Remove and reset each return `unsupported_version` before authority or selection; credential rows byte-identical; no intent, audit or receipt; main-file digest and WAL unchanged |

## Re-pin fix round 1 (730.9)

Fix round 1 of 2 for the Claude initial review
([I730R-1 to I730R-4](https://github.com/Kernol12/subathon-bot-ai/pull/1035#issuecomment-7303871458)) and advisor
[730.9](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7303885384), which corrects 730.6 item 2.

- **F1 (I730R-1, 730.9).** `advance()` becomes a pure delegate (D16; [65]).
  - [65], old: "In the set but not the last entry. (b) Head 25 under a v26 binary — Refuses
    `unsupported_version` without calling the port." New: "23, 24 or 25 — Every entry above the head is
    applied in version order through the list's last entry, so the store reaches 26."
  - [65], old: "Below the set (23, 24) — Unchanged … — As today". New: the same 23–25 row; "Below 23, or
    drift — The mechanism's own refusals, unchanged."
  - [65], old: "First it reads the verified head, in an owner-thread session that it rolls back".
    New: "The RULES-007 host adds no per-head logic."
  - T730-4, old: "Head 26 … `none`; report `applied` 0". New: T730-4a to T730-4d, one per head 23–26,
    checking the head, `applied` (3, 2, 1, 0) and the history rows, then `start()` returns `none`.
  - T730-5, old: "Head 25 … `unsupported_version`; the port is not called". New: withdrawn; head 25
    is T730-4c.
  - New sentence: production runs the advance only under the OPS-02 stopped-server hold (#855), and
    the host inherits that.
- **F2 (I730R-2).** D18 and the script header drop the line-break claim and state the per-line scan.
  The matcher also covers a call-form left side, `case 22–30:` and `size() == i + 1`. The catch-all
  rules are printed and hand-audited. Re-run: 126 hits, 126 mapped. The one new hit,
  `diagnostics_log.cpp:331`, is a non-gate.
- **F3 (I730R-3, citation under 750.34).** [65] lists `rule_chain_host.cpp:79–80` and `:88–91` beside
  `rule_chain_state.hpp:257–261` for the implementation's comment sync.
- **F4 (I730R-4, citation under 750.34).** R14 and D8 cite `api_host.cpp:1053–1062`, with no "was".
- **F5 (citation).** The SQL contract reads bare 730.n tags as the 26 Nov decisions. The 1 Dec
  decisions [730.6–730.8](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7303589027) and [730.9](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7303885384) reuse those numbers, so the tags in D15–D20,
  in [65] and in the SQL contract's writer closure are read as the 1 Dec decisions, and are linked.
- **F6 (I730R-5, citation under 750.34; fix round 1b).** D7's "730.8, D20" becomes "730.8, 1 Dec,
  D20", and the "Unchanged" paragraph's "(730.7)" becomes "(730.7, 1 Dec)".
- **F7 (I730R-6, wording; fix round 1b).** In [65]'s `advance()` table, the "Writes" cell of the
  "23, 24 or 25" row changes from "One history row per applied entry" to "Each applied entry's
  statements plus one history row each".

## Re-pin Codex fix round 1

Codex fix round 1 of 2 for the [Codex verification](https://github.com/Kernol12/subathon-bot-ai/pull/1035#issuecomment-7304191315) at `317d70ee` (V730R-1 to V730R-4). #1030
merged as `963e48ae`.

- **F8 (V730R-1, blocker).** The gate audit gains section C, a census of comment-free whole files.
  It finds comparisons that may span lines and that involve an operand named `head` or `version`,
  a `vN` name, a `steps`/`entries` size or an `entries` index. It also finds every string literal
  naming `subathon_migration_history` or `subathon_catalog`. Each hit gets a D-row, an R-row, a
  #943 mechanism rule or a stated reason; hits in files with no catalog dependency and domain-named
  operands are listed as such. The four sites Codex named are mapped explicitly:
  - `sqlite_migrations.cpp:253`: R4, the generic-advance gate (exactly v22, refuses at 26);
  - `sqlite_writer.cpp:1564–1565`: #943 §7 item 7, list-derived, so 26 is admitted;
  - `sqlite_catalog_inspection.cpp:195`: L6/E11, a head above the list refuses;
  - `api_host.cpp:1061–1062`: R14.

  The RULES-007 label now gives the exact set and last-entry check to `start()` only. `advance()`
  is a pure delegate (730.9). The census changes no D- or R-row.
- **F9 (V730R-2).** T730-3 old: "Head 26 with one seeded `subathon_rule_chain_roots` row | `start()`
  returns `unavailable` (776.93); nothing written". New: head 26 after an authenticated `open()`,
  with one complete chain seeded through the writer as in `upgrade_tests.cpp:527–590`. Then
  `start()` returns `unavailable`, and the row counts are unchanged.
- **F10 (V730R-3).** R18 old: "Same result at 26 as at 25 (D7)". New: the normal entry
  `SqliteApplicationBundleStore::stage` runs on E12's populated store at 25 and at 26. One evidence
  root row is appended and the checkpoint slot moves, byte-equal between the two heads; every other
  row is unchanged.
- **F11 (V730R-4).** R7 old: "`routed_successor` gains `verified_v26` only (D7). Manual save, removal
  and receipt replay match v25 byte-for-byte". New: `routed_successor` and `rate_sync_relation`
  gain `verified_v26`. A sync-read control at v26 mirrors I016A-1: the relation holds, `head()`
  returns `s1`'s snapshot bytes, and the X24 case refuses `invalid_retained_data`. D20's condition
  is met, because #1030 merged as `963e48ae`.

## Re-pin Codex fix round 2

Codex fix round 2 of 2 for the [Codex re-check](https://github.com/Kernol12/subathon-bot-ai/pull/1035#issuecomment-7304481581) at `f3609755` (V730R-1, V730R-3 and V730R-5 open; V730R-2 closed with a note; V730R-4 closed).

- **F12 (V730R-1).** Section C gains two classes:
  - **M:** membership calls (`contains`, `count`, `find`, `indexOf`, `std::ranges::find`, `any_of`, `none_of` and similar) on version or head containers, or with a version or head argument;
  - **S:** SQL comparisons on a `version` or `head` column inside any string literal, raw strings included. Adjacent concatenated literals count as one statement, and a statement that names the catalog history maps to its reader's row.

  `sqlite_catalog_inspection.cpp:203–204` (`supported_starting_versions.contains(head)`) maps to the #943 L6/§7 mechanism, and `contribution_review_journal.hpp:64–65` (`version<>21`, `version=21`) maps to R13. The audit's dependency token now names only the real witnesses. No D- or R-row changes.
- **F13 (V730R-3).** The R18 unchanged-row claim is scoped to the remaining clock rows. The stage's ordinary application write set must be byte-equal between 26 and 25.
- **F14 (V730R-2 note).** T730-3 asserts the exact witness `verified_v26` on the writer passed to `start()`, not `open() == none`.
- **F15 (V730R-5).** The complete cells, old and new:
  - T730-3 at `317d70ee`:
    > | T730-3 | Head 26 with one seeded `subathon_rule_chain_roots` row | `start()` returns `unavailable` (776.93); nothing written |
  - T730-3 at `f3609755` (F9):
    > | T730-3 | Head 26, opened by the shipped writer with authenticated recognition (`open()` returns `none`), then one complete chain seeded through the writer as in `tests/qt/rules_007/upgrade_tests.cpp:527–590` (`a776StartRefusesExistingChainUntilPartB`): configuration, capture, attempt, first unit, root event and roots row, with every NOT NULL, CHECK and FK enforced and the seed committed | `start()` returns `unavailable` (776.93); the chain, marker, receipt and operation row counts are unchanged |
  - T730-3 now (F14):
    > | T730-3 | Head 26, opened by the shipped writer; on a session of that same writer, the one the host passes to `start()`, the exact witness `verified_v26` holds (`open()` returning `none` alone does not establish recognition). Then one complete chain seeded through the writer as in `tests/qt/rules_007/upgrade_tests.cpp:527–590` (`a776StartRefusesExistingChainUntilPartB`): configuration, capture, attempt, first unit, root event and roots row, with every NOT NULL, CHECK and FK enforced and the seed committed | `start()` returns `unavailable` (776.93); the chain, marker, receipt and operation row counts are unchanged |
  - R7 at `317d70ee`:
    > | R7 | `SqliteRateOverrideUnit` (`RateRows`) | Top row v17–v21; `routed_successor` | `routed_successor` gains `verified_v26` only (D7). Manual save, removal and receipt replay match v25 byte-for-byte |
  - R7 at `f3609755` (F11; unchanged since; the manual save, removal and receipt replay sentence is kept word for word):
    > | R7 | `SqliteRateOverrideUnit` (`RateRows`) | Top row v17–v21; `routed_successor`; `rate_sync_relation` | `routed_successor` and `rate_sync_relation` gain `verified_v26` only (D7, D20). Manual save, removal and receipt replay match v25 byte-for-byte. Sync read (F11): on a v26 copy of RATES-016's base with store A's closure, as in I016A-1 (`tests/qt/rates_016/rules007_control.cpp`), `rate_sync_relation` holds, `head()` returns snapshot bytes equal to `s1`'s, and the X24-style sync occurrence on store B's manual decision refuses `invalid_retained_data` |
  - R18 at `317d70ee`:
    > | R18 | Clock follow `governed_checkpoint` (`sqlite_clock_follow.cpp:224–230`) | `routed_successor`; other governing heads refuse | Same result at 26 as at 25 (D7) |
  - R18 at `f3609755` (F10):
    > | R18 | Clock follow `governed_checkpoint` (`sqlite_clock_follow.cpp:224–230`) through `SqliteApplicationBundleStore::stage` | `routed_successor`; other governing heads refuse the unit (`sql_failure`, I834I-6) | E12's populated store (`tests/qt/storage_035/fixture_lifecycle_tests.cpp:131–160`: W1's clock checkpoint and evidence at v22, then v23), brought to 25 (D9) and to 26. The same non-financial bundle is staged at each head with the same inputs. Each stage commits, appends exactly one `subathon_clock_evidence` root row and moves the `subathon_clock_checkpoint` slot. Those rows are byte-equal between 26 and 25, and every other row is unchanged (F10) |
  - R18 now (F13):
    > | R18 | Clock follow `governed_checkpoint` (`sqlite_clock_follow.cpp:224–230`) through `SqliteApplicationBundleStore::stage` | `routed_successor`; other governing heads refuse the unit (`sql_failure`, I834I-6) | E12's populated store (`tests/qt/storage_035/fixture_lifecycle_tests.cpp:131–160`: W1's clock checkpoint and evidence at v22, then v23), brought to 25 (D9) and to 26. The same non-financial bundle is staged at each head with the same inputs. Each stage commits, appends exactly one `subathon_clock_evidence` root row and moves the `subathon_clock_checkpoint` slot. Those two clock rows are byte-equal between 26 and 25, and every other clock row is unchanged. The stage's ordinary application write set (the application state rows, the `subathon_app_operations` row and the `subathon_app_head` token update, `sqlite_application_bundle_access.cpp:1591–1603`, `:1724–1732`) is byte-equal between 26 and 25 (F10, F13) |

## Review packet

The packet is untracked in this task's worktree under `build/SESSION-016/repin/` and was run
with Python 3.14.10 and SQLite 3.54.1 on a disposable scratch file.

| File | SHA-256 |
| --- | --- |
| `v26_probe.py` | `18be6ab2bb472ad0a114f4276c16254b343be42826cb076957017b71eca42c07` |
| `probe-output.txt` | `8b641ad8d4fcd6e9ca07940c5076f34973c3c81474eef305482f278053600428` |
| `gate_audit.py` (D18, F2, F8, F12) | `f27a07e4a059d75f5ddbd210cf07149312f398d92bbbe7caa0235d3340545a13` |
| `audit-output.txt` (F12, branch `server/` = `28124ac0`: A 126, C 473, 0 unmapped) | `0294eaf23c81eda86f035ca185b514ff5609abaac09efd7070518237c71b9738` |
| `audit-output-main-963e48ae.txt` (F12, main `963e48ae`: A 129, C 473, 0 unmapped) | `84fd4bc21f89b3979c4a2f9204964810ab1db5f06c4d9accba825d98fd30bd0b` |
