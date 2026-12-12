# STORAGE-041 keyed durable recovery storage v1

Task #835, "[STORAGE-003] Map pause signals and keyed durable recovery", task ID STORAGE-041
(advisor 835.1). Tier A, module storage. Contract stage C1, base main `e25bae6d`. Status:
proposal for the independent Tier A contract review. Nothing here is implemented or tested.

**Sources.** "r3 l.N": STORAGE-003 r3, #318 comment 7062487409 (sha256 `1b265c92…8d91`).
"fix2 l.N": the 182 A writer/catalog prerequisite fix2 (sha256 `1ea6643d…26dd`), found by this
stage and bound under 835.2 ("bind to it if found"). Allowance: #1252,
`server/src/keyed_recovery_writer_access.hpp`. "keyed.hpp": #1133's
`core/include/subathon/core/downtime_recovery_keyed.hpp`. "v22":
`server/src/sqlite_v22_catalog.cpp`. Specification v0.45 §4 "Recovery checkpoints
and review", TIMER-08 and TIMER-09 govern behaviour. **NEW** marks a decision made here;
**ASSUMPTION** marks a reading for review. Every other rule restates a cited source. Open
questions Q1-Q4 for the advisor are in the C1 evidence `open-questions.md`.

## 1. Scope

Not owned: kind 3–6 bodies and #720 hydration (Q2), live projection, cadence and Review
workload (#836), host and catalog selection (#294).

## 2. Evidence kinds (fix2 l.50)

| Kind | Meaning | Link | Used here |
| --- | --- | --- | --- |
| 0 | Revision root: operation identity, `member_count` includes the root (fix2 l.49) | none | §3 |
| 1 | Immutable episode admission | none | §3–§8 |
| 2 | Immutable resolution of its matching kind 1 | kind 1 | §9 |
| 3 | Keyed #720 admission | none | Q2 |
| 4 | Genuine or reconciled stop | kind 3 | Q2 |
| 5 | Immutable epoch/zone binding | none | Q2 |
| 6 | Terminal demotion; never expiry | kind 3 | Q2 |
| 7 | One chunk (page) of one evidence document | its typed parent | §4 |

Shape: v22:461, page_once :390-391, episode_once :382-383; same DDL on v23-v25. **No new
successor head or migration is needed for §3–§9.** No kind is assigned here: fix2 and 835.2's
fallback agree on kind 1 (episode) and kind 7 (pages); the review checks the binding.

## 3. The keyed episode revision

- **L1.** Review admission (r3 l.93-95) is one adopted keyed-recovery work with one COMMIT
  (r3 l.43), admitted through `KeyedRecoveryWriterAccess::enqueue` with the increment of §7.
- **L2.** It appends revision r+1 through the #834 follow (`sqlite_clock_follow_p.hpp:6-8`):
  root (r+1, 0); episode (r+1, 1); NEW: pages (r+1, 1+k), k = 1 … N, directly after their
  parent. `member_count` = 2 + N (N = 0 when inline).
- **L3.** Write order: root, episode, pages in ascending k, then the slot CAS. The page link is
  an immediate (non-deferrable) foreign key (v22:461), so the parent precedes its pages.
- **L4.** The slot CAS advances generation and revision as #834 does and sets the pending pair
  to (r+1, 1). The pending pair exists iff the slot pause mask has RecoveryReview (fix2 l.50).
- **L5.** Episode row: installation, timer, lineage = the slot document's (§11); base_token,
  configuration_ref = the new head's; ledger_revision = the slot's; episode_ref §6; document §4.
- **L6.** Page rows share the parent's revision, installation, timer, lineage, base_token,
  configuration_ref and ledger_revision; operation fields, episode_ref and schedule fields are
  NULL; link = (r+1, 1); `page_no` = k (fix2 l.51; v22:461 CHECKs).
- **L7.** Before COMMIT the same session reads back the joined head/slot/root (#834), the
  parent with its fanout (§8 V1-V2) and every page (§8 V3), and compares each with what it
  bound (r3 l.224). A mismatch refuses the unit before COMMIT.
- **L8.** #834's follow refuses a root whose `member_count` is not 1
  (`sqlite_clock_follow.cpp:315`). NEW: the follow accepts `member_count` ≥ 1 and leaves member
  checking to the reader of each member (§8); every other follow check is unchanged.
- **L9.** A duplicate page or a second kind-1 row for the same (installation, episode_ref) is
  refused by its unique index; the work ends with the writer's SQL error and known rollback.

## 4. Framing and paging (fix2 l.51)

All integers are big-endian. The `document` of a kind-1 or kind-2 row is one of:

| Form | Bytes | Total |
| --- | --- | --- |
| Inline | tag `00`, u32 body length B, body | 5 + B, with 1 ≤ B ≤ 262,139 |
| Chunked | tag `01`, u32 total T, u32 count N, 32-byte SHA-256 of the body | 41 |

- **F1.** Inline iff the body has at most 262,139 bytes; chunked iff it has more. A chunked
  parent with T ≤ 262,139 is non-canonical.
- **F2.** N = ceil(T / 262,144). Pages 1 … N−1 hold exactly 262,144 bytes; page N holds
  T − (N−1) × 262,144 bytes, a full page on an exact multiple. Page k holds body bytes
  [(k−1) × 262,144, min(k × 262,144, T)). Pages carry raw bytes and no framing of their own.
- **F3.** Kind-2 bodies are always inline (§9). Examples X1-X5.

## 5. Episode body grammar v1

- **B1.** Body = form byte `01`, u32 Li, encoded `RecoveryKeyedInput` (Li bytes), u32 Lr,
  encoded `RecoveryKeyedRecord` (Lr bytes). Nothing follows.
- **B2.** Encoding of a core value (NEW, fix2 l.51 primitives). Fields in declaration order of
  their core header at `e25bae6d`; no padding.

| Core type | Encoding |
| --- | --- |
| enum, bool | u8: declaration index; bool 0 or 1 |
| `std::int64_t`, `RecoveryUtcInstant`, `milliseconds`, `ScheduleLocalTime` | i64, count of ms |
| `std::int32_t` / `std::uint32_t` / `std::size_t` / `std::uint8_t` | i32 / u32 / u64 / u8 |
| `std::string` (reference) | u32 length, then bytes; length ≤ 4,096 |
| `std::vector`, `std::span` | u32 element count, then elements |
| `std::array<T, n>` | n elements, no count |
| `std::optional<T>` | u8 presence 0 or 1, then T when 1 |
| `std::variant<…>` | u8 alternative index, then that alternative |
| `PauseReasons` | u8 mask: bit i set iff the enumerator with index i is present; bits 6-7 zero |

- **B3.** A body is canonical iff it equals the encoding of its decoded value. The decoder
  refuses an unknown enum, tag or presence value, a mask bit 6 or 7, a reference above 4,096,
  a count above its core ceiling, a length beyond the remaining bytes, and trailing bytes.
- **B4.** The decoded input owns its storage; its spans refer to vectors held with it.

## 6. References

- **R1 (NEW).** `record_ref` = the 32-byte SHA-256 of the encoded `RecoveryKeyedPreview`;
  `RecoveryKeyedRecordRef.version` = 1. The reader recomputes and compares it (§8 V7).
- **R2 (NEW).** `episode_ref` = the 32-byte SHA-256 of the episode body. For a chunked parent
  it equals the header digest.
- **R3 (NEW).** Input basis, built by the store from the slot cut read at restart:
  `timer_lineage` = slot lineage bytes (§11); `checkpoint_ref` = i64 generation then i64
  revision of that cut (16 bytes); `configuration_revision` = the cut's configuration_ref bytes;
  `facts_bundle_ref` = SHA-256 of the encoded `RecoveryKeyedInput` with an empty
  `facts_bundle_ref`. ASSUMPTION: configuration identity is the retained configuration ref.

## 7. Sizes and work increments

Measured by `sizes-final.py` in the evidence folder. Refs at their 4,096-byte maxima.

| Quantity | Value |
| --- | --- |
| Record: tariff maximum (keyed.hpp:32-33) + delimiter overhead | 16,781,316 + 65,611 = 16,846,927 |
| Input: tariff maximum (`downtime_recovery.hpp:247`) + overhead | 8,388,608 + 66,105 = 8,454,713 |
| Episode body maximum B_max = 1 + 4 + 8,454,713 + 4 + 16,846,927 | 25,301,649 |
| Pages at B_max; last page | 97; 135,825 |
| Episode row insert charge (21 × 8 + 6 refs + 41) | 24,785 |
| All page rows (97 × (21 × 8 + 5 refs) + B_max) | 27,304,505 |

- **S1.** Overhead is what the tariff does not charge: 4 bytes per reference (record: 7 plus one
  per closure row, ≤ 16,384; input: 11 plus one per schedule (≤ 128, keyed.hpp:24) and retained
  row, entries ≤ 16,384), 4 per vector or span count, ≤ 1 per pause mask.
- **S2.** A body above B_max is refused: by the writer before any SQL, by the reader before any
  page fetch (§8 V2).
- **S3 (NEW).** Fixed increments, requested for every work of the kind whatever its actual size:

| Work | Statements | Bound bytes | Rows | Result bytes |
| --- | --- | --- | --- | --- |
| Admission (L1) | 196 | 27,330,858 | 98 | 27,329,306 |
| Reload or resolve (§8, §9) | 98 | 1,568 | 98 | 27,329,306 |
| #1252 caps | 196 | 27,459,668 | 98 | 27,459,668 |

- **S4.** Admission: 98 INSERTs, 98 SELECTs binding revision and ordinal (16 bytes); the parent
  SELECT returns 21 + 2 fanout cells; guard companions are uncharged. Reload: the SELECTs only.
- **S5.** One meter (keyed_recovery_writer_access.hpp:11-17). The increment is sized for the
  recovery parts alone; the ordinary parts (head, root, slot, #312 bundle, hold, kind-2 row,
  `changes()` witnesses, joined readback) are sized to fit the open() limits. A work over its
  meter gives `resource_limit` or `result_limit` with known rollback, or `outcome_unknown` when
  the rollback is not confirmed (W6).

## 8. Reading and validation order

Reload reads the episode the slot's pending pair names; resolve reads the same. The first
failing step decides; every failure is "contradictory durable data" and blocks restore (W6).

1. **V1.** Exactly one row at the pending pair, kind 1, refs within v22 bounds, episode_ref
   present, refs equal to the slot's installation, timer and lineage.
2. **V2.** Framing and fanout, before any page body: the document is canonical per F1; the
   parent row's cells `count(*)` and `max(page_no)` of kind-7 rows linked to it equal N
   (0 and NULL when inline); T ≤ B_max.
3. **V3.** For k = 1 … N, the row at (r, o+k): kind 7, link (r, o), page_no k, shared columns
   equal the parent's (L6), length per F2.
4. **V4.** SHA-256 of the concatenated pages equals the header digest.
5. **V5.** The body decodes canonically (B3).
6. **V6.** Input version, record ref version and preview version are 1, else UnknownVersion.
7. **V7.** `record_ref`, `episode_ref` and `facts_bundle_ref` recompute (R1-R3);
   `basis.timer_lineage` equals the row's lineage_ref; `checkpoint_ref` names a revision below
   the episode's revision.
8. **V8.** `replay_keyed_downtime_recovery(input, record)` returns the stored preview
   (keyed.hpp:225-231); any refusal blocks restore.

Nothing decoded is disclosed before V8 passes (fix2 l.51).

## 9. Resolution row (kind 2)

- **K1.** Resolution (r3 l.99-108) is one keyed-recovery work with the reload increment. It
  runs §8, then `resolve_keyed_recovery_review`, then appends kind 2 at a new revision, links
  it to the episode, clears the pending pair and RecoveryReview, and reads it back.
- **K2 (NEW).** Body = form byte `01`, then `RecoveryKeyedReviewResolution` per B2 without
  `resolution.basis` and `resolution.selected_at_restart`. Core sets them to the input basis and
  the record's Freeze or Count proposal (`downtime_recovery.cpp:705-707`, `:742-744`); the
  reader rebuilds them from the episode. Maximum body 69,883 bytes, so always inline.
- **K3.** One resolution per episode: `subathon_clock_episode_once` (installation, episode_ref,
  kind). A kind-2 row whose episode_ref or link differs from its kind 1 is contradictory.

## 10. W6: uncertainty reconciliation (ASSUMPTION, fail-closed; 835.1)

From r3 l.17-18, l.38-39, l.75-81, l.144-145, l.151-155; no older W6 source exists.
- **W6.1** Unknown never becomes known: an absent, unavailable or unknown fact stays so through
  encoding, storage and restore; no default, zero or empty value stands for it.
- **W6.2** An unknown outcome blocks restore. After `outcome_unknown`, or a body failure after
  COMMIT, of admission, reload write or resolution: no publication, anchor or dependent effect.
- **W6.3** An independent reopen decides: the exact new closure (root, episode, all pages,
  slot, hold) reconciles once; the exact old closure with no effect admits a fresh attempt;
  anything mixed, partial or unproved stays blocked. No blind retry.
- **W6.4** A failure of §8 blocks restore; it never reads as "no episode".
- **W6.5** A known unavailability inside the record (gap or keyed) is a retained fact, not a
  failure: it selects the #181 hold (r3 l.93) and restore proceeds.
- **W6.6** "Blocked" means: the restore entry returns a typed refusal naming the W6 rule, makes
  no write, keeps the file bytes, and publishes nothing.

## 11. G834-1 restart restore (#318 comments 7284147343, 7284155206)

- **G1.** The #835 store is the only production caller of `stage_clock_checkpoint_initial`
  (`sqlite_clock_checkpoint.hpp:48-52`); installation, timer and lineage come from the admitted
  Start that calls it, then the slot document binds them (`sqlite_clock_follow.cpp:90-98`).
  Main admits the initial stage on v22 only (`sqlite_application_bundle.cpp:92`): Q3.
- **G2.** Restore reads the slot's installation, timer and lineage first. The pending episode
  (V1), the input basis (R3) and every new evidence row must equal them, else restore is
  blocked (W6.6).
- **G3.** A store with no slot has no checkpoint to restore (r3 l.248): restore refuses and
  never stages an initial checkpoint itself.

## 12. `last_proved_frontier` (1133.1)

- **P1 (NEW).** `delivery.last_proved_frontier` = the restored cut's slot frontier (fix2 l.52).
- **P2 (ASSUMPTION).** With both present, a frontier after the cut's checkpoint UTC is
  contradictory and blocks restore.
- **P3.** A slot coverage hold present at the cut sets `declared_unavailable` =
  UnresolvedFrontier (r3 l.145; keyed.hpp:100-102).
- **P4.** After the restore commits, the slot frontier is the restart UTC iff the keyed outcome
  is a closure; otherwise it stays `last_proved_frontier` (r3 l.144-145).

## 13. Slot pause mapping (fix2 l.52; `pause_policy.hpp`)

- **M1.** Pause mask bit i is `PauseReason` index i (Manual … StreamStatusUnknown); pending
  durations in `PauseState` order (offline, client, unknown); then the notice.
- **M2.** Stream fact status is `StreamStatus` index (Online 0, Offline 1, Unknown 2); client
  fact connected 0 or 1. An absent fact and an admitted Unknown stay distinct (r3 l.29).
- **M3.** Before the first restored live state, resumed wait included, restore applies
  `clear_pause_pending_at_restart` (`pause_policy.hpp:107`; r3 l.19-21); the episode input keeps
  the stored pending values.
- **M4.** Fresh facts after restart go through `observe_stream_signal` and
  `observe_client_signal` (`pause_policy.hpp:84`, `:96`) and compose on one PauseState.

## 14. Dependency capabilities

| Capability | Source | Status |
| --- | --- | --- |
| v22 evidence DDL, page/episode unique indexes, immediate link FK | v22:461, :382-391 | contracted |
| Same clock DDL on v23-v25 | `v23_executor/step_data.cpp`; no entry names a clock object | observed |
| Keyed allowance, caps, one meter, refusal order | keyed_recovery_writer_access.hpp:11-66 | contracted |
| Guard companions uncharged | `sqlite_guarded_projection.hpp:17-19` | contracted |
| QSQLITE binds and returns 262,144-byte BLOBs | #1252 CK8 | observed |
| Correlated `count(*)`/`max()` in a guarded SELECT | none | unknown: T2 checks it |
| Keyed preview, replay, wait, resolve | keyed.hpp:201-305 | contracted |
| Resolution's basis and selected proposal | `downtime_recovery.cpp:705-707, :742-744` | observed |
| SHA-256 | `QCryptographicHash::Sha256`, used at `reference_application.cpp:315` | contracted |
| Lost-ack and body-fault seams | writer `lose_next_commit_ack`; #834 W4 | observed |
| Ordinary parts of a keyed work fit open() | none | unknown: T2 measures |
| Admitted Start producer of installation/timer/lineage | none on main | unknown (Q3) |
| Restart observation, gap qualification | #294, #836 | unknown: tests supply them |
| #720 ledger hydration within writer budgets | none | unknown (Q2) |

## 15. Examples

Refs are 1 byte unless "max" (4,096). "Blocked" is W6.6. Each row drives one T2 test.

| ID | Rule | Input | Expected |
| --- | --- | --- | --- |
| X1 | F1, L2 | body 1,000 | inline document 1,005; member_count 2; no kind 7 |
| X2 | F1 | body 262,139 | inline 262,144 bytes |
| X3 | F1-F2 | body 262,140 | chunked 41; N 1; page 262,140; member_count 3 |
| X4 | F2 | body 524,288 | N 2; pages 262,144 and 262,144 |
| X5 | F2 | body 524,289 | N 3; last page 1 |
| X6 | S3 | body B_max, refs max | N 97, last 135,825; commits within the admission increment |
| X7 | S5 | X6 plus ordinary bindings 1 byte above the work's remaining bound meter | `resource_limit`, known rollback, file unchanged |
| X8 | L7 | readback differs from bound page | refused before COMMIT; old closure |
| X9 | L9 | second kind 1, same episode_ref | SQL error, known rollback |
| X10 | L8 | contribution after X3's cut | follow accepts member_count 3; pending pair kept |
| X11 | V2 | X4 store with page 2 removed | blocked; no page body read |
| X12 | V2 | X4 store plus page 3 | blocked |
| X13 | V2 | X5 store, page 3 renumbered 4 | blocked (max 4 ≠ 3) |
| X14 | V2 | header T = 25,301,650 | blocked before page fetch |
| X15 | F1 | chunked header, T = 262,139 | blocked |
| X16 | V2 | inline parent with one linked page | blocked |
| X17 | V3 | X4, page 1 of 262,143 bytes | blocked |
| X18 | V3 | X4, page 2 with another base/config pair | blocked |
| X19 | V4 | X4, one page byte flipped | blocked |
| X20 | V5 | inline body: presence byte 2; trailing byte; Li one short | blocked |
| X21 | V5 | inline body: mask bit 6 set | blocked |
| X22 | V6 | preview version 2, hash recomputed | blocked (UnknownVersion) |
| X23 | V7 | record_ref not the preview's SHA-256 | blocked |
| X24 | V8 | other well-formed record, hashes recomputed | blocked (RecordMismatch) |
| X25 | V1, G2 | slot lineage differs from episode lineage | blocked |
| X26 | R3, G2 | valid store, reload | input basis = slot lineage, cut generation/revision, config ref |
| X27 | W6.2-3 | admission with lost COMMIT ack | fenced; reopen finds full closure: reconciled once |
| X28 | W6.3 | lost ack, reopen finds old closure | fresh admission allowed |
| X29 | W6.3 | lost ack, reopen copy without page 2 | blocked |
| X30 | W6.5 | record with gap Unknown, Count configured | restore proceeds with the Review hold |
| X31 | K1-K2 | resolve Freeze on X3 | kind 2 inline, linked; pending cleared; rebuilt selected = freeze |
| X32 | K3 | second resolution of X31's episode | SQL error, known rollback |
| X33 | K1 | resolve with denied access | no write; nothing from the record disclosed |
| X34 | P1 | slot frontier absent; then 5,000 | input frontier absent; 5,000 |
| X35 | P2 | frontier 9,000, checkpoint UTC 8,000 | blocked |
| X36 | P3 | slot coverage hold present | declared UnresolvedFrontier |
| X37 | P4 | closure at restart 12,000; then unavailable | slot frontier 12,000; unchanged |
| X38 | M3 | pending 900/400/200 stored; restart | live pending all absent; episode input keeps 900/400/200 |
| X39 | M2 | stream fact absent vs admitted Unknown | different slot bytes; Unknown sets notice |
| X40 | G3 | v22 store with head and no slot | restore refuses; no slot staged |
