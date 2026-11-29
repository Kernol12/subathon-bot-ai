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
stage. Rebind correction 01 records the actual predecessor, the reader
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
| Manifest budget | The step adds 1,929 UTF-8 bytes over the v23 projection. The compiled advance manifest (IDs v1–v22, projections v22 and v23, SQL and projection v24) is 470,880 UTF-8 bytes |
| Entry point [872.4] | A private, compiled, guarded, additive advance from an exactly authenticated v23 head, following #609's v23 precedent. It applies every missing successor entry in one transaction. Caller manifests above v22 stay refused. Production use stays gated by 609.16 and #855 |
| Extension point [872.4] | `sqlite_successor_catalog()`: one sealed, ordered list of successor entries `{version, id, kind, statements, projection, step digest, prefix}`. The writer's recognition and the advance both derive from it. Each later step (#730, #221, #816, #240, #776) adds exactly one entry. #872 implements kind `additive` only |
| Recognition [872.4, 872.6; M8] | Authenticated heads are exactly {22, 23} plus each entry version. The writer's recognition budget is unchanged at 12/187/1322 and 634/7334/693858; v24 charges 10/187/1009 and 328/3747/352983 |
| Exact plan dispatch [872.6] | Exact authenticated set {23, 24}, never `>= 23`. Unknown or forged heads refuse typed with no fallback |
| Rate readers [872.5] | #867 routes the rate-override family at v22+. #872 adds only its own authenticated v24 identity |
| Other reader families [872.8] | At v24 they mirror main's v23 result at binding time, which today is a typed refusal |
| Revisions without a decision [872.7] | Unchanged. The governing §9 sentences require pins to be preserved and provenance to be retained, not a refusal |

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
- **M7** — The manifest budget is measured for the shape fixed by C2: 470,880 UTF-8 bytes. The implementation seals its compiled limit at the measured value.
- **M8** — The writer recognition budget is re-derived and stays unchanged at 12/187/1322 and 634/7334/693858. The v24 charge is 10/187/1009 and 328/3747/352983.
- **M9** — The binding-gate paragraph records results instead of open gates. No behavior sentence changed.
- **M10** — The DDL is byte-identical to the reviewed file. The logical contract is unchanged.
- **C1 / 872.3** — #872 binds v24. #221's v24 (221.4) and #777's v25 (777.3), including #777's "pre-v25" wording, are provisional and renumber mechanically in their own corrections.
- **C2 / 872.4** — A private, compiled, guarded, additive v23 → v24 advance, following #609's v23 precedent. The extension point is `sqlite_successor_catalog()`. Writer recognition and the advance both derive from it, and each later step (#730, #221, #816, #240, #776) adds exactly one entry. Only kind `additive` is implemented; a rebuild entry needs #609's stopped-writer executor behind the same list. Caller manifests above v22 stay refused. Production use stays gated by 609.16 and #855.
- **C3 / 872.5** — #867 routes the rate-override family at v22+, and #872 adds only its own authenticated v24 identity. #872's implementation merge is gated on #867.
- **C4 / 872.6** — The exact plan and bundle gate `== 23` becomes the exact authenticated set {23, 24}, never `>= 23`. Unknown or forged heads refuse typed with no fallback. No frozen oracle loses an assertion.
- **C5 / 872.7** — Rate revisions without a decision stay unchanged. §9 ("Provider updates preserve pins … Retain the fetched observations separately for provenance"; "store source provenance per snapshot") requires no refusal.
- **C6 / 872.8** — At v24, the terminal partition, Contribution Review, milestone routing and interruption, refund and modifier readers mirror main's v23 result at binding time. Today that result is a typed refusal.
- **C7 / M8** — The recognition budget re-derivation reproduces the sealed STORAGE-003 ledger exactly. No constant changes.

## Review packet

Correction 01 r2 is kept untracked in the stage worktree, under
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
