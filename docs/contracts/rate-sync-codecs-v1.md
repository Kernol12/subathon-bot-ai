# Rate sync codecs and reader dispatch — codec stage draft r8

RATES-015 [#872](https://github.com/Kernol12/subathon-bot-ai/issues/872), codec stage, Tier A; proof ID RATES-016, [#1017](https://github.com/Kernol12/subathon-bot-ai/issues/1017).
Specification v0.45 §9 / FX-06. Bound to main `e2f34120` (v24 head, `subathon_rate_sync_publication_occurrences`
empty). This file binds what [rate-sync-publication-v1.md](rate-sync-publication-v1.md) leaves to the codec
stage [02.5] (§1). Publication semantics stay there and in [rate-sync-publication-logic-v1.md](rate-sync-publication-logic-v1.md),
whose correction 01 is the one logic change. [872.27](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7290130834) settled Q1–Q7 (§7); fixes follow 872.29–872.34.

## 1. Scope

| Item | Pinned before this stage | Bound here |
| --- | --- | --- |
| Format IDs | Proposed names (logic contract) | Exact bytes, lengths and magic pairs (§2) |
| Publication occurrence | DDL, column caps, refs equal columns | RSO1 grammar and cap 784 (§3) |
| Typed sync key | Injective, 1–256 bytes, no reserved prefix | RSK1 grammar (§3) |
| Sync decision row | Shared decision relation, accepted-fetch ref | RSI1 / RSD1 grammars and caps (§3) |
| Reader dispatch | "Dispatch by retained operation kind" | Format-pair matrix, relation witness, refusal classes (§4) |
| Collision probes | Manual probes see sync ids through common relations | Manual probes unchanged; sync-side probe (§5) |

Out of scope: any publication writer or entry point (the trusted owner seam arrives with #402's composition;
G872-1, G872-3 and G872-4 stay there), WorkRef minting, the #402 Work receipt and its clocks, the API host's
v24 admission (G872-2, #294), and production use (609.16, #855). No DDL or catalog change.

## 2. Format IDs

Each format ID is an exact BLOB, paired with the literal four ASCII magic bytes of its envelope.
Existing IDs and magics (RIN1, RDC1, RRI1, RRD1, ROB1, RSV1) are unchanged.

| Envelope | Column | Format ID | Bytes |
| --- | --- | --- | --- |
| RSI1 | `subathon_rate_decisions.intent_format` | `subathon.internal.rate-sync-intent.v1` | 37 |
| RSD1 | `subathon_rate_decisions.decision_format` | `subathon.internal.rate-sync-decision.v1` | 39 |
| RSO1 | `subathon_rate_sync_publication_occurrences.format` | `subathon.internal.rate-sync-occurrence.v1` | 41 |
| RSK1 | none: the bytes of `operation_key` | none | — |

## 3. Grammars and budgets

Notation as in [#727](sqlite-rate-overrides-v1.md#canonical-envelopes-and-bounds): `B` is a U32 length
and exact bytes, `O` has tags 0/1, `V` is a U32 element count, integers are big-endian and I64 is two's
complement. Required refs are nonempty. `Basis` is #727's, unchanged. Installation refs are at most
4,096 bytes; every other ref is at most 256 bytes unless stated.

```text
RSK1 B(work_ref)                                             # work_ref 1–248 bytes [Q1]
RSO1 B(decision) B(successor) B(observation)
RSI1 B(installation) B(operation_key) B(decision) B(base) B(successor)
     B(accepted_observation) Basis
RSD1 B(installation) B(operation_key) B(decision) B(base) B(successor)
     B(accepted_observation) B(attempt_evidence) V(U32(expired_index))   # [Q2] [Q3]
     O(I64(accepted_at_utc_ms))                                          # [Q7]
```

- **RSK1** is the typed sync key. It is injective because the magic is fixed and the length is explicit.
  It reserves nothing: a manual decision may carry any key bytes, including a valid RSK1 encoding, and
  stays manual (§4). A sync row's `operation_key` column must decode as RSK1 with no trailing bytes.
- **RSO1** is the occurrence body. Its three refs equal the row's `decision_ref`, `revision_ref` and
  `observation_ref` byte-for-byte, and `observation` equals RSD1 `accepted_observation`.
- **RSI1 / RSD1** repeat installation, operation key, decision, base, successor and accepted observation,
  which equal each other and the decision columns byte-for-byte. `accepted_observation` names a ROB1
  row; it need not appear in `Basis` (publication contract, physical identity). `attempt_evidence` is
  #402's opaque latest-attempt evidence ref. `accepted_at_utc_ms` is the original qualified receipt UTC,
  absent if unqualified, and appears only in RSD1, as acceptance time does in RDC1.
- **Expired list** (`rate-sync-publication-logic-v1.md` correction 01, 872.27 Q3). The exact expired
  override refs are recorded as strictly ascending zero-based indices into the immutable base
  revision's RSV1 override vector, resolved and verified at read. Each index names a temporary
  override of the base, and the list equals exactly the base overrides that are temporary and absent
  from the successor. The count is at most 1,024 (the RSV1 override limit).

| Envelope | Minimum | Envelope cap, including magic | Derivation of the cap |
| --- | --- | --- | --- |
| RSK1 | 9 | 256 | `4 + 4 + 248`; equals the `operation_key` column cap |
| RSO1 | 19 | 784 | `4 + 3 × (4 + 256)` |
| RSI1 | 55 | 206,440 | `4 + (4 + 4,096) + 5 × 260 + Basis`, Basis = `260 + (4 + 16 × 260) + (4 + 16,384 × 12)` = 201,036 |
| RSD1 | 52 | 9,773 | `4 + 4,100 + 6 × 260 + (4 + 1,024 × 4) + (1 + 8)` |

**Limits and refusal classes [I872C-5].** "Envelope cap" is the table's maximum. "Field limit" is a
`B` length limit (4,096, 256 or 248 bytes) and "count limit" a `V` limit (16, 16,384 or 1,024), as in
the shipped `WireReader`: a declared length or count is checked against its limit before its bytes
are taken. An envelope over its cap, a field over its field limit and a list over its count limit are
each `resource_limit`, on encode and on read. Within all three, any malformed or inconsistent
content (magic, tags, truncation, trailing bytes, order, links) is `invalid_retained_data`.

**Retained-row preflight [I872C-1, I872C-2].** All three caps fit their columns (229,376, 32,768,
32,768). The selected-row length checks gain per-format limits, applied before a BLOB is fetched:
- `RateRows::decision`: only when `rate_sync_relation` holds, `intent` uses 206,440 when
  `intent_format` is the RSI1 ID and `decision` uses 9,773 when `decision_format` is the RSD1 ID,
  beside the shipped removal cases. Without the witness the sync IDs are unknown and keep the column
  caps, so v17–v23 outcomes do not change.
- The occurrence select: `CASE WHEN format = <RSO1 ID> THEN 784 ELSE 32768 END`. An unknown occurrence
  format within the column cap therefore stays `unsupported_retained_data`.

## 4. Reader dispatch

> **2 January 2027 (#738):** the relation witness is the release now. K25 of [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md) says what holds now.

**Relation witness.** A private predicate `detail::rate_sync_relation(session)` in
`server/src/sqlite_successor_readers.hpp` returns `CatalogWriterAccess::verified_v24(session)`. It names
exact heads only; a later step that keeps the relation appends its own exact head in its own change,
as for `routed_successor` [Q6]. It costs no SQL.

**`read_decision`** selects on the (intent format, decision format) pair:

| Pair | Relation witnessed | No relation (v17–v23 stores) |
| --- | --- | --- |
| RIN1 pair | Introduction, as today | As today |
| RRI1 pair | Removal, as today | As today |
| RSI1 pair | Sync record (decoded, cross-checked) | `unsupported_retained_data`, as today [Q4] |
| Mixed IDs, all known | `invalid_retained_data` | As today: known set excludes the sync IDs |
| Any unknown ID | `unsupported_retained_data` | As today |

`StoredRateDecision` gains a third alternative, the sync record. Dispatch reads only the format
columns, never the key bytes.

**Decode checks (sync record).** Both envelopes decode with no trailing bytes; shared fields agree with
each other and with columns 0–4; `base != successor`; `successor != "E"`; `operation_key` decodes as
RSK1. Classes as in §3.

**Sync verifier** (used by head, revision, operation-lookup and recovery readers):

1. Successor parent equals the base; both revisions read as today.
2. Exactly one occurrence row by `decision_ref` and the same row by `revision_ref`; format column is
   the RSO1 ID (else `unsupported_retained_data`); RSO1 decodes and matches its columns and RSD1.
3. No manual occurrence with this `decision_ref` or with `revision_ref` = successor.
4. Manual occurrences of base and successor verify through the existing closure; every RSV1 source
   embedded in the successor re-encodes byte-identically to its ROB1 row; the accepted observation
   and each basis observation decode as ROB1.
5. `propose_rate_update(base, accepted, indexed basis edges, successor)` gives the candidate. Before
   encoding, the verifier sets its `constructed_at_utc_ms` to RSD1 `accepted_at_utc_ms`, absent when
   that is absent [I872C-3]. The encoded candidate equals the successor RSV1 byte-for-byte, so a
   successor with another construction time is refused. Each expired index resolves to its
   `override_ref` in the base, and the resolved list equals the recomputed one (correction 01).

A failed structural or consistency check in steps 1–5 refuses `invalid_retained_data` without repair [V872C-2]. Typed
preflight, codec and revision or observation read refusals propagate unchanged: `unsupported_retained_data`
(X10), `resource_limit` (X9, X18). Selected-row and writer preflights stay.

**Manual verifiers** (introduction and removal) add, only when the relation is witnessed, the check that no sync
occurrence row has their `decision_ref` or their successor as `revision_ref`. **Decisionless revisions [V872C-1,
V872C-3].** Under the same witness, `verified_revision` accepts a revision that no decision names as `successor_ref`
only if no sync occurrence row has it as `revision_ref`, and it runs that check for root `E` before returning it,
whether or not any decision names `E`; otherwise it refuses `invalid_retained_data`. A decision naming `E` as
successor refuses `invalid_retained_data` when read. Without such rows the shipped decisionless outcome is unchanged (C5).

**Operation lookup.** `operation(rows, edit)` is unchanged except for the third alternative. A manual
save, removal or recovery whose key finds a sync record verifies it, then returns `identity_conflict`
without disclosing the receipt (the #727 "other operation kind" row). A denied caller still gets
`denied` first. No sync receipt type is exposed in this stage.

## 5. Collision probes

- **Manual probes are unchanged.** `identity_present` and `successor_or_decision_present` already reach
  every sync decision and successor through `subathon_rate_decisions` and `subathon_rate_revisions`,
  because the verifier requires RSO1 refs to equal the sync decision's own decision and successor.
  A sync record introduces no override ref.
- **Sync-side probe** (private, for #402's later bridge): `sync_key_lookup(rows, installation, work_ref)`
  encodes RSK1 and runs the same installation and key select. Outcomes: `absent`; `sync` (verified
  record); `other_kind` (a verified manual record, on which the owner re-mints before admission);
  or the refusal of the read. An over-cap `work_ref` is `resource_limit` before any SQL.

## 6. Examples

Refs are ASCII. Hex is grouped by field; each length is the field sum shown (`B(x)` = 4 + |x|).
Offsets are zero-based. 1,764,547,200,000 ms = 20,423 days × 86,400,000 = 2025-12-01T00:00:00Z =
`0x19AD7358400`. Source labels refer to §8.

**Store A** (v24). Its sync closure (§8 source 3a) is inserted literally:
- revision row `snapshot_ref` `S1`, `parent_ref` `E`, `format` the RSV1 ID, `document` RSV1 `S1`;
- observation row `observation_ref` `O1`, `format` the ROB1 ID, `document` ROB1 `O1`;
- decision row `D1`: columns `D1`, `I`, X1, `E`, `S1`, the RSI1 ID, X3, the RSD1 ID, X4;
- occurrence row: `decision_ref` `D1`, `revision_ref` `S1`, `observation_ref` `O1`, `format` the RSO1
  ID, `body` X2;
- head move: `subathon_rate_head`, row `slot` = `H`, column `revision_ref` from `E` to `S1`.

ROB1 `O1` (quote EUR/USD `1.30`) and RSV1 `S1` (parent `E`, construction time absent, the `O1` source,
EUR/USD 13/10) come from the shipped encoders (source 2); `S1` from a hand-written snapshot input with
canonical component potentials [I872C-13], not from `propose_rate_update`. No shipped path inserts
these rows without adding a manual decision. Nothing expires: `E` has no overrides. X25 and X26
read store A as built; every other A row uses its own copy of A [I872C-14].

**Store A23** (v23) [I872C-19]: store A's revision, observation and decision rows and head move,
built as in store A; it has no occurrence row, since v23 has no occurrence table.

**Store B** (v24, separate, refs distinct from store A) [I872C-4]:
- Manual rows (source 1): one save from `E` with operation key `K2`, decision `M2`, successor `B2`,
  override `V2` temporary EUR→USD `1.25`, Basis policy `P` with no observations or edges. It writes
  RSV1 `B2`, the RIN1/RDC1 row `M2`, occurrence `V2` and head `B2`.
- ROB1 `O2` (quote EUR/USD `1.30`) and RSV1 `S2` (parent `B2`, construction time 1,764,547,200,000,
  the `O2` source and EUR/USD 13/10, no overrides) come from the shipped encoders, `S2` from a
  hand-written snapshot input with canonical potentials, not from `propose_rate_update`.
- Sync closure (source 3a), with the same columns as store A: revision row `S2` (parent `B2`),
  observation row `O2`, decision row `D2` (`D2`, `I`, X5k, `B2`, `S2`, RSI1 ID, X5i, RSD1 ID, X5),
  occurrence row (`D2`, `S2`, `O2`, RSO1 ID, X5o); head row `slot` = `H`, `revision_ref` from `B2` to
  `S2`. `O2` connects EUR/USD, so `V2` (base index 0) expires: expired = [0]. No shipped path is
  used: a manual save could insert `O2` only by adding it to `M2`'s basis, which would change the
  store under test [I872C-17].
- X15 and X27 use their own copy of B; every other B row and the positive reads use B as built,
  without X15 [I872C-14].

| ID | Input | Expected bytes (hex) | Length |
| --- | --- | --- | --- |
| X1 | RSK1, work_ref `W1` | `52534b31 00000002 5731` | 4+6 = 10 |
| X2 | RSO1, `D1`, `S1`, `O1` | `52534f31 00000002 4431 00000002 5331 00000002 4f31` | 4+3×6 = 22 |
| X3 | RSI1, installation `I`, key X1, `D1`, base `E`, `S1`, accepted `O1`, Basis `P`, [`O1`], [(0, 1)] | `52534931 00000001 49 0000000a 52534b3100000002 5731 00000002 4431 00000001 45 00000002 5331 00000002 4f31` + Basis `00000001 50 00000001 00000002 4f31 00000001 00000000 0000000000000001` | 4+5+14+6+5+6+6 + (5+10+16) = 77 |
| X4 | RSD1, as X3, evidence `A1`, expired [], time absent | `52534431 00000001 49 0000000a 52534b3100000002 5731 00000002 4431 00000001 45 00000002 5331 00000002 4f31 00000002 4131 00000000 00` | 4+5+14+6+5+6+6+6+4+1 = 57 |
| X5k | RSK1, work_ref `W2` | `52534b31 00000002 5732` | 4+6 = 10 |
| X5i | RSI1, `I`, key X5k, `D2`, base `B2`, `S2`, accepted `O2`, Basis `P`, [`O2`], [(0, 1)] | `52534931 00000001 49 0000000a 52534b3100000002 5732 00000002 4432 00000002 4232 00000002 5332 00000002 4f32` + Basis `00000001 50 00000001 00000002 4f32 00000001 00000000 0000000000000001` | 4+5+14+6+6+6+6 + (5+10+16) = 78 |
| X5 | RSD1, as X5i, evidence `A2`, expired [0], time 1,764,547,200,000 | `52534431 00000001 49 0000000a 52534b3100000002 5732 00000002 4432 00000002 4232 00000002 5332 00000002 4f32 00000002 4132 00000001 00000000 01 0000019ad7358400` | 4+5+14+6+6+6+6+6+8+9 = 70 |
| X5o | RSO1, `D2`, `S2`, `O2` | `52534f31 00000002 4432 00000002 5332 00000002 4f32` | 4+3×6 = 22 |

In stores A and B, `SqliteRateOverrideUnit::head()` and `revision(<successor>)` return the sync
successor's snapshot after the sync verifier; `sync_key_lookup` gives X25–X27. Refusal rows follow.
Mutations (source 3b) state offset, old and new bytes. An omitted row is not inserted in that variant
(never inserted and deleted); an added row states every column and its source [872.30].

| ID | Store and change | Expected |
| --- | --- | --- |
| X6 | A: key column X1 → `52534b31 00000000`; in X3 and X4, offset 9 `0000000a` → `00000008` and offsets 13–22 → the same 8 bytes | `invalid_retained_data` |
| X7 | RSK1 encode of a 249-byte work_ref (I872C-5: field limit) | `resource_limit`, before SQL |
| X8 | A: X2 + `00` at offset 22; or X2 offsets 0–3 `52534f31` → `52534f32` | `invalid_retained_data` |
| X9 | A: RSO1-ID occurrence body X2 + 763 × `00` (785 bytes) | `resource_limit`, before the BLOB is fetched |
| X10 | A: occurrence format → `subathon.internal.rate-sync-occurrence.v2`, body X2; and with X9's 785-byte body | `unsupported_retained_data` (both) |
| X11 | A: `decision_format` → the RDC1 ID | `invalid_retained_data` |
| X12 | B: X5 offsets 53–60 `00000001 00000000` → `00000002 00000001 00000000` ([1, 0]); → `00000002 00000000 00000000` ([0, 0]); → `00000001 00000001` ([1], index ≥ count 1) | `invalid_retained_data` |
| X12p | B′: store B with `V2` saved pinned (source 1); successor document `S2′` (ref `S2`) carries `V2` unchanged and its pinned EUR/USD 5/4 (source 2); X5 bytes | `invalid_retained_data`: index 0 names a pinned override |
| X13 | A: X4 offset 56 `00` → `02` | `invalid_retained_data` |
| X14 | A23; manual retry under key X1 | `unsupported_retained_data` (unchanged) |
| X15 | B after its sync closure: manual save (source 1) from head `S2`, installation `I`, `operation_key` = X1's bytes, decision `M3`, successor `B3`, override `V3` pinned EUR→USD `1.25`, basis policy `P` with no observations or edges, as store B's base, so no observation row is added (store B has no key X1) [I872C-16] | Read as a manual introduction; no sync check |
| X16 | A: manual retry (source 1) under key X1 | `identity_conflict` after sync verification; no receipt |
| X17 | A + added observation row `O9`, ROB1 ID, ROB1 `O9` (quote EUR/USD `1.30`, source 2); occurrence: X2 offset 21 `31` → `39`, `observation_ref` → `O9` | `invalid_retained_data` (oracle row 8) |
| X18 | A: X2 offsets 4–9 → `0000012c` + 300 × `44` (field limit; body 320 bytes) | `resource_limit` |
| X19 | A: X4 offsets 52–55 `00000000` → `00000401`, then 4,100 × `00` before offset 56 (count limit; 4,157 bytes) | `resource_limit` |
| X20 | A on v24: X4 + 9,717 × `00` (9,774 bytes); and the same change in A23; both read by a manual retry under key X1 | v24 `resource_limit`; v23 `unsupported_retained_data` |
| X21 | B: revision row `S2`, column `document`: old = the shipped encoding of store B's `S2` input with construction time 1,764,547,200,000; new = the shipped encoding of the same input with construction time absent (source 2) | `invalid_retained_data` |
| X22 | A with the occurrence row not inserted (oracle row 6); `head()` | `invalid_retained_data` |
| X23 | B + added manual occurrence row: `override_ref` `V9`, `decision_ref` `D2`, `revision_ref` `S2`, `body` = the bytes of `V2`'s stored body, read from store B (oracle row 7); `head()` | `invalid_retained_data` |
| X24 | B + added sync occurrence row: `decision_ref` `M2`, `revision_ref` `B2`, `observation_ref` `O2`, `format` the RSO1 ID, `body` `52534f31 00000002 4d32 00000002 4232 00000002 4f32` (4+3×6 = 22), read by `revision("B2")` (oracle row 9, manual decision); and, separately, X5o's row with `revision_ref` → `B2`, read by `revision("S2")` (wrong successor) | `invalid_retained_data` (each in its own copy of B) |
| X25 | A: `sync_key_lookup(I, W1)` | `sync` |
| X26 | A: `sync_key_lookup(I, W9)` | `absent` |
| X27 | B after X15: `sync_key_lookup(I, W1)`, whose key equals X15's manual key | `other_kind` |
| X28 | B with decision row `D2` and occurrence row X5o not inserted, so `S2` (parent `B2`) is decisionless; + added sync occurrence row: `decision_ref` `M2`, `revision_ref` `S2`, `observation_ref` `O2`, `format` the RSO1 ID, `body` `52534f31 00000002 4d32 00000002 5332 00000002 4f32` (4+3×6 = 22), read by `revision("S2")` and `head()`; and, separately, B + added sync occurrence row: `decision_ref` `M2`, `revision_ref` `E`, `observation_ref` `O2`, `format` the RSO1 ID, `body` `52534f31 00000002 4d32 00000001 45 00000002 4f32` (4+6+5+6 = 21), plus an added decision row `D3` (contradictory, naming `E` as successor): `decision_ref` `D3`, `installation_ref` `I`, `operation_key` `52534b31 00000002 5733` (RSK1 `W3`, 10), `base_ref` `B2`, `successor_ref` `E`, `intent_format` the RSI1 ID, `intent` `52534931 00000001 49 0000000a 52534b3100000002 5733 00000002 4433 00000002 4232 00000001 45 00000002 4f32` + Basis `00000001 50 00000001 00000002 4f32 00000001 00000000 0000000000000001` (4+5+14+6+6+5+6 + 31 = 77), `decision_format` the RSD1 ID, `decision` `52534431 00000001 49 0000000a 52534b3100000002 5733 00000002 4433 00000002 4232 00000001 45 00000002 4f32 00000002 4132 00000001 00000000 01 0000019ad7358400` (4+5+14+6+6+5+6+6+8+9 = 69); read by `revision("E")` (root) [V872C-3] | `invalid_retained_data` (each in its own copy of B) |

**Oracle mapping [I872C-7].** Publication oracle rows 6, 7, 8 and 9 are X22, X23, X17, and X24 with X28. No
override-only lookup entry point ships; the override-only reader row maps to X16. Rows 3–5 stay with
#402; rows 1, 2 and 10 were the catalog stage's.

## 7. Decided (872.27)

- **Q1** `work_ref` is 1–248 bytes, so RSK1 fits the 256-byte key column. Over the cap, encoding and
  `sync_key_lookup` refuse `resource_limit` before any SQL. #402 adopts the bound (G872-4).
- **Q2** RSD1 keeps one opaque `attempt_evidence` ref of at most 256 bytes. Owner identity, clocks and
  qualification stay in #402's Work receipt.
- **Q3** Expired overrides are base indices, under `rate-sync-publication-logic-v1.md` correction 01
  (§3, §4 step 5, X12). Inline refs (up to 1,024 × 260 bytes) could exceed the 32,768-byte decision
  column sealed at v17.
- **Q4** Below the relation witness the sync IDs stay unknown: `unsupported_retained_data`, so
  outcomes on v17–v23 stores do not change (X14, X20).
- **Q5** No writer is exposed. Tests seed sync rows under §8.
- **Q6** `rate_sync_relation` lives in `sqlite_successor_readers.hpp`, beside `routed_successor`.
- **Q7** RSD1 keeps only the receipt UTC; elapsed tick and epoch stay in #402's Work receipt.

## 8. Encoders, fixtures and gates

**Encoders.** The codec stage ships private encoders and decoders for RSK1, RSO1, RSI1 and RSD1, one
field grammar each, as for the manual codecs; `sync_key_lookup` uses the RSK1 encoder. No writer or
staging path calls the others in this stage. The tests stage adds one row per X1–X5o requiring
`encode(X-row inputs)` to equal its literal bytes, which proves the fixture bytes reachable through
the shipped encoders. Encoders run the existing no-growth scan before writing.

**Fixture sources ([872.29](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7290348196), [872.30](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7290470856), [872.31](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7290545140), [872.32](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7290634792)).**
Each row comes from the first source that can make it:
1. **The shipped writer path.** Manual decision rows (X12p, X15, X16 and store B's base) come from the
   shipped manual `preview`/`save`, never SQL.
2. **Shipped encoders.** RSV1 and ROB1 documents that the shipped core codecs can produce come from
   them; a test that also derives one by hand asserts that the codec output equals the hand bytes.
3. **Literal bytes by fixture SQL**, only for:
   - (a) **the sync closure** [872.31]: the decision row with RSD1 and RSI1, the RSO1 occurrence row,
     the successor revision rows (`S1`, `S2`, `S2′`), the accepted ROB1 rows (`O1`, `O2`) and the
     head move, named by row and column with old and new value [872.30]. Their documents still come
     from source 2; only the INSERT is literal. A shipped path is used where it can make one of
     these rows without adding a manual decision or otherwise changing the store under test; §6
     says row by row why none can. No sync writer exists yet (G872-3);
   - (b) refusal-only mutations, omissions and added rows.

Conditions:
- A mutation or added row serves only an expected refusal (X6, X8–X14, X17–X24, X28). It starts
  from a named valid row (§6, or one made by source 1 or 2) and states the exact change: field or
  byte offset, old value, new value. No mutation serves an accepting row.
- A hand-derived RSV1 or ROB1 without a codec cross-check is used only for a refusal mutation or when
  no shipped codec can produce it, and that row says why.
- From 872.27: no DDL; every constraint, foreign key and `CHECK` stays on; every row is within its
  column caps; each fixture names its X row and states its derivation.
- Every row runs on a fresh copy of its named base store, unless the row says it builds on another
  row (X27 on X15) [I872C-14].

**Gates carried by this stage.**
- **G872-3 (#402), writer reachability (872.27 Q5c, widened by 872.30, 872.31).** When #402 ships the
  publication writer, its tests show for the X-row inputs that it produces each sync closure row
  (decision, occurrence, successor revision, accepted ROB1) and the head state byte-equal to the
  fixture, or they replace those rows and the head move with writer-made ones.
- **G872-4 (#402)**, the WorkRef bound of Q1.
- G872-1 (#402), G872-2 (#294), 609.16 and #855 are unchanged.
