# Accepted rate sync publication storage — revision 2

RATES-015 [#872](https://github.com/Kernol12/subathon-bot-ai/issues/872), Tier A. Specification v0.45 §9 / FX-06. This
contract extends the [#727 rate overrides](sqlite-rate-overrides-v1.md) and
[RATES-013 removal](sqlite-rate-override-removal-v1.md) storage with the
publication of accepted rate syncs, under the #402 publication delta
([402.10](https://github.com/Kernol12/subathon-bot-ai/issues/402#issuecomment-7182586392)). The logical contract is
[rate-sync-publication-logic-v1.md](rate-sync-publication-logic-v1.md). Review receipts for this revision
are PR comments. Earlier receipts are linked under History.

**Mechanism, cited and not restated [03.2].** The catalog step uses the guarded successor catalog of
STORAGE-035 ([#943](https://github.com/Kernol12/subathon-bot-ai/issues/943), [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md) r5, merged
as `6b4472e5`): the sealed list, its compilation and limits (§3–§5), the guarded advance (§6), admission and
the successor fence (§7), the writer after the advance, the lease gap and the production gate (§8), and the
migration-catalog delta (§9). Reader routing is STORAGE-036 ([#867](https://github.com/Kernol12/subathon-bot-ai/issues/867)): the private header
`server/src/sqlite_successor_readers.hpp` and the examples of PR [#948](https://github.com/Kernol12/subathon-bot-ai/pull/948). This contract owns only the
RATES-015 parts: the publication semantics, the DDL, the v24 entry, its witness and routing terms, its
reader inventory and its oracles.

Bound to main `6b4472e5` [03.1]. The v23 head (#609's merge `58512144`) is byte-identical to the reviewed pin
`8fc6dde9`. The DDL is additive. It binds the next free step after the current head, which is v24, the first
entry of #943's list (L2) [872.3]. The existing #727 observations, revisions, decisions, manual occurrences and
singleton head retain their schema, SQL and rows. Create one relation and its
two implicit indexes. No seed rows, backfill, ALTER, triggers or deletes.

## Physical identity and writer closure

The publication occurrence is keyed by the introducing decision and unique
by successor revision. Its observation ref addresses the existing ROB1
identity. These are direct FKs to declared predecessor primary keys. The
observation ref may recur across publications. #402's later fetch provenance
uses the same ROB1 identity. This table requires no FK into a future #402
relation. Until composition supplies the trusted owner seam, the new table
is empty and no provider publication entry point is exposed.

The controlled writer validates the sync decision kind and canonical body,
the exact revision equal to decision.successor_ref, and the publisher's
observation and evidence linkage against the accepted Work. It rejects
malformed or contradictory closure. SQL FKs prove independent row existence.
The writer proves cross-row equality and mutually exclusive manual versus
sync occurrence kind. A manual removal continues to have no introducing
occurrence. Every changed sync has exactly one typed publication occurrence
and zero manual occurrences under that decision. A sync body identifies
the decision, successor and canonical observation and binds the accepted
evidence through the typed decision. Existing manual codecs and lookup
outcomes retain their meaning. Retained reads require the decoded occurrence decision, successor and
observation refs to match their columns byte-for-byte. The observation ref
must also equal the accepted-fetch ref in the typed decision. The accepted
fetch can remain outside the successor basis when its edges are unselected.
Every embedded RSV1 source must re-encode byte-identically to its standalone
ROB1 row, including the accepted fetch if selected. Unknown well-bounded
occurrence formats are unsupported without fallback.

The bridge and owner share one writer unit. Replay is resolved before new
work. A fresh changed publication validates the expected head and closure,
inserts the new canonical observation if absent, the successor, decision
and publication occurrence, compares-and-sets the exact effective head and
commits with the owner effects. The same canonical ROB1 ref requires exact
byte equality. Before retaining fetch provenance on changed, unchanged or stale Work, the
bridge stages the accepted fetch’s ROB1 row or verifies its existing
canonical bytes inside the same owner writer unit. Unchanged and stale
outcomes add no effective decision or occurrence and leave the head untouched. No rows are written merely to reserve a key. Unknown commit
requires authoritative Work readback through the owner seam.

Exact format bytes and codec budgets remain binding gates for the codec
stage, which reviews the typed decision/occurrence codecs and reader dispatch
together [02.5]. Rebind correction 01 records the actual predecessor, the reader
dispatch and the collision-probe review. Existing manual collision probes
detect sync decision and successor identities through the common decision
and revision relations, given the writer's cross-row equality. The entry's sealed
values below are checked by #943's shipped-list gate (L7, E01) when the entry
lands, and by the selected-driver fixture [03.3].
The derivations are in the review packet (Review packet below).

## DDL

The step statement is the following reviewed text without its terminal `;` and
newline. The bytes of the block body are SHA-256
`3b80b74c3bc798d0450bdfb0fc7210e41fb85e34882493f334e689d0e393a121`.

```sql
CREATE TABLE subathon_rate_sync_publication_occurrences(
    decision_ref BLOB PRIMARY KEY NOT NULL
        REFERENCES subathon_rate_decisions(decision_ref)
        CHECK(typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 256),
    revision_ref BLOB NOT NULL UNIQUE
        REFERENCES subathon_rate_revisions(snapshot_ref)
        CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 256),
    observation_ref BLOB NOT NULL
        REFERENCES subathon_rate_observations(observation_ref)
        CHECK(typeof(observation_ref)='blob' AND length(observation_ref) BETWEEN 1 AND 256),
    format BLOB NOT NULL
        CHECK(typeof(format)='blob' AND length(format) BETWEEN 1 AND 128),
    body BLOB NOT NULL
        CHECK(typeof(body)='blob' AND length(body) BETWEEN 4 AND 32768)
);
```

## The v24 step entry [03.3]

The entry is one sealed `SuccessorEntry` literal in `server/src/sqlite_successor_entries.cpp`, appended last to
the production list, which is empty at `6b4472e5` (#943 L1, L2). The `sealed` limits and allowance are
re-sealed with it (#943 §2, L3, K02).

| Item | Value |
| --- | --- |
| Version and ID | 24, `rate-sync-publications-v1` (valid under `valid_id(id, 128)`, unique, not `fixture-`) |
| Statements | One: the DDL above without its terminal `;` and newline, 812 UTF-8 bytes |
| Projection | 297 objects in canonical order (#943 L4): v23's 294 plus the table and both autoindexes, whose SQL is NULL |
| Step digest | `add365e2e34bca62754db656035a1f0599365809f292bb8fea4a8ea9a5bb8f3a` |
| Prefix | `de2ac39f12d110fc9d2f1cb8ac61ea23b812c735118e41aef3491573d259dbc7` (v1–v23 raw digests, then the v24 digest) |
| Sealed `MigrationLimits` (#943 §4) | `versions` 24, `id_bytes` 55, `schema_objects` 297, `manifest_utf8_bytes` 2,232,302 |
| Preflight increment [V872-4] | The step adds 1,929 UTF-8 bytes to the cumulative count: 812 for its statement and 1,117 for the three new projection objects. 2,073,591 + 158,711 (statement plus the full 297-object projection) = 2,232,302 |
| Sealed allowance (#943 §5) | statements 15, `statement_utf8_bytes` 812 (the DDL; the rendered A4 append is 188), `result_rows` 941, `result_value_bytes` 1,052,097. The maximum is at h = 23 and equals §5's cross-check for #872. Within the caps 256 / 65,536 / 4,096 / 4,194,304 |
| Recognized and admitted heads | Recognized {22, 23, 24}; admitted {23, 24}, with 24 verify-only (#943 L5, A3) |
| Recognition charge at v24 (#943 L6) | 10 / 187 / 1,009 SQL and 328 / 3,747 / 352,983 rows, cells and bytes, within 12/187/1322 and 634/7334/693858. No cap changes |

## Witness, routing and the plan gate [03.4]

> **2 January 2027 (#738):** the v24 witness, its routing and its plan set below, and the controls at v24, are history.
> A release holds the relation and takes their place. K25 of [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md) says what holds now.

These are RATES-015's own additions under #943 L5 and #867, each an exact literal, never a range:
- **Witness.** `CatalogWriterAccess::verified_v24` returns `verified_catalog_head() == 24`, next to `verified_v22` and `verified_v23` (`server/src/sqlite_writer.cpp:1428–1434`).
- **Routing [872.5, 872.8].** `routed_successor` becomes `verified_v22 || verified_v23 || verified_v24`. Its reader-visible schema is v21's plus additive objects. The six ≤ v21 reader families (terminal partition, Contribution Review, milestone routing and interruption, refunds, modifiers and rate overrides) therefore take at v24 the routed branch they take at v22 and v23.
- **Exact plan dispatch [C4, 872.6].** The three `verified_v23` sites (`sqlite_application_plans.cpp:446`, `:473`; `sqlite_application_bundle_access.cpp:194`) use the exact set {23, 24}. Unknown or forged heads never reach them (#943 L4, L6).
- **Codec stage.** The typed sync decision and occurrence codecs and the `read_decision` and operation-lookup dispatch are bound in the codec stage (see the gate paragraph).

## Advance and lifecycle controls [03.2]

#943's examples own the mechanism controls (E08, E12, E14, E15, E21–E25, E38–E40). RATES-015 keeps the controls that depend on its entry:
- (1) A populated v23 store with rate rows, exact and legacy plan values, and clock checkpoint and evidence rows advances to v24 through `SuccessorAdvanceAccess`. Every earlier row stays byte-equal, and one history row (24, `rate-sync-publications-v1`, digest) is added (#943 A2, A4).
- (2) After the completion returns, the same process reopens the same `SqliteWriter`. It verifies head 24, admits the {23, 24} plan gate (R3) and refuses clock staging on this populated store (R2) (#943 K10).
- (3) `enqueue_successor_advance` refuses `{invalid_options, resource_limit}` (#943 §8, `sqlite_successor_catalog.cpp:228–231`).

## Catalog readers and upgrade controls [02.3; 03.7]

Each control builds a populated store at the protected predecessor, advances it to v24 through
`SuccessorAdvanceAccess`, reopens it with a normal writer and calls the reader's normal entry. For the refusal
cases it compares the main-file digest and WAL before and after.

| R | Reader (normal entry) | Check on main `6b4472e5` | Upgrade control at v24 |
| --- | --- | --- | --- |
| R1 | `SqliteWriter::open` → `inspect_writer_catalog` | Literal-digest recognition of v22, v23 and each list entry (#943 L6) | Head 24, governing; a governed batch commits. A forged v24 row (correct ID, wrong digest) refuses `catalog_mismatch`. A head one past the list refuses `unsupported_version` [02.2 / 872.11]. Charge as in the entry table |
| R2 | Clock checkpoint initial staging (`sqlite_application_bundle.cpp:124`) | `verified_v22()`, or routed heads 23–25 on an empty store (ruling 1296.1) | Populated store: `invalid_statement`, no rows written |
| R3 | Plan full find and targeted read, bundle audit, hold, reference-capture ports | `verified_v23()` exact | Gate {23, 24} [C4]. Legacy and exact revisions return values byte-equal to the v23 read |
| R4 | `SqliteMigrationRunner::enqueue` (inspect, advance) | Caller manifests above v22 refused (#943 A1, E26) | A caller v1–v23 or v1–v24 manifest gets `{invalid_options, invalid_manifest}` before SQL. [03.10 / V872-6] Canonical v22 `inspect` reaches the shared inspector (`sqlite_migrations.cpp:314`) and completes with `unsupported_version` (`sqlite_catalog_inspection.cpp:195–196`). Canonical v22 advance takes the dequeue refusal `unsupported_version` (`sqlite_migrations.cpp:253–255`) and runs no SQL. Neither mutates |
| R5 | Clock pre-open probe; guarded clock advance [V872-3] | Probe: v21 manifest, `clock_predecessor_version` 21 (`sqlite_clock_checkpoint.cpp:165–172`). Guarded advance: compiled v22 manifest | Probe: `unsupported_version`. Guarded advance: `unsupported_version` from `inspect_store` (`sqlite_catalog_inspection.cpp:195–196`, reached at `sqlite_migrations.cpp:399`) before `inspect_guarded_predecessor` can set `changed_basis` (`:403`). Both refuse without mutation |
| R6 | `inspect_v22_pre_open`, v23 donor inspection, `inspect_v23_pre_open` and its fixture | Exact v22 or v23 compiled manifests | `unsupported_version`; production `inspect_v23_pre_open` keeps `resource_limit`. No rebuild admitted |
| R7 | `SqliteRateOverrideUnit` head, preview, save, remove, receipt lookup (`RateRows`) | `routed_successor` skips the v21 marker (`sqlite_rate_overrides.cpp:638`) | [C3 / 872.5] With `verified_v24` in `routed_successor`: the head verifies, and manual save, removal and receipt replay match #727 and the v23 routed result byte-for-byte |
| R8 | `SqliteModifierActivationStore::current_definition` | `routed_successor`, else top row v14–v21 | [C6 / 872.8] The same result as the routed v23 control on main (STORAGE-036 `tests/qt/storage_036/reader_routing_tests.cpp`) |
| R9 | `SqliteFinancialRefundStore::lookup` | `routed_successor`, else v1–v21 classified | [C6] As at v23 (routed) |
| R10 | `SqliteMilestoneGroupStore::pending` | `routed_successor`, else v1–v21 classified | [C6] As at v23 (routed) |
| R11 | Milestone interruption `require_catalog` | `routed_successor`, else top row exactly v21 | [C6] As at v23 (routed) |
| R12 | `terminal_partition::selected` | `routed_successor`, else v19–v21 recognized | [C6] As at v23 (routed) |
| R13 | `ContributionReview::preview` (`contribution_review_journal.hpp`) | Terminal partition plus exact history, routed | [C6] As at v23 (routed) |
| R14 | API host start (`api_host.cpp`) | Inspect with the v10 manifest, which must be exactly current | `operation_refused` / `unavailable`, as at v22 and v23 |

The census (`git grep` for `subathon_migration_history`, `verified_v2x`, `inspect_store(`,
`SqliteMigrationRunner::enqueue`, `routed_successor` and the successor entry points over `server`, `desktop`,
`core`, `integrations`, `web` and `tools`) finds R1–R14, the manifest and inspection definitions, and #943's
successor files, which are the cited mechanism. `server/dev/main.cpp` is covered by R1 and R4 [02.6].

## Populated upgrade and first-write oracles

| Case | Expected |
| --- | --- |
| Populated v23 with root and one manual introduction, one replacement and one removal, plus exact and legacy plan values | Existing schema rows and stored data compare byte-for-byte by key, including each manual body, retained expired occurrences, evidence, current head and historical revisions. One empty table, `subathon_rate_sync_publication_occurrences`, and indexes `sqlite_autoindex_subathon_rate_sync_publication_occurrences_1` and `sqlite_autoindex_subathon_rate_sync_publication_occurrences_2` are added. Both indexes have NULL SQL. Legacy and exact plan values still hydrate. |
| Precommit failure after additive DDL | The prior catalog and all existing authoritative rows remain. The publication relation and both indexes are absent. A clean retry creates the three objects exactly once. |
| Changed publication with EUR/USD pinned at 3/2 and accepted EUR/GBP 4/5 | One new successor, typed decision and publication occurrence, no new manual occurrence. Head points to successor. The USD→GBP cross-rate is 8/15 and the manual pin body is unchanged. |
| Stale effective head | Insert one ROB1 row or verify identical bytes if retained. No effective decision, occurrence or head change. The fake owner seam retains one rebase and zero sync receipts. |
| Unchanged reuse | Insert one ROB1 row or verify identical bytes if retained. No effective decision, occurrence or head change. The fake owner seam retains one new sync receipt against the verified head and its original basis. |
| Sync decision missing its publication occurrence | Retained reads refuse with invalid stored data without repair. |
| Sync decision with a publication occurrence and a manual occurrence sharing its decision or successor revision | Retained reads refuse with invalid stored data without repair. |
| Publication occurrence names an unrelated existing ROB1 identity | Retained reads refuse with invalid stored data when the observation ref differs from the accepted-fetch ref in the typed decision, even if the FK resolves. |
| Publication occurrence references wrong existing successor or a manual decision | FK existence alone cannot certify these pairs. Writer or retained-read verification refuses with invalid stored data, without repair. |
| Missing canonical observation | FK rejects the staged row. No partial publication or resulting head change survives. |

## Numbered corrections

### Correction 01 r2: rebind to the merged predecessor

Correction 01 rebinds the slot-independent design reviewed at `8fc6dde9` to main
`26dc092e`, whose v23 head is #609's merge `58512144`. The v23 identity is
byte-identical to the pin. Mechanical items carry no decision. Each C item is
tagged with the advisor decision that authorizes it
([872.3–872.8](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7259704356),
[872.9](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7259796520)).

- **M1** — The header is rebound to `26dc092e` and `58512144`, with the v23 identity stated.
- **M2** — The step is "next free after the current head", bound to v24 (C1 / 872.3).
- **M3** — Step ID `rate-sync-publications-v1`. No earlier contract names one.
- **M4** — The projection grows from 294 to 297 objects: the table and two autoindexes with NULL SQL.
- **M5** — The statement is the reviewed DDL bytes without the terminal `;` and newline (812 UTF-8 bytes).
- **M6** — Provisional step digest and prefix (Catalog binding). A selected-driver fixture must confirm both.
- **M7** — The manifest budget is measured for the shape fixed by C2: 470,880 UTF-8 bytes. The implementation seals its compiled limit at the measured value. *Superseded by 02.1.*
- **M8** — The writer recognition budget is re-derived and stays unchanged at 12/187/1322 and 634/7334/693858. The v24 charge is 10/187/1009 and 328/3747/352983.
- **M9** — The binding-gate paragraph records results instead of open gates. No behavior sentence changed.
- **M10** — The DDL is byte-identical to the reviewed file. The logical contract is unchanged.
- **C1 / 872.3** — #872 binds v24. #221's v24 (221.4) and #777's v25 (777.3), including #777's "pre-v25" wording, are provisional and renumber mechanically in their own corrections.
- **C2 / 872.4** — A private, compiled, guarded, additive v23 → v24 advance, following #609's v23 precedent. The extension point is `sqlite_successor_catalog()`. Writer recognition and the advance both derive from it, and each later step (#730, #221, #816, #240, #776) adds exactly one entry. Only kind `additive` is implemented; a rebuild entry needs #609's stopped-writer executor behind the same list. Caller manifests above v22 stay refused. Production use stays gated by 609.16 and #855. *Detailed and corrected by 02.1, 02.3 and 02.4.*
- **C3 / 872.5** — #867 routes the rate-override family at v22+, and #872 adds only its own authenticated v24 identity. #872's implementation merge is gated on #867.
- **C4 / 872.6** — The exact plan and bundle gate `== 23` becomes the exact authenticated set {23, 24}, never `>= 23`. Unknown or forged heads refuse typed with no fallback. One frozen oracle member changes: STORAGE-021 `V23Drift::future` (`tests/qt/storage_021/control_tests.cpp:243–261`), handled under 872.11 (02.2). No other frozen oracle loses an assertion.
- **C5 / 872.7** — Rate revisions without a decision stay unchanged. §9 ("Provider updates preserve pins … Retain the fetched observations separately for provenance"; "store source provenance per snapshot") requires no refusal.
- **C6 / 872.8** — At v24, the terminal partition, Contribution Review, milestone routing and interruption, refund and modifier readers mirror main's v23 result at binding time. Today that result is a typed refusal.
- **C7 / M8** — The recognition budget re-derivation reproduces the sealed STORAGE-003 ledger exactly. No constant changes.

### Correction 02: initial review fix round 1

These items answer the Tier A initial review on PR #941, findings R872-1 to R872-6. Item 02.n answers R872-n. Derivations: `rebind-correction-02.md` (Review packet).

- **02.1 / R872-1** — The advance uses the runner and preflight path with the full compiled v1–v24 manifest, following `compile_v23` and the clock advance. The 470,880 figure in M7 measured the writer-recognition shape, which skips preflight, so it is not a manifest limit. All four `MigrationLimits` are re-derived: versions 24, id_bytes 55, schema_objects 297 (the default of 256 refuses), and manifest_utf8_bytes 2,232,302. See Catalog advance and extension point.
- **02.2 / R872-2, advisor [872.11](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7259923415)** — This is a tests-stage obligation; no test file changes in this stage.
  - [03.9 / V872-5, advisor [872.17](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7277911404)] The normal-reopen STORAGE-021 `V23Drift::future` specimen first builds a contiguous authenticated history prefix through the highest known entry N. For v24 it writes the real sealed ID and digest, either through the shipped writer path (`SuccessorAdvanceAccess`) or from the same seal (`sqlite_successor_catalog()`), never handwritten. It then appends exactly one unknown row at N + 1 (v25 today), keeping the specimen's existing ID and digest. Reason: the inspector checks `version == head + 1` before `version > manifest` (`sqlite_catalog_inspection.cpp:189–196`), so a gap would give `catalog_mismatch`. Precedent: #943 E11. The private-inspection specimen is unchanged.
  - Its expected `unsupported_version` stays frozen byte-for-byte.
  - A new case seeds a forged v24 row (correct ID, wrong digest) and expects `catalog_mismatch`.
  - An independent test review confirms two things: the assertion text is unchanged except for its specimen setup, and "private inspection: unknown head" is untouched. A fresh intended red follows.
  - [03.9] The `control_tests.cpp` edit lands in #872's tests stage as a revised baseline for a genuine specimen defect, approved by 872.17.
  - C4 is corrected to name this one member.
- **02.3 / R872-3** — The reader inventory and upgrade controls (R1–R14), the extension-point invariants and typed refusals, and the migration-catalog delta are now normative sections of this contract. R1 states both refusal reasons from 02.2.
- **02.4 / R872-4** — The `compile_v23` recompute-and-compare rule is stated for every entry. Refusal happens at runtime, at list compilation, with no compile-time claim. `kind` is removed until a rebuild step needs it.
- **02.5 / R872-5** — Restored: the codec stage "reviews the typed decision/occurrence codecs and reader dispatch together".
- **02.6 / R872-6** — `server/dev/main.cpp` is named in the census as covered by R1 and R4.
- **02.7 / R872-7, advisor [872.12](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7260050475)** — The successor guard runs none of the guarded runner's clock-only steps: no clock predecessor inspection, no empty-checkpoint check, no `verified_advance` → `{22, none}`. Populated clock rows are kept. After a committed advance the writer closes, and the owner reopens through the normal authenticated open path, as the advisor prefers. The lifecycle permits this: `close()` leaves `stopping_` unset, and `open()` admits a closed writer. Two advance controls are added. Class audit in `rebind-correction-02.md`.
- **02.8 / R872-8** — One wording for the admitted head: from v23 up to the compiled head; the compiled head itself is verified only.
- **02.9 / R872-9, advisor [872.13](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7260143058)** — Idle-only admission and a successor fence that holds through delivery, modelled on #609's `v23_reservation_` with the cited set and clear sites. The post-commit trigger is the successor flag plus the committed phase, never `advanced()`. The lease gap is stated. Controls (3) and (4) are added. Class audit in `rebind-correction-02.md`.

### Correction 03: rebind onto the merged successor mechanism

Per the plan on #872 ([7277555625](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7277555625)), after #943 and #867 merged. It
also carries the non-blocking Codex verification items V872-3 and V872-4
([receipt](https://github.com/Kernol12/subathon-bot-ai/pull/941#issuecomment-7260331057)). V872-1 and V872-2 were resolved in #943 (its K07, K08).

- **03.1** — The branch merges main `6b4472e5` by a plain merge commit. The v1–v23 inputs, the rate DDL and the codecs are byte-identical, and the DDL, digest, prefix and limits re-derive unchanged.
- **03.2** — The mechanism text of revision 1 is removed and cited instead: Catalog advance and extension point, Migration-catalog delta, and the 02.7 / 02.9 lifecycle paragraphs and controls (3) and (4). Items 02.1, 02.4, 02.7, 02.8 and 02.9 are superseded by #943 r5 (K01–K16), and 02.3 in part: its extension-point invariants, typed refusals and migration-catalog delta [03.11, C872-2]. RATES-015 keeps entry-dependent controls (1)–(3).
- **03.3** — The step is one sealed entry under #943 (v24, the first). Its limits are #943 K02's values. Its allowance {15, 812, 941, 1,052,097} equals #943 §5's cross-check. The provisional wording becomes the shipped-list gate.
- **03.4** — `verified_v24`, its `routed_successor` term and the {23, 24} plan gate are RATES-015's own changes (#943 L5, K10; #867 header).
- **03.5 / V872-3** — R5 now expects `unsupported_version` for the guarded clock advance, not `changed_basis`, and distinguishes the v21 probe manifest from the compiled v22 advance manifest.
- **03.6 / V872-4** — The 1,929-byte increment is split into 812 statement bytes and 1,117 projection bytes.
- **03.7** — The R1–R14 checks cite main `6b4472e5`. R7–R13 are routed by #867 at v22 and v23, so their v24 controls mirror the routed result (872.8). This supersedes C6's "today … a typed refusal" [03.11, C872-2]. The census adds #943's files.
- **03.8** — 02.2 is unchanged by the rebind (revised by 03.9). `V23Drift::future` still seeds v24 on main (`tests/qt/storage_021/control_tests.cpp:243–260`, run at `:1246`), and its revision belongs to this first entry (#943 §1).
- **03.9 / V872-5, advisor [872.17](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7277911404)** — 02.2's specimen builds a contiguous authenticated prefix through the highest entry from the real seal, then appends one unknown row at N + 1, as #943 E11 does. The frozen `unsupported_version` assertion and the private-inspection specimen are unchanged. The test edit is an approved revised baseline in the tests stage.
- **03.10 / V872-6** — R4 restores the canonical v22 `inspect` control on the upgraded store, next to the canonical v22 advance's dequeue refusal.
- **03.11 / C872-1, advisor [872.18](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7278344446)** — Appending the v24 entry changes #943's at-merge rows of `server_storage_035_suite` (`tests/qt/storage_035/suite_tests.cpp`) that pin the empty production list or N = 23. This is an anticipated per-entry update (#943 §1, L2, E01, E34). It supersedes C4's "one member" and "No other frozen oracle loses an assertion" claims; C4's text stays as it is. Class audit, every row of the suite:

  | Row (lines) | Pins today | Revised expectation |
  | --- | --- | --- |
  | E00 (`:116–121`) | `production().entries.empty()` | Exactly one entry: v24, `rate-sync-publications-v1`, digest `add365e2…8f3a`, prefix `de2ac39f…dbc7` |
  | E01 gate (`:26–27`, `:123–130`) | `merge_seal` {23, 55, 294, 2,073,591} / {12, 187, 640, 700,312}; recognized {22, 23}, admitted {23} | {24, 55, 297, 2,232,302} / {15, 812, 941, 1,052,097}; recognized {22, 23, 24}, admitted {23, 24}. These are script-derived from the shipped literals, as #943 B5 derived the v23 values, and are not copied from `compile_successor_catalog` output. They equal the closing reviewer's independent values |
  | E14 (`:281–293`) | A v23 store is verify-only: `expect_current(…, 23, 0)`, width 187, `history23()` | Verify-only at N = 24 on a v24 store that setup builds by one advance of the v23 copy and then reopens: `expect_current(…, 24, 0)`; the reading's width equals the sealed 812; head stays 24; history is v1–v23 plus the v24 row; a `WriteBatch` is admitted |
  | E38 (`:393–413`) | Admission on a v23 store; `expect_current(…, 23, 0)` | The same admission-turn `busy` checks, on the v24 store; neither submission runs; `expect_current(…, 24, 0)` |

  Unaffected, with reasons:
  - `initTestCase`/`build_v23`, E06, E07, E08, E09, E16, E20, E26, E33 and E40 do not depend on the list contents.
  - Both E01 real-preflight rows use explicit v1–v22 and v1–v23 manifests.
  - E27 (`:346–354`): the charge depends on the v23 store, not on the list.
  - E34 (`:380–391`) becomes meaningful: the fixture digests differ from `add365e2…`.
  - The fixture executables (`fixture_*_tests.cpp`) compile the fixture list.

  The `suite_tests.cpp` edits land in #872's tests stage together with the 872.17 `control_tests.cpp` revision, under independent test review and a fresh intended red. `sqlite-successor-catalog-v1.md` K17 states this rule for every entry.

### Correction 04: populated-upgrade oracle row 1 (advisor [872.20](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7283083987))

- **04.1 / V872T-2** — "Legacy and exact plan values still hydrate" in row 1 means v23 parity: after the v23 → v24 upgrade, stored legacy and exact plan bytes are preserved exactly, and every read behaves as at v23: legacy values hydrate, an exact anchor revision hydrates, and other exact revisions keep the shipped refusal (`sqlite_application_plans.cpp:391–395`). Control (1) and R3 cover it; hydration beyond the anchor is a new capability for another task.
- **04.2 / V872T-2** — "Retained expired occurrences" leaves row 1: no expired occurrence exists at upgrade time. Expiry first arises from an accepted update (`sqlite-rate-overrides-v1.md:259`, `rate_override.hpp:87`), so its retention belongs to the publication path. The row text above stays as it is.

## Review packet

Corrections 01 r2, 02 and 03 are kept untracked in the stage worktree, under
`build/RATE-SYNC-872/rebind-author/`. That folder holds the difference table, the
reader inventory with one upgrade control per reader, the budget arithmetic and the
probe results.

| Packet file | SHA-256 |
| --- | --- |
| `rebind-correction-01.md` | `e704f3bef34112c17c7098966f4fe64a089bc71e040a482a9234e4abfb6c75ff` |
| `sql-contract.md` (r2, source of this contract) | `bcb57c9a5ce76821135aef73852ca18d507db2efac324e3d7c18ed7390753a29` |
| `publication-occurrence.sql` | `3b80b74c3bc798d0450bdfb0fc7210e41fb85e34882493f334e689d0e393a121` |
| [`docs/contracts/rate-sync-publication-logic-v1.md`](rate-sync-publication-logic-v1.md) (reviewed logical contract, tracked) | `2b34d7869b5b8f4dfb1f4de71cd634e7fee142d1f0ece9bae53621ca8a77eeb1` |
| `probe/recognition-budget-output.txt` | `29cdda80c6c02d74723d99e821e88d8cfe562ee854937b5b68a41415c5dbe3a2` |
| `probe/digest-output.txt` | `afc19a3e828e438cb04ad2ca9826d3d1c446f0d79c665694c60e891a1e50f016` |
| `rebind-correction-02.md` | `b229f306eb93aa47badc80b3dd1c3fdefccf8a718d092e4ea0b7f84f8b0a014a` |
| `probe/advance-limits-output.txt` | `3d42b576a4349a6d85d0bb8c56b837a44496e991e9a07395ca9daa98e4273b80` |
| `rebind-correction-03.md` | `15393453de0fd3b6c695a77526e48ae0fc36257495c2e180781c8a7c7899c156` |
| `probe/v24-allowance-output.txt` | `72c6aaa2af3f8e4aad742ed82c7d1ac074015010b2e6a8fc323cc6a2bc6a85dd` |
| `probe/probe-output.txt` | `b7548348b9f848642628d73115d76c51cb457bc89f4ac19f86fdbd6a3f239594` |

## History

- [Advisor decisions 872.1–872.2](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7183364078) (2026-11-26):
  the typed publication occurrence and typed sync keys.
- [Tier A logical contract review](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7183481233) (2026-11-26):
  `contract.md` `2b34d786…eeb1` approved at `e287a94b`.
- [Tier A slot-independent SQL design approval](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7184368318)
  (2026-11-26): `sql-contract.md` `4640fea3…1c48` and `publication-occurrence.sql`
  `3b80b74c…a121` approved against `8fc6dde9`.
- [Advisor decision BOARD.1](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7259504265) (2026-11-29): Ready,
  with the rebind to the merged #609 as the first step.
- [STORAGE-035 #943](https://github.com/Kernol12/subathon-bot-ai/issues/943) merged as `6b4472e5`: the guarded successor catalog that this contract cites.
- [Advisor board.5 / resume plan](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7277555625) (2026-11-30).
