# SQLite scene drafts v1 (M1)

## 1. Scope

#1262, specification §11 and #431 comment 7551839273 §§1–3,5 assign
`SqliteSceneDraftRepository` the durable part of #433. The port is
`server/include/subathon/server/scene_drafts.hpp` (P), unchanged.
[Scene document §6](scene-document-v1.md) and #433 comments 7552339844 and
7552342696 (N) govern. Only the server stores drafts. Live selection, publication,
restore, assets, undo/redo, discard, transport and editor work stay separate.
No limit changes here.

## 2. Catalog entry and rows

Under [successor catalog](sqlite-successor-catalog-v1.md) (SC) L1–L7,
append v32 `scene-drafts-v1` after v31 `overlay-grants-v1` (#1262 board.216).
#1574 appends v33 (sqlite-historical-display-v1.md), #1616 v34 (sqlite-rate-sync-state-v1.md), #1682 v35 (sqlite-setup-sections-v1.md), #1875 v36 (storage-007-restore-v1.md), #1588 v37 (sqlite-timer-adjustments-v1.md), #445 v38 (sqlite-scene-publications-v1.md). #730 takes the next free number when it resumes.
Each block is one statement in order, LF between lines, no final LF.
Both installation keys follow v31 (overlay grants §3, 1262.2 E4).

```sql
CREATE TABLE subathon_scene_drafts(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 scene_id BLOB NOT NULL CHECK(typeof(scene_id)='blob' AND length(scene_id) BETWEEN 1 AND 65536),
 draft_id BLOB NOT NULL CHECK(typeof(draft_id)='blob' AND length(draft_id) BETWEEN 1 AND 65536),
 head_id BLOB NOT NULL CHECK(typeof(head_id)='blob' AND length(head_id) BETWEEN 1 AND 65536),
 base_id BLOB CHECK(base_id IS NULL OR (typeof(base_id)='blob' AND length(base_id) BETWEEN 1 AND 65536)),
 PRIMARY KEY(installation_ref,scene_id,draft_id),
 FOREIGN KEY(installation_ref) REFERENCES subathon_account_installation(installation_ref),
 FOREIGN KEY(installation_ref,scene_id,draft_id,head_id) REFERENCES subathon_scene_revisions(installation_ref,scene_id,draft_id,revision_id))
```

```sql
CREATE TABLE subathon_scene_revisions(
 installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND 4096),
 scene_id BLOB NOT NULL CHECK(typeof(scene_id)='blob' AND length(scene_id) BETWEEN 1 AND 65536),
 revision_id BLOB NOT NULL CHECK(typeof(revision_id)='blob' AND length(revision_id) BETWEEN 1 AND 65536),
 draft_id BLOB NOT NULL CHECK(typeof(draft_id)='blob' AND length(draft_id) BETWEEN 1 AND 65536),
 parent_id BLOB CHECK(parent_id IS NULL OR (typeof(parent_id)='blob' AND length(parent_id) BETWEEN 1 AND 65536 AND parent_id<>revision_id)),
 content BLOB NOT NULL CHECK(typeof(content)='blob' AND length(content) BETWEEN 1 AND 18874368),
 PRIMARY KEY(installation_ref,scene_id,revision_id),
 UNIQUE(installation_ref,scene_id,draft_id,revision_id),
 FOREIGN KEY(installation_ref,scene_id,draft_id) REFERENCES subathon_scene_drafts(installation_ref,scene_id,draft_id) DEFERRABLE INITIALLY DEFERRED,
 FOREIGN KEY(installation_ref,scene_id,draft_id,parent_id) REFERENCES subathon_scene_revisions(installation_ref,scene_id,draft_id,revision_id))
```

Keep all prior objects, rows and history bytes. Add the two tables and
`sqlite_autoindex_subathon_scene_drafts_1`, `sqlite_autoindex_subathon_scene_revisions_1`
and `sqlite_autoindex_subathon_scene_revisions_2` with NULL index SQL.
Use the full sorted 380-object projection and [migration framing](migration-catalog-v1.md)
for the step digest. Seal the prefix over raw step digests 1 through 32.

SceneId belongs to an installation (scene document lines 20–43). Bind the
server's singleton installation, never caller-selected scope. The draft FK
anchors ownership. Revisions carry that key for independent scoped lookup
and inherit the installation FK through the draft. Defer only this draft
link so the first revision can precede its draft. Head and parent reference
the same draft. NULL base means KnownNoLive only, otherwise store PublicationId
verbatim (P15–31, N-10, verification by #445). NULL parent means create only.
Keep every draft key and revision permanently in M1. Future discard must keep
the reservation across restarts (N-2). Other scenes have independent keys.

## 3. Private storage bytes

P35–43 requires equal typed content. There is no existing scene codec on
this base. Use the following server-only format, frozen to `scene_document.hpp`
lines 20–332 at ce6c3be8. No scene JSON input, export or schema change
([validation](scene-schema-validation-v1.md) lines 204–211,257–260, Q3).

* Start with ASCII `SCD` and one byte 1. Store SceneContent in order —
  model_version, scene, revision, label, intended_outputs, required_features,
  canvas, roots, nodes, styles, external_references, media_attachments.
* Concatenate nested fields recursively in that header's declaration order,
  with no padding. Vectors start with a four-byte unsigned big-endian count,
  then elements in original order. Strings (including IDs, decimal spellings,
  Text and versions) start with the same kind of byte count, then exact bytes.
  Preserve NULs, repeated values and order. Never normalize or use floating point.
* Use the one-byte tags below (1262.2 E3). Only the chosen body follows a
  variant tag. Empty structs take zero bytes. Bool and optional take one byte
  (0 false/absent, 1 true/present), then any present value. RGBA channels and
  face take one unsigned byte each, weight two unsigned big-endian bytes.

| Type or field | Fixed decimal byte values |
| --- | --- |
| SceneFit | 0 aspect_fit, 1 crop, 2 stretch |
| SceneOutput | 0 native, 1 browser |
| SceneReferenceKind | 0 timer_binding, 1 text_binding, 2 progress_binding, 3 recent_support_binding, 4 announcement_binding, 5 element_bindings, 6 condition, 7 animation, 8 formatting, 9 presentation_layout, 10 visual_asset, 11 font, 12 media_attachment, 13 package |
| AnnouncementContentKind | 0 event, 1 milestone |
| SceneBindingAttachment | 0 NoBindingAttachment, 1 SceneReference |
| SceneVisibility | 0 StaticVisible, 1 StaticHidden, 2 SceneReference |
| TextContent.content | 0 LiteralText, 1 SceneReference |
| SceneNodeContent | 0 TimerContent, 1 TextContent, 2 ProgressContent, 3 ImageContent, 4 ShapeContent, 5 GroupContent, 6 RecentSupportContent, 7 AnnouncementContent |
| SceneFill | 0 NoFill, 1 Rgba |
| TextHorizontalAlignment | 0 start, 1 center, 2 end |
| TextVerticalAlignment | 0 top, 1 center, 2 bottom |
| TextWrapping | 0 none, 1 word |
| TextOverflow | 0 clip, 1 visible |
| FontSlant | 0 upright, 1 italic, 2 oblique |
| SceneStyleBody | 0 TextStyle, 1 VisualStyle, 2 RectangleStyle, 3 EllipseStyle, 4 LineStyle, 5 GroupStyle, 6 ProgressStyle, 7 RecentSupportStyle, 8 AnnouncementStyle |

No valid v1 content contains SceneReferenceKind 8 or 13. The change that first allows one adds its hand-written byte example.
Tests pin one complete byte example written by hand from these rules.
Before allocation check lengths, counts, remaining input and cumulative sums
with checked arithmetic. Enforce all SceneStructureLimits (lines 39–52),
one or two outputs, feature grammar (64 bytes), exact version literals,
declared tags and scalar ranges. Check the aggregate as in `scene_document.cpp`
323–414 including repeated uses and the index. Require exact end, successful
`validate_scene_content`, matching row IDs and canonical re-encoding. Unknown
versions, invalid values and bad framing are stored damage (§5).

## 4. Size and session budgets

`scene_document.hpp:51` allows 16,777,216 variable bytes. Framing and fixed
fields cost at most 128 for header, top-level and canvas, 4 per feature
and placement, 80 per node and style excluding references and placements,
and 16 per external use or index entry (three lengths and at most three tags).
Thus 16,777,216 + 128 + 4 × (256 + 4,096) + 80 × 8,192 + 16 × 65,536
= 18,498,688 bytes, within the 18,874,368-byte column bound.

[Writer work](writer-transactions-v1.md) (WT) lines 214–231 and
`server/src/sqlite_connection.hpp:92–120` charge 8 per value plus byte
payload, cumulative over work. No additional byte cap per ordinary row or cell.

| Source | Statement count / UTF-8 width | Bound bytes / result rows / result bytes | Use |
| --- | --- | --- | --- |
| `server/include/subathon/server/sqlite_writer.hpp:49–55` | 64 / 65,536 | 1,048,576 / 1,024 / 1,048,576 | Defaults cannot cover a maximum write or read |
| `server/src/program/writer_profile.hpp:17–22,41–51` | 4,096 / 65,536 | 33,554,432 / 8,192 / 33,554,432 | Ordinary writes and reads, including retries |
| `server/src/sqlite_successor_catalog.cpp:17`, SC §5, FS6 | 256 / 65,536 | 0 (fresh 45) / 4,096 / 4,194,304 | Catalog only, no scene payload |

Keep the shipped profile. Bind and fetch at most one content blob each per call.
Reuse lookups within the transaction (including misses, updating on writes).
Allow 32 statements, 32 result rows and 64 other cells per direction at most,
each ≤65,536 bytes (installation ≤4,096 per `program/startup.cpp:35–36` and `sqlite_account_sessions.hpp:34`).
A full draft row costs at most 266,280 bytes and a revision row 19,140,656,
including cell charges (1262.2 E2, E4, E6).
Each direction thus fits 18,874,368 + 8 + 64 × 65,544 = 23,069,192 bytes.
Check SQL types and lengths before fetching payloads. Distinguish
invalid fields from genuine NULLs. Preflight results against remaining limits. Insufficient capacity fails closed.
Never split a mutation, truncate content or raise a writer limit.

## 5. Open and transactions

SC §§6–8a and `program/startup.cpp:100–158` govern fresh creation, reopen
and verification. Production creates the whole prefix only on proved empty or
verifies v38. Only tests perform guarded advance and reopen on populated older
heads. Deployment remains #855.
Require authenticated history, projection, integrity, FKs and matching
installation before draft use. Never seed missing data on restart.

On use check selected rows only (1262.2 E1, overlay grants §4). Check types, lengths,
keys and links for both tables and §3 content for selected revisions. Damage or
disagreement means storage failure, never absence, partial results or repair
(P50–68, [architecture](../ARCHITECTURE.md) lines 41–52).

WT lines 37–60,122–159 and P50–75,124–149 apply to every primitive.
Enter one ordinary `enqueue_work` body on the authoritative Qt owner with
owned input. Bind the adapter to its SqliteWorkContext for this call only.
No second connection, event pumping, nested work or deferred commit.

* `begin` calls context.begin once (BEGIN IMMEDIATE), requires the exact
  v32, v33, v34, v35, v36, v37 or v38 witness and verifies singleton 1 against the bound installation.
* `find_draft` and `find_revision` read by their full primary keys. Return
  the complete owned record or nullopt on a proved miss. See own writes,
  including the pending first revision before its draft exists (fake lines 5–7).
* `insert_revision` inserts exactly one immutable row with §3 bytes and
  the supplied parent. No overwrite. `put_draft` inserts its matching first
  draft or updates only the head against the matching old head
  (new revision's parent) and unchanged base. Require exactly one change.
* `commit` checks the pair and performs the session's synchronous COMMIT.
  Destruction without commit calls nonthrowing cleanup. Roll back any active failed transaction.
  Known uncommitted failure at any throwing step raises `SceneDraftStorageError`
  after establishing no commit (N-4). This includes busy, constraint, budget,
  gate and data failures. Cleanup uncertainty follows §6.

`SceneDrafts` alone classifies requests (`scene_drafts.cpp:19–93`, N-3,5,9).
Valid request IDs are a caller precondition (#1286). N-1 leaves retired
NodeId non-reuse to the downstream generator. Content refusal precedes
scene_mismatch, both before begin. Within one transaction check replay,
draft_exists or draft_not_found, stale_head, then revision_id_reused.
Equal content, draft and parent (and base for create) replay the
original head and fixed base even after later edits. Replay and refusal do
no writes and never commit. Keep their result local until normal return and
confirmed cleanup (WT matrix, missing_transaction before begin or not_committed
after rollback). Only fresh acceptance inserts, moves the head and commits.
Release fresh acceptance only on normal committed completion with its result.
Keep replay/refusal in an owned per-call slot checked against that work's
terminal state. The writer supplies no success payload for these paths.
Admission rejection runs no port operation and returns no scene result.

## 6. Lost acknowledgement

WT lines 169–195, WT19 and [writer corrections](sqlite-writer-v1-corrections.md)
2,6,7 govern N-4. Propagate the uncertain writer failure unchanged.
The caller gets neither SceneDraftResult nor SceneDraftStorageError.
Discard provisional answers on cleanup failure. The writer reports outcome_unknown /
uncertain_outcome, closes and latches the path until process restart. A committed
work exception preserves the commit without a success payload. Never resubmit automatically.

After restart the caller may repeat the identical request (1262.2 point 4, N-3).
The §5 transaction reads the proposed revision and draft. A match returns the original
acceptance with replayed true even after later edits. Otherwise normal rules apply,
including fresh acceptance or stale_head if the draft moved. No journal, retained
pre-state or separate reconciliation. Without the request the caller reads the current draft head.

## 7. Reader inventory and catalog controls

SC L5–L7, K17 and [workflow](../AGENT_WORKFLOW.md) lines 468–471 require
one normal-entry control per reader on a populated v31 store advanced through
the guarded test entry and reopened at v32. Also cover the full v23 path.
Use [R1–R18](credential-removal-sql-v1.md) and [later readers](connector-intake-holds-v1.md#5-existing-readers-first-catalog-review-packet)
with these current gates. Ranges below enumerate exact witnesses, never a
runtime range test. Add only `CatalogWriterAccess::verified_v32` (exact
version, ID and digest) to each retaining gate. Match v31 results and bytes
except for the stated head changes. Keep refusals nonmutating.

| Reader | Current marker and v32 control |
| --- | --- |
| R1 writer open | v22–31 sealed history, ID, digest and schema. Verify v32 and governed batch, forged digest catalog_mismatch, v33 unsupported_version |
| R2 initial clock | v22 or routed v23–31. Empty succeeds, populated invalid_statement |
| R3 plan find and targeted read, bundle audit, hold and reference capture | v23–31 exact valuation gates, preserve legacy and exact reads |
| R4 caller migration | Above v22 invalid_manifest, v22 inspection and advance unsupported_version |
| R5 clock probe and advance | v21 predecessor, v22 manifest, both unsupported_version |
| R6 pre-open v22, donor and v23 probes | Exact v22/v23 manifests refuse future versions, production v23 probe keeps resource_limit |
| R7 manual and synced rates | v17–21 marker or routed v22–31, sync relation v24–31. Preserve head, save, remove and replay |
| R8 modifier, R9 refund, R10 pending milestones | v14–21, v1–21, v1–21 respectively or routed v22–31. Preserve each lookup |
| R11 interruption, R12 terminal partition, R13 review, R18 clock follow | v21, v19–21, terminal and v21 history, governed checkpoint respectively. Preserve each routed v22–31 path |
| R14 API host and program | Reference v10 inspection refuses. Production verifies compiled tail, including program restart |
| R15 connector and FX credentials, R16 accounts and permissions | Column and installation checks, no head marker. Preserve reads and writes |
| R17 rule host | v25–31 and last entry. Require v32 last, reject v31 as stale |
| Contributions and review manifest checks, direct receipt and intake readers listed in the later inventory | No new marker. Exercise each with extra objects present |
| Settlement carriers, identity producers, connector holds | v26–31, v27–31, v28–31 respectively. Preserve each stored result |
| Twitch management audit, live intake, rule handover and host custody, overlay issue and check | Audit v29–31, custody v30–31, overlay v31. Retain each gate at v32 |

In this PR (1262.2 points 2–3), add identity, witness and routing respectively to
`sqlite_successor_catalog.hpp`, `sqlite_migration_inspection.hpp` and `sqlite_successor_readers.hpp`.
Update only comments in `identity_store.hpp` and `rule_chain_state.hpp`. Keep public declarations unchanged.
Extend overlay-grants-v1.md lines 68 and 95 and twitch-management-audit-v1.md line 100 to v32.

Under #431 §5, add independent v32 vectors to `migration_catalog_vectors.json`
and check them in `sqlite_migration_tests.cpp`, preserving the sample vectors.
Extend `storage_035` entry, suite and fresh-store tests (E00, E01, E14, E38,
X01–X15 and every production-tail pin), preserving fixed predecessor and
fixture identities. Check digest, prefix, seals, history, advancement, reopen,
recognition charge and refusal. Register the adapter and real-SQL suite in
server and tests/qt CMake, qt preset closure and required qt job.

## 8. Examples

P77–149 and §§2–7. One installation and scene unless specified. D points
to its head, A→B means B records parent A. L is a PublicationId. Live state
never changes. Acceptance shows the resulting head and replayed flag.

| Before | Operation | Stored after | Result |
| --- | --- | --- | --- |
| Empty | Create D, A, KnownNoLive | D=A, A root, NULL base | Accepted A, false |
| Empty | Create D, A on L | D=A, A root, base L | Accepted A, false |
| D=A on L | Edit A to B | D=B on L, A→B | Accepted B, false |
| Empty | Create D with maximum valid B, reopen and read | D=B, B root | Equal typed record |
| D=B, A→B | Repeat original create A | Unchanged | Accepted A, true |
| D=C, A→B→C | Repeat edit A to B | Unchanged | Accepted B, true |
| D=B, A→B | Repeat create A with changed base | Unchanged | draft_exists |
| Empty | Edit missing D | Unchanged | draft_not_found |
| D=B | Edit expecting A | Unchanged | stale_head |
| D=B, A→B | Edit B reusing A | Unchanged | revision_id_reused |
| D=B | Create D, B in another scene | Second D=B and root B | Accepted B, false |
| Empty | Invalid model version | Unchanged | SceneContentRefusal |
| Empty | Valid content of another scene | Unchanged | scene_mismatch |
| D=A | Fail head update after inserting B | Unchanged | SceneDraftStorageError |
| D=A | Edit A to B lands, answer lost. Repeat after restart | D=B, A→B once | Accepted B, true |
| D=A | Edit A to B does not land, answer lost. Repeat after restart | D=B, A→B once | Accepted B, false |
| Unknown storage version | Read that revision | Unchanged | Storage failure, no records |
| Damaged selected row | Read that row | Unchanged | Storage failure on use, no records |
| Fresh database | Initialize and reopen | v32, both tables empty | Verified v32 |
| Populated v31 | Production startup | Unchanged | feature_not_implemented at catalog gate |
| Populated v31 | Guarded test advance | v32, both tables empty | One applied, earlier bytes intact |

## 9. Dependencies and catalog prerequisite

[SQLite writer](sqlite-writer-v1.md) lines 10–29,59–85,96–110 and WT
contract Qt SQL owner affinity, positional QByteArray bindings, owned results,
SQLite ≥3.43, WAL, FULL and foreign keys. Deferred FKs and BLOB checks have
source precedent in `sqlite_successor_entries.cpp:59–60,315–338`.
Qt Core SHA-256 use is observed in `sqlite_successor_catalog.cpp:199–207`. Actual driver
row capacity and round trips on a deployment are unknown. Require qualification
with maximum rows on real QSQLITE before claiming support. Assume no recovery
from a timeout or Qt allocation failure (writer correction 11).

The catalog-schedule issue #1523 (SC K21, 1262.2 point 1) has merged.
The guarded successor advance inspects only at the start and end of one BEGIN IMMEDIATE
transaction. Run compiled additive steps and ordered history appends. Roll back on any
final schema or digest mismatch. Tests check every intermediate projection.
Caps and earlier migration paths stay unchanged.

With K21, §2 adds 2,241 projection bytes and 1,931 statement bytes.
SC §4 limits are (32, 55, 380, 3783363). One v32 inspection costs 415 rows
and 443,415 bytes. The advance from v23 uses 60 statements, 735 rows and
793,571 bytes. Rows and bytes peak at v32. The SC §5 seal is (60, 3564, 830, 886830)
and the FS6 seal is (229, 8804, 417, 443438). Each lists statements, width,
rows and result bytes. E2 and E4 shorten each statement by 63 bytes,
reducing the ruling's estimate by 252 per v32 inspection and 504 at peak.

## 10. Current creation (433.11)

The shipped catalog uses format 2 and the verified release witness. Within the draft transaction, after replay and draft existence but before revision reuse, a fresh create compares its base with this installation’s latest publication of the scene. Only equal publication IDs or two proved absences match. Mismatch gives stale_head. An unknown or damaged selection raises SceneDraftStorageError after known rollback. Edits and retries keep the original base even when no publication matches it. The empty-draft example on L now requires L live. Earlier versions and their examples describe the earlier program.
