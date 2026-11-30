# Rate sync codecs and reader dispatch — codec stage draft r2

RATES-015 [#872](https://github.com/Kernol12/subathon-bot-ai/issues/872), codec stage, Tier A. Specification
v0.45 §9 / FX-06. Bound to main `e2f34120` (the RATES-015 implementation merge, v24 head with
`subathon_rate_sync_publication_occurrences` empty). This file binds what
[rate-sync-publication-v1.md](rate-sync-publication-v1.md) leaves to the codec stage [02.5]: the exact
typed sync decision and occurrence codecs, their budgets, the `read_decision` and operation-lookup
dispatch and the collision-probe interaction. The publication semantics stay in that contract and in
[rate-sync-publication-logic-v1.md](rate-sync-publication-logic-v1.md); nothing here restates them.
The one logic change, how expired refs are recorded, is that file's correction 01. Advisor decision
[872.27](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7290130834) settled Q1–Q7 (§7); r2 records them.

## 1. Scope

| Item | Pinned before this stage | Bound here |
| --- | --- | --- |
| Format IDs | Proposed names (logic contract) | Exact bytes, lengths and magic pairs (§2) |
| Publication occurrence | DDL, column caps, refs equal columns | RSO1 grammar and cap 784 (§3) |
| Typed sync key | Injective, 1–256 bytes, no reserved prefix | RSK1 grammar (§3) |
| Sync decision row | Shared decision relation, accepted-fetch ref | RSI1 / RSD1 grammars and caps (§3) |
| Reader dispatch | "Dispatch by retained operation kind" | Format-pair matrix, relation witness, refusal classes (§4) |
| Collision probes | Manual probes see sync ids through common relations | Manual probes unchanged; sync-side probe (§5) |

Out of scope: any publication writer or entry point (the trusted owner seam arrives with #402's
composition; G872-1 and the writer-reachability gate of §8 stay there), WorkRef minting, the #402
Work receipt and its clocks, the API host's v24 admission (G872-2, #294), and production use
(609.16, #855). No DDL or catalog change.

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
- **Expired list** (logic correction 01, 872.27 Q3). The exact expired override refs are recorded as
  strictly ascending zero-based indices into the immutable base revision's RSV1 override vector,
  resolved and verified at read. Each index names a temporary override of the base, and the list
  equals exactly the base overrides that are temporary and absent from the successor. The count is
  at most 1,024 (the RSV1 override limit).

| Envelope | Minimum | Maximum, including magic | Derivation of the maximum |
| --- | --- | --- | --- |
| RSK1 | 9 | 256 | `4 + 4 + 248`; equals the `operation_key` column cap |
| RSO1 | 19 | 784 | `4 + 3 × (4 + 256)` |
| RSI1 | 55 | 206,440 | `4 + (4 + 4,096) + 5 × 260 + Basis`, Basis = `260 + (4 + 16 × 260) + (4 + 16,384 × 12)` = 201,036 |
| RSD1 | 52 | 9,773 | `4 + 4,100 + 6 × 260 + (4 + 1,024 × 4) + (1 + 8)` |

RSI1 fits the 229,376 intent column and RSD1 the 32,768 decision column; RSO1 fits the 32,768 body
column. The selected-row preflight in `RateRows::decision` gains these two tighter limits beside the
removal ones, and the occurrence select uses 784, so an over-cap retained length is a resource
refusal before the BLOB is fetched. Encoders run the existing no-growth scan before writing.

## 4. Reader dispatch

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
RSK1. Any failure inside the caps is `invalid_retained_data`.

**Sync verifier** (used by head, revision, operation-lookup and recovery readers):

1. Successor parent equals the base; both revisions read as today.
2. Exactly one occurrence row by `decision_ref` and the same row by `revision_ref`; format column is
   the RSO1 ID (else `unsupported_retained_data`); RSO1 decodes and matches its columns and RSD1.
3. No manual occurrence with this `decision_ref` or with `revision_ref` = successor.
4. Manual occurrences of base and successor verify through the existing closure; every RSV1 source
   embedded in the successor re-encodes byte-identically to its ROB1 row; the accepted observation
   and each basis observation decode as ROB1.
5. `propose_rate_update(base, accepted, indexed basis edges, successor)` re-encodes byte-identically to
   the successor RSV1. Each expired index resolves to its `override_ref` in the base, and the
   resolved list equals the recomputed one (logic correction 01).

Steps 1–5 refuse `invalid_retained_data` without repair; selected-row and writer preflights stay.

**Manual verifiers** (introduction and removal) add, only when the relation is witnessed, the check
that no sync occurrence row has their `decision_ref` or their successor as `revision_ref`.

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

Refs are single ASCII bytes or pairs. Hex is grouped by field; the derivation is the field sum shown.

| ID | Input | Expected bytes (hex) | Length |
| --- | --- | --- | --- |
| X1 | RSK1, work_ref `W1` | `52534b31 00000002 5731` | 4+6 = 10 |
| X2 | RSO1, decision `D1`, successor `S1`, observation `O1` | `52534f31 00000002 4431 00000002 5331 00000002 4f31` | 4+3×6 = 22 |
| X3 | RSI1, installation `I`, key X1, decision `D1`, base `E`, successor `S1`, accepted `O1`, Basis policy `P`, observations [`O1`], edges [(0, 1)] | `52534931 00000001 49 0000000a 52534b3100000002 5731 00000002 4431 00000001 45 00000002 5331 00000002 4f31` + Basis `00000001 50 00000001 00000002 4f31 00000001 00000000 0000000000000001` | 4+5+14+6+5+6+6 + (5+10+16) = 77 |
| X4 | RSD1, as X3, evidence `A1`, expired [], time absent | `52534431 00000001 49 0000000a 52534b3100000002 5731 00000002 4431 00000001 45 00000002 5331 00000002 4f31 00000002 4131 00000000 00` | 4+5+14+6+5+6+6+6+4+1 = 57 |
| X5 | RSD1, installation `I`, key RSK1(`W2`), decision `D2`, base `S1`, successor `S2`, accepted `O2`, evidence `A2`, expired [0], time 2025-12-01T00:00:00Z = 1,764,547,200,000 ms | `52534431 00000001 49 0000000a 52534b3100000002 5732 00000002 4432 00000002 5331 00000002 5332 00000002 4f32 00000002 4132 00000001 00000000 01 0000019ad7358400` | 4+5+14+6+6+6+6+6+8+9 = 70 |

1,764,547,200,000 = 20,423 days × 86,400,000 ms since 1970-01-01; its hex is `0x19AD7358400`.

| ID | Case | Expected |
| --- | --- | --- |
| X6 | `operation_key` `52534b31 00000000` (empty work_ref) on a sync row | `invalid_retained_data` |
| X7 | RSK1 encode of a 249-byte work_ref | `resource_limit`, before SQL |
| X8 | X2 with one trailing byte `00`; or magic `52534f32` | `invalid_retained_data` |
| X9 | Occurrence row of length 785 | `resource_limit` before the BLOB is fetched |
| X10 | Occurrence format `subathon.internal.rate-sync-occurrence.v2` | `unsupported_retained_data` |
| X11 | Decision pair (RSI1 ID, RDC1 ID) at v24 | `invalid_retained_data` |
| X12 | X5 with expired `[1, 0]`, `[0, 0]`, an index ≥ the base override count, or an index naming a pinned override | `invalid_retained_data` |
| X13 | X4 with the time tag `02` | `invalid_retained_data` |
| X14 | RSI1 pair on a verified v23 store | `unsupported_retained_data` (unchanged) |
| X15 | Manual decision whose `operation_key` is X1's bytes | Read as a manual introduction; no sync check |
| X16 | Manual retry under a key holding a valid sync record | `identity_conflict` after sync verification; no receipt |
| X17 | X2 whose observation `O9` names another existing ROB1 row | `invalid_retained_data` (publication oracle row 8) |

Rows X12–X17 need a closure built from these bytes plus RSV1/ROB1 documents derived under the bridge
grammar; the tests stage derives those documents independently and states the derivation (§8).

## 7. Decided (872.27)

- **Q1** `work_ref` is 1–248 bytes, so RSK1 fits the 256-byte key column. Over the cap, encoding and
  `sync_key_lookup` refuse `resource_limit` before any SQL. #402 adopts the bound.
- **Q2** RSD1 keeps one opaque `attempt_evidence` ref of at most 256 bytes. Owner identity, clocks and
  qualification stay in #402's Work receipt.
- **Q3** Expired overrides are base indices, under logic correction 01 (§3, §4 step 5, X12). Inline
  refs (up to 1,024 × 260 bytes) could exceed both document caps of the decision table sealed at v17.
- **Q4** Below the relation witness the sync IDs stay unknown: `unsupported_retained_data`, so
  outcomes on v17–v23 stores do not change (X14).
- **Q5** No writer is exposed. Tests seed sync rows under the fixture conditions of §8.
- **Q6** `rate_sync_relation` lives in `sqlite_successor_readers.hpp`, beside `routed_successor`.
- **Q7** RSD1 keeps only the receipt UTC; elapsed tick and epoch stay in #402's Work receipt.

## 8. Encoders, fixtures and gates

**Encoders.** The codec stage ships private encoders and decoders for RSK1, RSO1, RSI1 and RSD1,
built from one field grammar each, as the manual codecs are. `sync_key_lookup` needs the RSK1
encoder. No writer or staging path calls the others in this stage. The tests stage adds one row per
X1–X5 requiring `encode(X-row inputs)` to equal that row's literal bytes, so the fixture bytes are
proven reachable through the shipped encoders.

**Fixture conditions (872.27 Q5).** A tests-stage fixture that seeds sync rows:
- writes only §6's literal bytes, and the independently derived RSV1/ROB1 documents of X12–X17, into
  the existing columns of the shipped v24 schema;
- runs no DDL and disables no constraint, foreign key or `CHECK`;
- keeps every row within its column caps;
- names its X row and states its derivation; the X12–X17 closures state theirs.

**Gates carried by this stage.**
- **Writer reachability (#402, 872.27 Q5c; proposed ID G872-3).** When #402 ships the publication
  writer, its tests show that the writer's output for the X-row inputs is byte-equal to the fixture bytes, or they replace the
  fixture rows with writer-made rows.
- G872-1 (#402), G872-2 (#294), 609.16 and #855 are unchanged.
