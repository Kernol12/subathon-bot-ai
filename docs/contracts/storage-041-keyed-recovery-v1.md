# STORAGE-041 keyed durable recovery storage v1

Task #835 "[STORAGE-003] Map pause signals and keyed durable recovery", ID STORAGE-041 (835.1).
Tier A, module storage. Contract C1, part C1a (layout and admission), fix round 1 on
`6939ff6c`, base main `e25bae6d`. Part C1b, `storage-041-keyed-resolution-v1.md`, holds
resolution and restore (§9, §11-§13); both parts share one section numbering, and a bare §
or label names whichever part holds it (835.5 Q1). Nothing here is implemented or tested.
**Sources:** "r3 l.N": #318 comment 7062487409 (sha256 `1b265c92…8d91`). "fix2 l.N": the
182 A writer/catalog prerequisite fix2 (sha256 `1ea6643d…26dd`), the governing layout
(835.3 Q1). Allowance: #1252, `server/src/keyed_recovery_writer_access.hpp`. "keyed.hpp":
`core/include/subathon/core/downtime_recovery_keyed.hpp`. "v22":
`server/src/sqlite_v22_catalog.cpp`. "follow": `server/src/sqlite_clock_follow.cpp`.
Specification v0.45 §4 "Recovery checkpoints and review", TIMER-08 and TIMER-09 govern
behaviour. **NEW** marks a decision made here, **ASSUMPTION** a reading for review; other
rules restate a cited source. Advisor rulings (#835 comments): 835.3 (7660959594) Q1-Q4;
835.4 (7661167451) the C1 review; 835.5 (7661462539) the split; 835.6 (7661738948) K4's form.

## 1. Scope

C1 holds the layout and admission of kinds 0, 1, 2 and 7. Advisor 835.16 cut C2 (835.3 Q2:
kind 3–6 bodies, #720 hydration, delivered identities, same-lineage deduplication, terminal
demotion) to #1308; until then a restore input with a delivered or retained #720 key,
retained_delivery_keys above 0 or a zone refuses before any write (W6.6). Not owned by #835:
live projection, cadence and Review workload (#836), host and catalog selection (#294).

## 2. Evidence kinds (fix2 l.50)

| Kind | Meaning | Link | Used here |
| --- | --- | --- | --- |
| 0 | Revision root: operation identity, `member_count` includes the root (fix2 l.49) | none | §3 |
| 1 | Immutable episode admission | none | §3–§8 |
| 2 | Immutable resolution of its matching kind 1 | kind 1 | C1b §9 |
| 3–6 | Keyed #720 admission; stop; epoch/zone binding; terminal demotion (never expiry) | 4, 6: kind 3 | C2 |
| 7 | One chunk (page) of one evidence document | its typed parent | §4 |

Shape: v22:461; unique indexes episode_once :382-383, operation_once :388-389, page_once
:390-391; same DDL on v23-v25. **No new successor head or migration is needed.**

## 3. Revisions (route B, 835.4)

- **L1.** Review admission (r3 l.93-95) is one adopted keyed-recovery work with one COMMIT
  (r3 l.43), admitted through `KeyedRecoveryWriterAccess::enqueue` with the increment of §7.
- **L2.** fix2 l.49: "Every semantic revision owns one root at ordinal 0 with operation identity
  and member_count including root, plus ordinals 1 through member_count−1". Main's follow
  refuses a slot root whose `member_count` is not 1 (follow:315) and stays unchanged. From the
  checked cut S(g, r) every keyed write appends two revisions (NEW): member revision r+1, a root
  with `member_count` 1 + its members (admission: episode (r+1, 1) and, NEW, pages (r+1, 1+k),
  k = 1 … N, so 2 + N); then slot revision r+2, a root with `member_count` 1 and no members. The
  slot moves to S(g+2, r+2), never naming r+1 (v22:459: revision ≤ generation, pending ≤ revision).
- **L3.** No write goes through main's follow: `clock_follow` appends its root at slot revision
  + 1 (follow:337), the member revision here, and its CAS cannot set the pending pair or
  document (follow:358-364). The writes are #835's own. Kept from #834 unchanged: the checks of
  `clock_follow_basis` (follow:276-327, member_count 1 at r), the root envelope (follow:249), the
  one-row `changes()` check (follow:382-389) and the joined select (follow:15-29). Admission:
  - **A1.** R0 (NEW), every keyed work's head read: one guarded SELECT of `subathon_app_states`
    by the joined select's head token, LIMIT 2, returning the typed columns, no balance row and
    no document (K4 adds it); never `Access::state`, whose balance pages
    (`sqlite_application_bundle_access.cpp:529`) return up to 1,024 rows. Then the before-cut
    checks of follow:276-324 (R0 gives the head's configuration, Main and Grace, :307-312); the
    pending pair is NULL, else refuse (a pending episode takes the reload path); g, r < max − 1,
    else `resource_limit` before any write. Admission moves no head (NEW, 835.5 Q3), except C1b
    K6 E1 (NEW, 835.10, 835.12: o's hard-end form at restart, else refused): the Review hold is
    the slot's RecoveryReview and pending pair; the wait debits neither Main nor Grace (r3 l.97).
  - **A2.** Root (r+1, 0): installation, timer, lineage = the slot document's; base_token,
    configuration_ref = the head's; ledger_revision = the slot's; operation_scope = the work's;
    NEW (835.5 Q3): operation_ref = SHA-256 of the first member's document, which ties the root
    to its exact member bytes (main's `generated_ref`, `sqlite_financial_refunds.cpp:157-162`,
    derives from the work key, already A4's ref); document = the envelope (scope, that ref, head
    token, head token, g, r, g+1, r+1). Then `changes()` = 1.
  - **A3.** Episode (L5), then pages in ascending k (L6); the page link is an immediate foreign
    key (v22:461).
  - **A4.** Root (r+2, 0): as A2 with the work's own operation_ref and the envelope (scope, ref,
    head token, head token, g+1, r+1, g+2, r+2). Then `changes()` = 1. NEW (835.5 Q3): the
    work's operation key (scope, ref) is a caller input, an unknown capability (C1b §14); the
    store never derives or defaults it.
  - **A5.** Slot CAS to generation g+2, revision r+2, pending (r+1, 1), document = the before-cut
    document with RecoveryReview set (M1), pending durations cleared (M3) and the frontier of P4;
    other columns unchanged; WHERE singleton=1, base_token, configuration_ref, generation and
    revision equal the before-cut's, root_ordinal=0, pending_revision IS NULL. `changes()` = 1.
- **L4.** The pending pair exists iff the slot pause mask has RecoveryReview (fix2 l.50): A5
  sets both, K1 (C1b) clears both.
- **L5.** Episode row: installation, timer, lineage = the slot document's (§11); base_token,
  configuration_ref = the head's; ledger_revision = the slot's; episode_ref §6; document §4.
- **L6.** Page rows share the parent's revision, installation, timer, lineage, base_token and
  configuration_ref (fix2 l.51) and, NEW, ledger_revision; operation fields, episode_ref and
  schedule fields are NULL; link = (r+1, 1); `page_no` = k (fix2 l.51; v22:461 CHECKs).
- **L7.** Before COMMIT the session reads back the joined head/slot/root (A5's slot, root r+2),
  both roots in full, the parent with its fanout (§8 V1-V2) and every page (§8 V3), and compares
  each with what it bound (r3 l.224). A mismatch refuses before COMMIT.
- **L8.** Later works read S(g+2, r+2) with a member_count 1 root: main's follow and fence apply
  unchanged, and the follow keeps the pending pair and slot document (follow:365-366).
- **L9.** A duplicate page, a second kind 1 for the same (installation, episode_ref) or a root
  repeating (installation, scope, ref) is refused by its unique index: SQL error, known rollback.

## 4. Framing and paging (fix2 l.51)

All integers are big-endian. The `document` of a kind-1 or kind-2 row is one of:

| Form | Bytes | Total |
| --- | --- | --- |
| Inline | tag `00`, u32 body length B, body | 5 + B, with B ≤ 262,139 (fix2 l.51) |
| Chunked | tag `01`, u32 total T, u32 count N, 32-byte SHA-256 of the body | 41 |

B ≥ 1 because every kind-1 and kind-2 body starts with its form byte (B1, K2).
- **F1.** Inline iff the body has at most 262,139 bytes; chunked iff it has more. A chunked
  parent with T ≤ 262,139 is non-canonical.
- **F2.** N = ceil(T / 262,144). Pages 1 … N−1 hold exactly 262,144 bytes; page N holds
  T − (N−1) × 262,144 bytes, a full page on an exact multiple. Page k holds body bytes
  [(k−1) × 262,144, min(k × 262,144, T)). Pages carry raw bytes and no framing of their own.
- **F3 (NEW, from F1 and K2's maximum).** Kind-2 bodies are always inline. Examples X1-X5.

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
- **R2 (NEW).** `episode_ref` = the 32-byte SHA-256 of the episode body; for a chunked parent
  it equals the header digest.
- **R3 (NEW).** Input basis, built by the store from the slot cut read at restart:
  `timer_lineage` = slot lineage bytes (§11); `checkpoint_ref` = i64 generation then i64
  revision of that cut (16 bytes); `configuration_revision` = the cut's configuration_ref bytes;
  `facts_bundle_ref` = SHA-256 of the encoded `RecoveryKeyedInput` with an empty
  `facts_bundle_ref`. ASSUMPTION: configuration identity is the retained configuration ref.

## 7. Sizes and work increments

Measured by `sizes-final.py` (C1 r2 evidence), `sizes-fix1.py`, `sizes-fix1b.py` and
`sizes-fix2.py` (fix evidence): refs at 4,096 bytes, rows read before the work at their DDL maxima.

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
- **S2.** A body above B_max is refused by the writer before any SQL and by the reader before
  any page fetch (§8 V2).
- **S3 (NEW).** Recovery parts (fixed increments, requested for every work of the kind whatever
  its size): admission's 98 INSERTs (episode, 97 pages) and 98 SELECTs binding revision and
  ordinal (16 bytes; the parent returns 21 + 2 fanout cells); reload and resolve: the SELECTs.
  Ordinary parts (S5): R0 (A1), roots, slot, head, kind 2, witnesses, readbacks.

| Work, part | Statements | Bound bytes | Rows | Result bytes |
| --- | --- | --- | --- | --- |
| Admission (L1), recovery increment | 196 | 27,330,858 | 98 | 27,329,306 |
| Reload or resolve (§8, §9), recovery increment | 98 | 1,568 | 98 | 27,329,306 |
| #1252 caps on an increment | 196 | 27,459,668 | 98 | 27,459,668 |
| Admission A1-A5 and L7, ordinary | 12 | 168,596 | 9 | 574,466 |
| Reload without a write (§8), ordinary | 3 | 4,112 | 3 | 381,200 |
| Reload with its write (§8), ordinary | 9 | 131,430 | 7 | 537,308 |
| Resolve without head move (K1), ordinary | 14 | 263,244 | 10 | 669,098 |
| Resolve with head move (K1, C1b K4), ordinary, every state within the bundle limits | 19 | 824,540 | 12 | 939,562 |
| open() (`docs/contracts/writer-transactions-v1.md:221-225`) | 64 | 1,048,576 | 1,024 | 1,048,576 |

- **S4 (NEW).** Evidence INSERTs (kinds 1, 2, 7) carry no `changes()` witness: an INSERT with
  no conflict clause inserts one row or fails, and L7 reads every row back. Witnesses are one per
  root INSERT, slot CAS and head CAS: at most 4 per work, never 98. K4's H1 and H2 carry none;
  its H3 proves them.
- **S5.** One meter (keyed_recovery_writer_access.hpp:11-17): each counter is the open() limit
  plus the increment. The ordinary parts fit the open() limits alone, for every state within
  value_bytes 262,144 and `balances_per_state` 1,024 (`sqlite-application-bundle-v1.md:370`,
  :372): R0 returns no balance row, and a head move binds and returns no balance row or
  per-balance value (C1b K4). The merged bundle contract does not promise that a BundleLimits
  value fits the writer defaults, and exhaustion rolls back honestly
  (`sqlite-application-bundle-v1.md:389-394`); K4 N3 states its one limit. No keyed work calls
  `meter_review` (:62-64), reached only through `ContributionReviewWriterAccess::meter`
  (`sqlite_writer.cpp:1880-1882`, called from `contribution_review_dispatch.hpp:35`), so its
  clamp 768 × 8,448 + 2 MiB = 8,585,216 bound bytes (`sqlite_writer.cpp:874-880`) never applies.
  A work over its meter gives `resource_limit` or `result_limit` with known rollback, or
  `outcome_unknown` when the rollback is not confirmed (W6). No merged writer limit changes.

## 8. Reading and validation order

After R0 (A1), reload and resolve read the episode the slot's pending pair names. The first
failing step decides; restore returns the W6.6 refusal naming the W6 rule and the failing V-step
or core refusal; UnknownVersion stays distinct from contradictory data (r3 l.38-39). A reload that
writes (resumed wait, r3 l.109) appends a slot revision as A4-A5, keeping pair and mask; when the
wait observes the hard end, C1b K6 E2 first moves the head (NEW, 835.10) or refuses (835.12).

1. **V1.** Exactly one row at the pending pair, kind 1, refs within v22 bounds, episode_ref
   present, refs equal to the slot's installation, timer and lineage.
2. **V2.** Before any page body: the document is canonical per F1; the parent's cells `count(*)`
   and `max(page_no)` of kind-7 rows linked to it equal N (0 and NULL inline); T ≤ B_max.
3. **V3.** For k = 1 … N, the row at (r, o+k): kind 7, link (r, o), page_no k, shared columns
   equal the parent's (L6), length per F2.
4. **V4.** SHA-256 of the concatenated pages equals the header digest.
5. **V5.** The body decodes canonically (B3).
6. **V6.** Input version, record ref version and preview version are 1, else UnknownVersion.
7. **V7.** `record_ref`, `episode_ref` and `facts_bundle_ref` recompute (R1-R3);
   `basis.timer_lineage` equals the row's lineage_ref; `checkpoint_ref` names a revision below
   the episode's revision.
8. **V8.** `replay_keyed_downtime_recovery(input, record)` returns the stored preview
   (keyed.hpp:225-231).

Nothing decoded is disclosed before V8 passes (fix2 l.51).

## 10. W6: uncertainty reconciliation (ASSUMPTION, fail-closed; 835.1)

From r3 l.17-18, l.38-39, l.75-81, l.144-145, l.151-155; no older W6 source exists.
- **W6.1** Unknown never becomes known: an absent, unavailable or unknown fact stays so through
  encoding, storage and restore; no default, zero or empty value stands for it.
- **W6.2** An unknown outcome blocks restore. After `outcome_unknown`, or a body failure after
  COMMIT, of admission, reload write or resolution: no publication, anchor or dependent effect.
- **W6.3** An independent reopen decides and itself writes nothing. The exact new closure (both
  roots, every member, the slot at S(g+2, r+2)) restores as committed: V1-V8 pass and the Review
  wait returns for its pending pair. The exact old closure with no effect admits a fresh attempt.
  Anything mixed, partial or unproved stays blocked. No blind retry.
- **W6.4** A failure of §8 blocks restore; it never reads as "no episode".
- **W6.5** A known unavailability inside the record (gap or keyed) is a retained fact, not a
  failure: it selects the #181 hold (r3 l.93) and restore proceeds.
- **W6.6** "Blocked" means: the restore entry returns a typed refusal naming the W6 rule, makes
  no write, keeps the file bytes, and publishes nothing.

## 14. Dependency capabilities

| Capability | Source | Status |
| --- | --- | --- |
| v22 evidence DDL, unique indexes, immediate link FK, slot CHECKs | v22:382-391, :459, :461 | contracted |
| Same clock DDL on v23-v25 | `v23_executor/step_data.cpp`; no entry names a clock object | observed |
| #834 follow basis, root envelope, changes() check, joined select | follow:15-29, :249, :276-327, :382-389 | contracted |
| Keyed allowance, caps, one meter, refusal order; guard companions uncharged | keyed_recovery_writer_access.hpp:11-66; `sqlite_guarded_projection.hpp:17-19` | contracted |
| QSQLITE binds and returns 262,144-byte BLOBs | #1252 CK8 | observed |
| Correlated `count(*)`/`max()` in a guarded SELECT (V2; C1b K4 proof) | none | unknown: T2 checks it |
| Keyed preview, replay, wait, resolve | keyed.hpp:201-305 | contracted |
| SHA-256 | `QCryptographicHash::Sha256`, used at `reference_application.cpp:315` | contracted |
| Lost-ack and body-fault seams | writer `lose_next_commit_ack`; #834 W4 | observed |
| Ordinary parts of a keyed work fit open() | §7 S3-S5 (`sizes-fix1.py`, `sizes-fix2.py`) | derived |
| #720 ledger hydration within writer budgets | none | defined in C2 (835.3 Q2) |

## 15. Examples

Refs are 1 byte unless "max" (4,096). "Blocked" is W6.6. Each row drives one T2 test.

| ID | Rule | Input | Expected |
| --- | --- | --- | --- |
| X1 | F1, L2 | body 1,000 | inline document 1,005; member root member_count 2; no kind 7 |
| X2 | F1 | body 262,139 | inline 262,144 bytes |
| X3 | F1-F2, L2 | body 262,140 | chunked 41; N 1; page 262,140; member root 3; slot root 1; S(g+2, r+2) |
| X4 | F2 | body 524,288 | N 2; pages 262,144 and 262,144 |
| X5 | F2 | body 524,289 | N 3; last page 1 |
| X6 | S3 | body B_max, refs max | N 97, last 135,825; commits within open() plus the admission increment |
| X7 | S5 | X6 plus ordinary bindings 1 byte above the work's remaining bound meter | `resource_limit`, known rollback, file unchanged |
| X8 | L7 | readback differs from bound page | refused before COMMIT; old closure |
| X9 | L9 | second kind 1, same episode_ref | SQL error, known rollback |
| X10 | L8 | contribution after X3's admission | follow accepts root r+2 (member_count 1); root r+3 member_count 1; pending (r+1, 1) and slot document kept |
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
| X27 | W6.2-3 | admission with lost COMMIT ack | `outcome_unknown` with uncertain_outcome (writer fail-closed); an independent reopen passes V1-V8 on the new closure and returns the Review wait for (r+1, 1); it writes no evidence row; a second reopen gives the same result |
| X28 | W6.3 | lost ack, reopen finds old closure | restore admits a new episode at the next revisions as in X3 |
| X29 | W6.3 | lost ack, reopen copy without page 2 | blocked |

## 16. Tests-stage obligations (835.4 on R835C1-10)

The tests stage's case table adds rows for L4 (pending pair and RecoveryReview after
admission); S2 (the writer refuses a body above B_max before any SQL); V7 (episode_ref
mismatch, facts_bundle_ref mismatch, checkpoint_ref not below the episode revision); X20
split into one row per input; A1 with a pending pair present (refused, no write); and A1 at
g or r = max − 1 (`resource_limit` before any write). C1b §16 lists the rows for M1, M4, K1,
K2 and K4.
