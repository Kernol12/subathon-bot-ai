# Accepted rate sync publication storage — revision 1

RATES-015 [#872](https://github.com/Kernol12/subathon-bot-ai/issues/872), Tier A. Specification v0.45 §9 / FX-06. This
contract extends the [#727 rate overrides](sqlite-rate-overrides-v1.md) and
[RATES-013 removal](sqlite-rate-override-removal-v1.md) storage with the
publication of accepted rate syncs, under the #402 publication delta
([402.10](https://github.com/Kernol12/subathon-bot-ai/issues/402#issuecomment-7182586392)). Review receipts for this revision
are PR comments. Earlier receipts are linked under History.

Draft rebound (correction 01) to protected main `26dc092e`, whose v23 head
is #609's merge `58512144`, and the reviewed #872 logical contract. The v23
identity equals the reviewed pin `8fc6dde9`. The DDL is additive. It binds
the next free step after the current head, which is v24 now [872.3], and
is applied by the guarded successor advance below [872.4].
The existing #727 observations, revisions, decisions, manual occurrences and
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
and revision relations, given the writer's cross-row equality. The digest,
prefix and manifest budget below are provisional until a selected-driver
fixture confirms them.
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

## Catalog binding

| Item | Value |
| --- | --- |
| Predecessor | v23 `exact-valuation-plan-revisions-rebuild-and-snapshots-v1`, step `236e9006…2de28`, prefix `cbadf8cc…76d9`, 294 objects |
| Step | Next free after the current head, bound to v24 [872.3]; ID `rate-sync-publications-v1`. #221's v24 (221.4) and #777's v25 (777.3) are provisional and renumber mechanically in their own corrections |
| Statement | `publication-occurrence.sql` without its terminal `;` and newline, 812 UTF-8 bytes |
| Projection | 297 objects: v23 plus the table and both autoindexes |
| Step digest | `add365e2e34bca62754db656035a1f0599365809f292bb8fea4a8ea9a5bb8f3a` |
| Prefix | `de2ac39f12d110fc9d2f1cb8ac61ea23b812c735118e41aef3491573d259dbc7` |
| Manifest budget [02.1] | The step adds 1,929 UTF-8 bytes over the v23 projection. The advance limits are listed under Catalog advance and extension point |
| Entry point [872.4; 02.1; 02.8] | A private, compiled, guarded, additive advance that admits an exactly authenticated head from v23 up to the compiled head (the compiled head itself is verified only), run by the migration runner with the full compiled v1–v24 manifest |
| Extension point [872.4; 02.4] | `sqlite_successor_catalog()`, specified under Catalog advance and extension point |
| Recognition [872.4, 872.6; M8] | Authenticated heads are exactly {22, 23} plus each entry version. The writer's recognition budget is unchanged at 12/187/1322 and 634/7334/693858; v24 charges 10/187/1009 and 328/3747/352983 |
| Exact plan dispatch [872.6] | Exact authenticated set {23, 24}, never `>= 23`. Unknown or forged heads refuse typed with no fallback |
| Rate readers [872.5] | #867 routes the rate-override family at v22+. #872 adds only its own authenticated v24 identity |
| Other reader families [872.8] | At v24 they mirror main's v23 result at binding time, which today is a typed refusal |
| Revisions without a decision [872.7] | Unchanged. The governing §9 sentences require pins to be preserved and provenance to be retained, not a refusal |

## Catalog advance and extension point

**Path [02.1].** The advance uses the runner and preflight path, with the full compiled v1–v24 manifest. It is built like #609's `compile_v23` (`sqlite_v23_rebuild.cpp:43–84`): the compiled v1–v22 manifest (`clock_checkpoint_manifest()`), the sealed v23 step, then each successor entry. The existing migration runner (`sqlite_migrations.cpp:238–299`) executes it under a successor guard. As in the clock advance, the compiled manifest replaces any supplied manifest. The guard admits an exactly authenticated head from v23 up to the compiled head. It applies the missing entries above a lower head, and only verifies the compiled head itself [02.8]. The clock guard's v21 predecessor rule is not reused. Writer recognition keeps its literal-digest path (`sqlite_writer.cpp:540–567`), which skips preflight, and derives its expected chain from the same compiled list.

**Preflight limits [02.1].** These are the advance's `MigrationLimits` for the v1–v24 manifest. The implementation seals each value at its measured requirement.

| Limit | Required | Default |
| --- | --- | --- |
| `versions` | ≥ 24 steps | 256 |
| `id_bytes` | ≥ 55, the longest ID (v23) | 128 |
| `schema_objects` | ≥ 297, the v24 projection (v22 has 292, v23 has 294) | 256, which refuses; set it to the final projection size, as the clock advance does |
| `manifest_utf8_bytes` | ≥ 2,232,302 (v21 cumulative 1,748,014, plus v22 161,912, v23 163,665 and v24 158,711) | 16,777,216 |

Preflight's fixed checks also apply: catalog format 1; store identity; starting versions 0–24, strictly increasing; consecutive step versions; unique valid IDs; every reserved catalog object present exactly; no duplicate objects. Writer session budgets (`StorageLimits`) are charged by the runner, and the implementation measures their trace.

**Extension point [872.4; 02.4].** `sqlite_successor_catalog()` is one ordered list of additive successor entries `{version, id, statements, projection, step digest, prefix}`, the same shape as `V23StepData`. Later steps (#730, #221, #816, #240, #776) each add exactly one entry.
- Versions are consecutive from 24. Each projection is the full catalog projection.
- Each prefix is SHA-256 of all earlier raw step digests followed by the entry's own digest.
- The list compiles once at first use, like `compiled_v23()`. Each entry's digest is recomputed from its statements and projection and compared with its literal digest, and the prefix chain is compared too. Any mismatch makes the whole list refuse with `invalid_manifest`, which in turn refuses both recognition and the advance. These are runtime typed refusals; no compile-time refusal is claimed.
- No `kind` field. A later step that needs a table rebuild (221.4) extends the entry shape in its own reviewed change.

**Typed refusals before SQL [C2].** The advance refuses before any SQL when:
- the list does not compile (`invalid_manifest`);
- the head is forged or unauthenticated (`catalog_mismatch`), or is newer than the list (`unsupported_version`);
- the head is below v23 (`unsupported_version`). v22 → v23 stays with #609's rebuild owner.

At the compiled head the advance verifies and applies nothing (`applied` 0) [02.8].

**No clock-only steps [02.7].** The successor guard runs none of the guarded runner's clock behaviours. It skips the clock predecessor inspection and its ledger (`sqlite_migrations.cpp:307–333`), and it skips the empty-checkpoint check (`post_empty`, `:23–25`, `:274–275`). Populated v23 stores keep every row byte-for-byte, including clock checkpoint and evidence rows. It does not set the clock `verified_advance` flag (`:277–278`), so the writer never sets the literal `{22, none}` (`sqlite_writer.cpp:1210–1217`).

**Writer after a committed advance [02.7].** The writer closes its connection after the commit, as the v23 retire path does (`sqlite_writer.cpp:1239–1240`), and releases its lease without setting `stopping_`. The completion reports the committed result. The owner then reopens through the normal authenticated `open()` (R1), which re-verifies the catalog, so no derived in-memory state survives. `open()` refuses only a stopping, already-open, wrong-thread or invalid-option writer (`:946–953`). Queued entries and error paths follow 02.9 below.

**Idle admission and fence [02.9].** The advance is admitted only on an idle writer: the owner thread, an open connection, not stopping, nothing active or scheduled, no Contribution Review active, an empty queue, and no live v23 reservation. These are the conditions of `V23RebuildAccess::acquire` (`sqlite_writer.cpp:1311–1316`); otherwise admission refuses `busy` before any SQL. Admission and queueing are one owner-thread call, as `acquire` plus `submit` (`:1311–1329`, `:1331–1347`). The advance is a single pending entry that owns a successor fence, modelled on `Pending::v23_fence` (`:1076–1080`), and is not routed through `enqueue_work`. Impl holds the fence as its own weak reference, a separate member from `v23_reservation_`, because the post-commit `close()` resets `v23_reservation_` (`:1124`). The fence is checked where main checks `v23_reservation_`: `enqueue` and `enqueue_work` return `busy` (`:987`, `:1007`), `run_idle_owner_work` returns `protocol_error` (`:1032`), and `V23RebuildAccess::acquire` and `ContributionReviewWriterAccess::acquire` refuse (`:1315`, `:1371`). Main sets `v23_reservation_` in `acquire` (`:1327`), owns it in the pending entry (`:1344`), and clears it by `pending.v23_fence.reset()` before delivery (`:1242`, then `:1246`), by `close()` (`:1123–1124`) and by `shutdown()` (`:1063–1064`). The successor fence differs in one respect: it is released only after the completion returns, when the dispatch-local pending entry (`:1225`) is destroyed after `complete()` (`:1258`). That touches no Impl state after user code (`:1256–1257`). `shutdown()` also clears it. A stop requested before dispatch skips the advance, and the completion reports `writer_unavailable`, as for the v23 job (`:1230`, `:1246`).

**Post-commit trigger [02.9].** The successor guard sets its own work-state flag after the final `inspect_store` equals the compiled head and before `commit()`. The disposition reads that flag together with the committed phase; it never uses `advanced()` (`:628`):
- committed, no error, value present: close without setting `stopping_`;
- committed with an error or no value: `stopping_ = true` and `close()`, as at `:1213–1215`;
- outcome unknown: the existing `make_unknown` → `fail_close_` stop-and-close path (`:842–851`);
- rolled back or not started: the writer stays open at its authenticated pre-advance head.

**Lease gap [02.9].** `close()` releases the in-process writer lease (`:1127`, registry at `:56–68`), and the reopen takes it again (`:958`). In between, another `SqliteWriter` in the same process could take the path, and the owner's reopen would then get `writer_already_open`. The lease never covers other processes. Production runs the advance only under the OPS-02 hold on a stopped server (#855), so no second writer is expected.

**Advance controls [02.7].** (1) A populated v23 store with clock checkpoint and evidence rows advances to v24 and keeps those rows byte-equal. (2) After the advance completes, the same process reopens the same `SqliteWriter`. It verifies head 24, admits the {23, 24} plan gate (R3) and refuses clock staging (R2). The writer is never observed at `{22, none}`. (3) [02.9] A `Work` and a `WriteBatch` submitted after admission and before the completion returns both get `busy` at enqueue. This holds when the owner reopens inside the completion and when it reopens later, and neither runs against the reopened writer. (4) [02.9] Admission on a non-idle writer refuses `busy`, with no SQL and no fence.

**Capability sets [C4].** Capability sets, such as the valuation-column heads {23, 24}, are exact literal sets next to their consumer. A later entry appends its own version in its own change (777 F3). Ranges are never used.

**Production gate [C2].** The production entry refuses (`resource_limit`, as `inspect_v23_pre_open` does) until the 609.16 ceilings are reviewed and #855 issues OPS-02 holds. Tests reach the advance only through a testing friend, as with `V23InspectionAccess`.

## Migration-catalog delta [C2]

- `sqlite_migrations.cpp:511`: versions above the protected v22 prefix are reserved for the private compiled owners, meaning the v23 rebuild and the successor list. Caller manifests above v22 stay refused before validation or SQL (R4).
- New private successor advance, for heads v23 and above only. It adds no caller-visible manifest and no generic successor recognition.
- `sqlite_writer.cpp:467`: a recognized protected head is 22, 23 or a compiled successor entry. The recognition budgets are unchanged (M8).
- `docs/contracts/migration-catalog-v1.md` names no v23 and needs no sentence change.

## Catalog readers and upgrade controls [02.3]

Each control builds a populated store at the protected predecessor, advances it to v24 through the successor advance, reopens it with a normal writer and calls the reader's normal entry. For the refusal cases it compares the main-file digest and WAL before and after.

| R | Reader (normal entry) | Version and marker check on main | Upgrade control at v24 |
| --- | --- | --- | --- |
| R1 | `SqliteWriter::open` → `inspect_writer_catalog` | Reserved tables, v1 ID and digest, ≥22 rows (`LIMIT 22`), `inspect_store` against sealed v22+v23; head 22 or 23 | Reopen succeeds with verified head 24 and governing policy, and a governed batch is admitted. A forged v24 row (correct ID, wrong digest) refuses `catalog_mismatch`. An unknown head one past the highest entry refuses `unsupported_version` [C4; 02.2 / 872.11]. Neither mutates. The charge stays within the unchanged caps (M8) |
| R2 | Clock checkpoint initial staging (`sqlite_application_bundle.cpp:124`) | `verified_v22()` exact | Returns `invalid_statement` and writes no rows, as at v23 |
| R3 | Plan full find and targeted read, bundle audit, hold, reference-capture ports | `verified_v23()` exact | The gate becomes the exact authenticated set {23, 24}, never `>= 23` [C4 / 872.6]. At v24, legacy and exact revisions return values byte-equal to the v23 read (STORAGE-021 owning-port pattern). The v23 controls stay as they are |
| R4 | `SqliteMigrationRunner::enqueue` (inspect, advance) | Rejects caller manifests above v22; a generic advance needs head 22 | Canonical v22 advance gets `unsupported_version` and inspect is refused typed, neither mutating. A caller v23 or v24 manifest gets `invalid_manifest` before SQL |
| R5 | Clock pre-open probe and guarded clock advance | `clock_predecessor_version` 21; v21 manifest | Probe gets `unsupported_version`. Guarded advance gets `changed_basis`. File unchanged |
| R6 | `inspect_v22_pre_open`, v23 donor inspection, `inspect_v23_pre_open` and its fixture | Exact v22 or v23 compiled manifests | Each gets `unsupported_version`, except production `inspect_v23_pre_open`, which still gets `resource_limit`. No rebuild is admitted |
| R7 | `SqliteRateOverrideUnit` head, preview, save, remove, receipt lookup (`RateRows`) | Top history row v17–v21 on main | [C3 / 872.5] #867 routes this family at v22+. #872 adds only its own authenticated v24 identity to #867's routing. Control at v24: the head verifies, and manual save, removal and receipt replay match #727 and the v23 routed result byte-for-byte. A forged v24 refuses typed. Needs #867 merged (native link #872 → #867, which gates only the implementation merge) |
| R8 | `SqliteModifierActivationStore::current_definition` (`ModifierRows`) | Top row v14–v21 | [C6 / 872.8] Mirrors main's v23 result at binding time, which today is `invalid_stored_data` with no mutation |
| R9 | `SqliteFinancialRefundStore::lookup` (`sqlite_financial_catalog.hpp:20`) | v1–v21 classified; otherwise NULL | [C6 / 872.8] Mirrors v23, which today is `invalid_stored_data` |
| R10 | `SqliteMilestoneGroupStore::pending` (`sqlite_milestone_detail.hpp:120`) | v1–v21 classified | [C6 / 872.8] Mirrors v23, which today is `invalid_stored_data` |
| R11 | Milestone interruption `require_catalog` (`sqlite_milestone_interruption.cpp:107`) | Top row exactly v21 | [C6 / 872.8] Mirrors v23, which today is `invalid_stored_data` |
| R12 | `terminal_partition::selected` (`sqlite_terminal_partition.hpp:19`) | v19–v21 recognized, below v19 legacy, otherwise invalid | [C6 / 872.8] Mirrors v23, which today is `invalid_stored_data` |
| R13 | `ContributionReview::preview` (`contribution_review_journal.hpp:49`) | Terminal partition plus exact history equality | [C6 / 872.8] Mirrors v23, which today is `ReviewRefusal::unavailable` before policy projection |
| R14 | API host start (`api_host.cpp:1053`) | Inspect with the v10 manifest, which must be exactly current | `operation_refused`/`unavailable`, as at v22 and v23 (dev skeleton) |

No other file in `server/src` reads `subathon_migration_history`, calls `verified_v2x`, or calls `inspect_store`. `server/dev/main.cpp` (the `subathon_dev_server` executable) is covered by R1 and R4: it advances only a new file, and it opens an existing store through R1 [02.6]. The remaining repositories make schema assumptions only, and the populated byte-equality oracle covers them. For R8–R13 [C6], "mirror" means each family's v24 control asserts the same typed result as its v23 control on main at the binding commit. If #867 has routed a family by then, the control asserts the routed result, and #872 adds only its v24 identity.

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
  - The STORAGE-021 `V23Drift::future` specimen version becomes "one past the highest authenticated successor version", computed from `sqlite_successor_catalog()`. If no production seam allows that, it uses a far-future literal that is shown to reach the same refusal path.
  - Its expected `unsupported_version` stays frozen byte-for-byte.
  - A new case seeds a forged v24 row (correct ID, wrong digest) and expects `catalog_mismatch`.
  - An independent test review confirms two things: the assertion text is unchanged except for its version source, and "private inspection: unknown head" is untouched. A fresh intended red follows.
  - C4 is corrected to name this one member.
- **02.3 / R872-3** — The reader inventory and upgrade controls (R1–R14), the extension-point invariants and typed refusals, and the migration-catalog delta are now normative sections of this contract. R1 states both refusal reasons from 02.2.
- **02.4 / R872-4** — The `compile_v23` recompute-and-compare rule is stated for every entry. Refusal happens at runtime, at list compilation, with no compile-time claim. `kind` is removed until a rebuild step needs it.
- **02.5 / R872-5** — Restored: the codec stage "reviews the typed decision/occurrence codecs and reader dispatch together".
- **02.6 / R872-6** — `server/dev/main.cpp` is named in the census as covered by R1 and R4.
- **02.7 / R872-7, advisor [872.12](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7260050475)** — The successor guard runs none of the guarded runner's clock-only steps: no clock predecessor inspection, no empty-checkpoint check, no `verified_advance` → `{22, none}`. Populated clock rows are kept. After a committed advance the writer closes, and the owner reopens through the normal authenticated open path, as the advisor prefers. The lifecycle permits this: `close()` leaves `stopping_` unset, and `open()` admits a closed writer. Two advance controls are added. Class audit in `rebind-correction-02.md`.
- **02.8 / R872-8** — One wording for the admitted head: from v23 up to the compiled head; the compiled head itself is verified only.
- **02.9 / R872-9, advisor [872.13](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7260143058)** — Idle-only admission and a successor fence that holds through delivery, modelled on #609's `v23_reservation_` with the cited set and clear sites. The post-commit trigger is the successor flag plus the committed phase, never `advanced()`. The lease gap is stated. Controls (3) and (4) are added. Class audit in `rebind-correction-02.md`.

## Review packet

Corrections 01 r2 and 02 are kept untracked in the stage worktree, under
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
