# Provider credential removal storage — correction 02 fix rounds (F1–F19) and RULES-008's F20

SESSION-016 [#730](https://github.com/Kernol12/subathon-bot-ai/issues/730), Tier A, contract re-pin. This file
holds the review fix rounds F1–F19 of correction 02, then F20 (RULES-008, I1026-PINS), with their complete old and new quotations. It
is a sibling of [credential-removal-repin-v26.md](credential-removal-repin-v26.md), which holds D1–D20,
and was split from it under the 300-line rule. Tags are as in that file: 730.6–730.10 are the 1 Dec
decisions.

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

## Re-pin Codex fix round 3 (730.10)

Codex fix round 3, approved by advisor [730.10](https://github.com/Kernol12/subathon-bot-ai/issues/730#issuecomment-7304705791), for the [Codex re-check](https://github.com/Kernol12/subathon-bot-ai/pull/1035#issuecomment-7304691114) at `6f650b46`. V730R-3 and V730R-5 and the V730R-2 note are closed; V730R-1 stays open; V730R-6 and V730R-7 are new. Blocker bar (730.10): a missed site blocks only if it needs a change to the v26 routing or gate rules.

- **F16 (V730R-1).** The named sites map to the rows set by 730.10:
  - `sqlite_writer.cpp:1011–1013` → #943 A4;
  - `sqlite_migrations.cpp:72–75` → runner preflight;
  - `sqlite_migrations.cpp:125` → reclassed as the sealed-v22 identity gate; with `:127`, `:131` and `:241` it completes R4;
  - `sqlite_writer.cpp:546` → L4/L6;
  - `sqlite_clock_checkpoint.cpp:204`, `:320` and `:342` → R5/R6.

  No D- or R-row changes.
- **F17 (V730R-6), R18 cell.**
  - Old:
    > | R18 | Clock follow `governed_checkpoint` (`sqlite_clock_follow.cpp:224–230`) through `SqliteApplicationBundleStore::stage` | `routed_successor`; other governing heads refuse the unit (`sql_failure`, I834I-6) | E12's populated store (`tests/qt/storage_035/fixture_lifecycle_tests.cpp:131–160`: W1's clock checkpoint and evidence at v22, then v23), brought to 25 (D9) and to 26. The same non-financial bundle is staged at each head with the same inputs. Each stage commits, appends exactly one `subathon_clock_evidence` root row and moves the `subathon_clock_checkpoint` slot. Those two clock rows are byte-equal between 26 and 25, and every other clock row is unchanged. The stage's ordinary application write set (the application state rows, the `subathon_app_operations` row and the `subathon_app_head` token update, `sqlite_application_bundle_access.cpp:1591–1603`, `:1724–1732`) is byte-equal between 26 and 25 (F10, F13) |
  - New:
    > | R18 | Clock follow `governed_checkpoint` (`sqlite_clock_follow.cpp:224–230`) through `SqliteApplicationBundleStore::stage` | `routed_successor`; other governing heads refuse the unit (`sql_failure`, I834I-6) | E12's populated store (`tests/qt/storage_035/fixture_lifecycle_tests.cpp:131–160`: W1's clock checkpoint and evidence at v22, then v23), brought to 25 (D9) and to 26. The same non-financial bundle is staged at each head with the same inputs. Each stage commits, appends exactly one `subathon_clock_evidence` root row and moves the `subathon_clock_checkpoint` slot. Those two clock rows are byte-equal between 26 and 25, and every other clock row is unchanged. Every ordinary row the selected bundle writes is byte-equal between 26 and 25, for example the application state rows, the `subathon_app_operations`, `subathon_app_results` and `subathon_app_audit` rows and the `subathon_app_head` token update (`sqlite_application_bundle_access.cpp:1591–1603`, `:1677–1690`, `:1724–1732`) (F10, F13, F17) |
- **F18 (V730R-7), T730-3 cell.**
  - Old:
    > | T730-3 | Head 26, opened by the shipped writer; on a session of that same writer, the one the host passes to `start()`, the exact witness `verified_v26` holds (`open()` returning `none` alone does not establish recognition). Then one complete chain seeded through the writer as in `tests/qt/rules_007/upgrade_tests.cpp:527–590` (`a776StartRefusesExistingChainUntilPartB`): configuration, capture, attempt, first unit, root event and roots row, with every NOT NULL, CHECK and FK enforced and the seed committed | `start()` returns `unavailable` (776.93); the chain, marker, receipt and operation row counts are unchanged |
  - New:
    > | T730-3 | Head 26, opened by the shipped writer that the host is bound to. An owner-thread session on that writer shows the exact witness `verified_v26` (`open()` returning `none` alone does not establish recognition; `RuleChainHost::start()` takes no session and opens its own, `rule_chain_host.cpp:92–102`). Then one complete chain seeded through the writer as in `tests/qt/rules_007/upgrade_tests.cpp:527–590` (`a776StartRefusesExistingChainUntilPartB`): configuration, capture, attempt, first unit, root event and roots row, with every NOT NULL, CHECK and FK enforced and the seed committed; then `start()` is called on that host | `start()` returns `unavailable` (776.93); the chain, marker, receipt and operation row counts are unchanged |
- **F19 (730.10), D18.** The census becomes use-based, as described in D18. Old D18:
    > - **D18 — gate audit and packet** (730.6 items 4–5). The uncommitted
    > `build/SESSION-016/repin/gate_audit.py` scans every C++ file under `server/` line by line
    > with a token regex. The regex tolerates spacing, `::`, `.`/`->` and comments, but not a comparison
    > split over two lines. It looks for exact-head witnesses, routed sets, identity constants, head and
    > version literals 22–30, `case` labels and last-entry reads. It maps every hit to a D-row, an R-row,
    > the #943 mechanism, or a stated non-gate reason, and it fails on any unmapped hit. Its file-level
    > catch-all rules are hand-audited, and the script prints them. Section C (F8, F12) adds a whole-file
    > census of comparisons, membership calls and SQL text. The script and its output are in the PR body. The contract packet now binds
    > `rule-chain-state-v1.md` and `rule-chain-state-v1-corrections.md` beside the #730 files.

## RULES-008 correction (I1026-PINS)

Owner: RULES-008 [#1026](https://github.com/Kernol12/subathon-bot-ai/issues/1026), Tier A, by advisor
[1026.1](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7325223710) point 2 and
[1026.3](https://github.com/Kernol12/subathon-bot-ai/issues/1026#issuecomment-7343756208) Q5. RULES-008 ends the interim
776.93 refusal for stored chain state ([66] and [67] in
[rule-chain-state-v1-corrections.md](rule-chain-state-v1-corrections.md)).

- **F20, T730-3 cell.** The input cell (F18) is unchanged. Only the expected cell changes.
  - Old (F18):
    > `start()` returns `unavailable` (776.93); the chain, marker, receipt and operation row counts are unchanged
  - New:
    > `start()` returns `none` ([66], [67]): the seeded chain is terminal under §6 step 3 from its rows alone; the chain, marker, clearance, receipt and operation row counts are unchanged
  - T730-3's credited green belongs to #730's v26 implementation, which adds `verified_v26` to §6 step 1 ([65]).
