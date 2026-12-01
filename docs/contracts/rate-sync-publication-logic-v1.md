# Accepted rate sync publication (#872)

Tier A logical draft at protected main `e287a94b50d238edc639297b887a962be60db868`.
Inputs are #727 durable rate revisions, #406 exact-rate and pin rules, and
the #402 publication delta (402.10). The physical catalog is unbound behind #609.

## Trusted writer seam

The #402 owner invokes the bridge inside the existing controlled writer unit.
It supplies an installation, owner-minted WorkRef, expected effective head,
authenticated latest-attempt evidence, immutable fetched observation, qualified
receipt clocks, and the qualified source-policy facts and ordered edges needed
by #406. Callers cannot submit a precomputed effective table or a trusted
completion. The bridge never dispatches provider work. The owner retains
attempt accounting, scheduling, freshness and rebase intent ownership.

The #402 owner checks the installed owner identity, trusted sink and current
execution authority before admission or receipt disclosure. A manual override
grant does not confer sync authority. A fresh publication also requires current
source-policy qualification. Exact replay needs current owner authority and
verified saved evidence, without consulting live provider facts or the current
head. Denial discloses no retained state.

The owner's durable Work receipt is authoritative for every committed outcome,
including unchanged and stale-head results that have no effective decision.
After authority, look up the final WorkRef and compare canonical bytes before
examining a live head or allocating keys. Exact replay verifies the retained
closure and returns the original outcome. Changed bytes produce identity
conflict. A changed-publication receipt additionally verifies the linked
decision, revisions and typed occurrence. Unknown commit requires exact
owner Work readback before any repeated effect.

The Work result records the canonical command binding and durable outcome.
For a published or unchanged result, it identifies the separate sync receipt,
which links the new fetch evidence to the verified effective head and its
retained active basis. A stale result retains the accounted fetch provenance
and the rebase intent identity in the owner state, without a sync receipt.
Only a changed publication inserts an effective decision and thereby occupies
its operation key. Unchanged and stale outcomes leave no effective key
reservation, and their replay uses the owner Work receipt.

Fresh Work checks the exact expected effective head in the same writer unit.
A mismatch lets the owner commit accounting, retain the observation and stage
one internal rebase. It adds no publication or success-time effects. Rebase
uses fresh Work, current source policy and the current head with zero provider
handoffs. Temporary holds, terminal resolution and latest-result supersession
follow the reviewed #402 delta.

Before either success path, hydrate the verified head and validate each
active override's exact occurrence key, body, introducing decision and
introducing revision under #727. Head and revision readers dispatch by
retained operation kind through the appropriate verifier, including the
typed publication verifier for sync successors. Use #406
`propose_rate_update` with the qualified ordered edges. Permanent pins carry
forward byte-for-byte. A temporary override expires when the accepted observation’s own quotes
connect its pair, directly or indirectly, before applying manuals and even
when values are equal. Retain its
original occurrence. The typed publication decision records the exact
expired override refs, derived by comparing base and successor override sets
[correction 01].

For unchanged reuse compare exact normalized components and the complete
retained override set, including occurrence identity, bodies and expiry.
Compare the source-policy basis identity and ordered selected constraints by
canonical pair/direction, exact value and spelling, authority qualification
and source publication timestamp, including unknown timestamps. Exclude
candidate and parent identity, observation and request refs, and fetch or
construction clocks from this equality alone. A changed publication timestamp
or expired override therefore requires a successor even if rates are equal.
Exact retained closure still compares canonical bytes, including excluded fields.

#402's immutable fetch record references the single canonical ROB1 row in
#727's observation relation. Stage that row or verify exact canonical byte
equality if already present. The occurrence references the fetch record's
canonical observation identity. Every observation embedded by RSV1 must
re-encode byte-identically to its standalone ROB1 row. A fetch not selected
into the effective basis still retains its ROB1 row. Source refs stay opaque:
resolve exact identities and bytes inside the composed writer, without
dereferencing live provider or account data or exposing private refs.

On unchanged reuse leave the checked head and its effective basis intact
and let the owner publish the new receipt. On change append one successor,
decision and typed occurrence, then compare-and-set H exactly once in the
same writer unit with the owner's receipt and success effects. Use the
original qualified receipt UTC for successor construction and decision
acceptance, absent if unqualified. Carry both the original receipt UTC and
elapsed tick and epoch, with their qualification evidence, through rebase.
Apply owner success effects using those original facts under #402's clock
rules. Wake clocks never substitute for receipt clocks, and publication age
continues to derive from the provider timestamp.

Proposed outcomes: replayed, identity_conflict, stale_effective_head,
unchanged, published, denied, invalid_input, resource_limit,
invalid_stored_data, unsupported_stored_data, storage_failure and indeterminate.
Retain #727’s distinction between proposal refusal, bound overflow, malformed
retained data, unknown well-bounded formats and known writer failure. Failures disclose no partial receipt. Proposed format IDs:
`subathon.internal.rate-sync-intent.v1`,
`subathon.internal.rate-sync-decision.v1` and
`subathon.internal.rate-sync-occurrence.v1`. Exact encodings stay unbound.

## Independent examples

| Case | Inputs | Expected |
| --- | --- | --- |
| Pin and new edge | Current head H carries a 3/2 EUR/USD pin. Accepted observation EUR/USD 1.30 and EUR/GBP 0.80. | Successor of H retains 3/2, inverse 2/3 and EUR/GBP 4/5; USD→GBP is 8/15. Preserve the fetched 13/10 separately. |
| Unchanged | H has EUR/GBP pinned at 3/2 and fetched EUR/USD 5/4 published at 07:00. At 09:00 accept a distinct fetch with the same authority basis, spelling and 07:00 source timestamp. | Head H stays; zero effective successors or decisions. Owner retains a fresh fetch and one receipt linked to H, with fetch age zero and publication age two hours. |
| Override interleaving | Work W expects H with EUR/USD pinned at 3/2. Its observation quotes EUR/USD 1.30 and EUR/GBP 0.80. A manual edit replaces the EUR/USD pin with a 7/4 pin at H2 before W settles. | W retains accounting and observation and stages one rebase, with zero publication. New Work uses H2, preserves EUR/USD at 7/4 and inverse 4/7, adds EUR/GBP 4/5 and derives USD/GBP 16/35. Relative to H2 alone the two GBP pairs and their inverses become available. Zero additional sends. |
| Lost acknowledgement | A changed publication commits, acknowledgement is lost, then the head advances for unrelated work. | Exact W resolves its saved receipt, without touching the new head or adding another decision or occurrence. |
| Identity mismatch | Reuse W with a different expected head or fetched evidence. | Conflict, with zero publication, writes or receipt disclosure. |

## Publication occurrences and operation keys (872.1–872.2)

A changed publication adds one typed publication occurrence linked to the
shared durable decision and successor revision. It references the canonical
immutable observation identified by #402 evidence. It carries no override
identity or override body. The successor preserves the prior pins unchanged.
Override occurrence enumeration still reads the original relation. Updated
manual save/retry, removal and operation-receipt readers encountering a
publication key verify its retained typed closure and return the existing
identity conflict without disclosing its receipt. Existing manual inputs
remain valid bounded BLOBs even when their bytes match a sync key. Restore
and catalog validation dispatch on known format pairs and validate the
appropriate occurrence shape. Readers without the new codecs refuse
unsupported formats or catalog identity through their existing checks.
Malformed known closure is invalid stored data.

The installation-scoped sync key is an injective typed encoding of the
owner-minted WorkRef, with total encoded size 1–256 bytes. Under the same
writer fence the owner checks prospective keys against existing effective
operations before canonical admission, including for Work that may later
resolve unchanged or stale. On collision the owner alone re-mints before
admission and persists or exposes only the final WorkRef, which is the sole
identity for retry and readback. Exact admitted replay precedes allocation.
Collision during sync key allocation is invisible to callers. The typed encoding refines 402.10’s namespace without reserving a prefix. New manual
writes have no prefix restriction and historical keys retain their bytes.

| Additional case | Inputs | Expected |
| --- | --- | --- |
| Existing manual key | A historical manual key equals the first proposed encoded sync key. | The owner chooses a fresh WorkRef before admission. The manual key and receipt remain intact and sync publishes once under the new key. |
| Override-only reader | Read the original manual occurrence, then use an override-only decision lookup on a sync decision. | The original occurrence is unchanged. The sync decision produces identity conflict after typed closure validation, with no override body decoded. |

## Numbered corrections

- **01 / advisor [872.27](https://github.com/Kernol12/subathon-bot-ai/issues/872#issuecomment-7290130834) Q3** (codec stage, [rate-sync-codecs-v1.md](rate-sync-codecs-v1.md) §3):
  the exact expired override refs are recorded as strictly ascending zero-based indices into the
  immutable base revision's override vector, resolved and verified at read. Reason: inline refs can
  exceed the document caps of the decision relation sealed at v17. The text above stays as it is.
