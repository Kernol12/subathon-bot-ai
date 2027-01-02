# Contribution evidence SQL adapter — revision 1

Task: STORAGETEST-014 / STORAGE-014. Authority: specification v0.45 §§3.2–3.5,
§14, DB-01, [slice brief](https://github.com/Kernol12/subathon-bot-ai/blob/f674131464b5907be0ec390b40bd1d1436e36c7e/docs/tasks/EPIC-009/STORAGE-014.md),
[contribution eligibility/linkage](contribution-eligibility-v1.md),
[event/state boundaries](event-state-boundaries-v1.md),
[writer work](writer-transactions-v1.md),
[receipt SQL](sqlite-receipts-v1.md) and [retention](retained-context-v1.md).
This is an initial internal contract proposal, not implemented SQL, API, tests or
provider proof. Root owns exact additive migration3/DDL/order/projection/digests;
reviewed retention1/receipt2, existing interfaces/assertions and release scope remain.

## Preserve the existing service boundary

Implement the unchanged [ContributionRepository/Transaction](../../server/include/subathon/server/contribution_evidence.hpp)
for the existing [core values](../../core/include/subathon/core/contribution.hpp).
[ContributionEvidenceService](../../server/src/contribution_evidence.cpp) alone
chooses created/linked/duplicate/unresolved and promotes explicit confirmed
evidence. SQL supplies primitives, not correlation, classification, eligibility,
permission, settlement or reconciliation policy. The original
[21 service/core simulations](../../tests/acceptance/contribution_evidence_tests.cpp)
remain unchanged fake-backed evidence, not retroactive SQL proof.

`find_receipt(receipt_id)` looks up a **contribution observation** and its current
association, not a receipt-intake record. An existing receipt without an observation
returns absent here. `find_activity(identity)` looks up a contribution by the
exact caller-established activity key; `unresolved_activity(identity)` returns all
matching still-unassociated observations. No lookup guesses a link from a raw
payment/activity reference, event-type spelling, actor/name, money or timestamp.

| Primitive | Required storage effect/result |
| --- | --- |
| find_receipt | Owned exact observation/current optional association, or absent; no new observation |
| find_activity | Owned contribution/current state for exact verified four-tuple, or absent; never first/latest among ambiguous matches |
| unresolved_activity | Complete bounded collection with matching present verified key and SQL NULL association, in ascending canonical ReceiptId order |
| create | Allocate one ContributionId, anchor immutable first support receipt, store supplied optional activity identity and current state |
| append_observation | Insert one exact receipt observation, supplied evidence/role/proof/support conditions and optional association; no evidence merge |
| link_observation | Resolve an existing NULL association to a compatible existing contribution; same exact association is an idempotent no-op, another target is refused |
| update_state | Replace only that contribution's current state with supplied values; no original/observation change or implicit promotion |
| commit | Acknowledge actual physical session commit before the service returns |

The first support supplies immutable original facts/arrival and captured support
conditions, even if confirmation arrived first. Its observation preserves those
conditions forever; the contribution's separate current state may be changed by
explicit update_state calls. Existing service confirmation changes only payment
evidence; delayed unknown/unconfirmed input cannot overwrite confirmed proof or
first context. The SQL adapter must not implement that decision on the service's
behalf or derive it from references. Direct state writes are trusted primitive
operations, not evidence that an actor was authorized to make them.

## Receipt originals, committed preconditions and real references

ContributionReceipt means the immutable **original** receipt projection: ReceiptId,
four-part receipt identity, original facts and original arrival. Compare every
supplied projection field with the actual main.subathon_receipts original before
create/append accepts it. Resolve that original's real configuration and context
in their corresponding retained namespaces on the same session. Never substitute
an intake retry/conflict attempt, latest arrival, mutable current context, source
time for arrival time or an incomplete/default receipt. Growing intake attempts
remain receipt audit, not extra contribution observations.

A missing actual receipt is a known storage refusal on create/append, not a newly
invented receipt. A supplied projection differing from the existing original is
an explicit mismatch refusal, not an override/reclassification. A selected stored
original/dangling target with invalid type/shape/range fails as stored corruption.
Finds of existing contribution data validate their selected original/observation
projections and retained targets before returning owned records. The context's
optional known config link need not equal original arrival.configuration_ref:
receipt/retention contracts require each actual target to resolve, not that new
cross-field equality. Unknown known-link absence stays absent.

**Trusted upstream precondition:** each supplied receipt was committed before this
contribution transaction began, is non-conflicting normalized original input, and
has the caller-established support/confirmation classification. SQL projection
comparison and same-session visibility prove neither earlier commit nor absence
of a conflicting intake history. The present writer session exposes no committed-
when-began capability. This revision preserves that precondition instead of claiming
that a nonempty string, boolean, copied snapshot or current SELECT proves it.
Processing an intake newly staged in this same transaction is outside the supported
calling contract. Normal routing completes receipt intake and its committed work,
then uses a later contribution work item. No private writer introspection, second
writer, hidden read connection or nested transaction is introduced to fake proof.

Later implementation needs a private original-only lookup by ReceiptId on the
existing active session inside the new014 module, returning the existing
ContributionReceipt projection with strict receipt SQL decoding/target validation
and owned bytes. Test it through the public contribution adapter; no new public
lookup API is needed merely to expose this helper. Concrete reuse/decoder details
remain a separate API/implementation review gate. Existing13 public find is by
identity and loads full growing history, so wrapping
another ReceiptRepository/commit or using its find as a new original-only capability
is unsuitable. No current13 header/source/test is modified by this proposal.

## Identity, association and ambiguity

VerifiedActivityIdentity is exact provider, stable source/account, linkage namespace
and opaque activity ID. All four are required nonempty BLOB values when present;
all absent values are SQL NULL together. A database UNIQUE constraint protects
one contribution per present four-tuple. Another UNIQUE protects one contribution
per original support ReceiptId, including support without a verified activity key.
Receipt-origin equality and nonempty proof requirements already belong to the
service's validated observation shape; the adapter preserves those exact values.

`verification_ref` is immutable observation provenance and does not participate in
activity identity uniqueness. No SQL lookup treats its nonempty bytes as provider
verification/authorization. Different real origin/account/namespace/opaque tuples
stay separate, even with identical evidence and money. No-key support may create
its own contribution; no-key confirmation stays unassociated rather than matching
by resemblance.

One observation row per ReceiptId has a primary/unique key. A direct duplicate
append is a real constraint failure, not an upsert or storage-side duplicate
classification; the existing service handles exact duplicates via find_receipt.
If that service sees the same ReceiptId with a changed observation, its existing
std::invalid_argument behavior remains unchanged. Exact duplicate after linking
returns the now-associated ID, including present ContributionId0.

For a linked keyed observation, its verified identity must exactly equal the
contribution's present key. An unkeyed linked observation can only be that unkeyed
contribution's original support receipt. These are relational consistency checks,
not new provider-proof policy. Link requires both rows and the same compatibility;
it can move only NULL to the compatible ID or leave the same ID unchanged. Never
retarget an already associated observation or enrich an originally absent key/proof.
A mismatched key, incompatible no-key association or different existing target is
an explicit association conflict with rollback. Missing write targets fail rather
than silently succeeding. Stored ambiguous lookup matches or malformed associations
fail explicitly, never select one arbitrarily or repair data.

Unresolved lookup excludes every non-NULL association, including eight zero bytes.
It must return the full selected collection or a limit error, not truncate pending
confirmations. Link/update primitives do not apply that read materialization cap
as a write quota. Observations and first support snapshot remain immutable after
association/state changes; only association NULL-to-ID and current state are mutable.

## Full-range typed ContributionId and allocator

Independent searches of the agreed contribution/receipt/plan contracts, core/server
values/implementations and existing assertions found no ContributionId0 rejection.
PlanEvent uses optional ContributionId; its capture validation rejects ReceiptId0,
not ContributionId0. A fake starting1 alone defines no product domain restriction.
Therefore this proposal supports **ContributionId0 through UINT64_MAX**, including
allocated/stored zero. ReceiptId remains1..UINT64_MAX under its separate reviewed
plan/receipt rule. Never copy that nonzero check onto ContributionId.

The typed ContributionId codec uses exactly eight big-endian bytes, full uint64
accumulation and strict input length. Actual SQL values must be typeof BLOB/length8,
never TEXT/INTEGER/REAL, even if conversion yields equivalent bytes. The existing
full unsigned byte codec may be reused internally, but the new actual typed SQL
boundary and zero/optional handling need separate reviewed tests/red. Optional
absence is SQL NULL/std::nullopt; BLOB0000000000000000 is present ID0. No truthiness,
nonzero predicate or unsigned-to-signed narrowing may erase it.

| ContributionId value | Required literal BLOB hex |
| --- | --- |
| 0 | 0000000000000000 |
| 1 | 0000000000000001 |
| 9007199254740993 | 0020000000000001 |
| 9223372036854775807 | 7fffffffffffffff |
| 9223372036854775808 | 8000000000000000 |
| 18446744073709551615 | ffffffffffffffff |

Propose one allocator singleton1 with nullable last_allocated BLOB8. NULL means no
contribution allocated; first allocation is0. Thereafter zero is a real last ID,
so next is1. Check canonical bytes/domain/metadata cardinality and consistency
against the greatest actual contribution ID in this no-deletion revision: NULL
requires no contributions; non-NULL equals the greatest ID. Allocate MAX exactly
once, then fail known-uncommitted without wrap, searching gaps or reusing a committed
ID. Update allocator/new contribution/observations/links/state in the same unit.
Failure rolls back the candidate ID; an uncommitted candidate may be reused.
Malformed/missing/inconsistent allocator is corrupt, never reset to NULL/zero.
Future authorized deletion must preserve no-reuse before deleting any contribution.

## Proposed logical rows and exact independent values

Propose three main-schema tables: allocator, contributions and contribution
observations. Contributions hold typed ID, optional activity tuple, original
support ReceiptId FK and full current ContributionState. Observation ReceiptId FK
identifies the original projection, plus kind/evidence, optional verified tuple/
verification reference, optional captured support conditions and nullable associated
ContributionId FK. Receipt originals are already immutable: an original-only join
can reconstruct facts/arrival without duplicating a growing transport history.
Root chooses actual physical layout after reviewing these invariants; no actual
DDL, migration factory, source codec or new core ID is authored here.

A newly created contribution must have its original support observation linked to
it before port commit. This structural complete-unit guard prevents a committed
anchor without evidence; it does not classify facts, promote evidence or replace
support conditions. Earlier unresolved confirmations can be linked in the same
unit. No source deletes or rewrites an observation because support arrived later.

Store std::string values as exact-length BLOB, including NUL/FF/initialEFBBBF,
without QString/UTF decoding, decimal parsing, trimming or case conversion. A
present empty string is nonnull BLOB length0; optional absence is SQL NULL. Pair
optional money decimal/currency together; optional verified link and optional review
decision are all-present groups, not partially NULL structures. Optional support
conditions are a complete conditions block or entirely absent. Required strings
such as policy_ref preserve even an empty supplied value; storage must not invent
a new semantic nonempty rule absent from the existing service/core contract.

All enum/boolean SQL representations require actual INTEGER storage class and
explicit known values. Proposed fixed enum mapping follows the existing declarations:

| Dimension | Stored values |
| --- | --- |
| Observation kind | support0, confirmation1 |
| PaymentEvidence | unknown0, unconfirmed1, confirmed2, not_applicable3 |
| ContributionReview | pending0, not_required1, accepted2, rejected3 |
| EvidencePolicy | require_evidence_review0, accept_provider_report1, record_only2 |
| EvidenceReviewChoice | await_confirmation0, accept_labelled_report1 |
| ContributionApplication | not_applied0, applied1 |
| ContributionReversal | none0, partial1, full2 |
| SettlementGate | unresolved0, clear1 |
| monetary / missing_rate | false0, true1, independently |

Preserve every ContributionConditions field: valuation monetary, optional original
money, optional resolution_ref, independent missing_rate; ordinary review;
evidence policy/policy_ref/optional decision choice+decision_ref+actor_ref;
application, reversal and settlement. Missing original money is not zero/nonmonetary;
a present resolution reference does not clear missing_rate. State/default combinations
remain separate stored facts; no eligibility normalization is performed. A supplied
state update can preserve rejected/applied/full-reversed/unsettled markers while
changing only evidence, exactly as the existing service does.

**Correction 1 (ACCT-012, [#1046](https://github.com/Kernol12/subathon-bot-ai/issues/1046),
advisor 1046.1/1046.3).** [Eligibility Correction 1](contribution-eligibility-v1.md)
adds settlement admission to ContributionConditions: settlement policy, policy_ref,
UnresolvedSettlementReason and an optional decision choice+decision_ref+actor_ref
group. Preserve all of them, exactly as the evidence admission fields, in current
contribution state and in support conditions, and carry them in the capture codec
(`connector_intake_capture.cpp`), the review wire (`contribution_review_wire.hpp`),
the bundle values and its persisted contribution snapshot
(`sqlite_application_bundle_values.hpp`), the reference values
(`reference_runtime_internal.hpp`), the retained plan revision's contribution state
(`subathon_plan_revisions`: writer `sqlite_application_plans.cpp:528–533`, reader
`sqlite_plan_reader_p.hpp:262–271`) and the selected-reference SQL projection and its
budget (`sqlite_reference_capture.cpp:177–195`). Each carrier must round-trip
non-default values and read legacy rows as below through its normal entry point
(advisor 1046.1; Codex V012C-1). New dimension codes, and one appended blocker code;
existing codes unchanged:

| Dimension | Stored values |
| --- | --- |
| SettlementPolicy | require_settlement_review0, accept_provider_settlement1, record_only2 |
| SettlementReviewChoice | await_settlement0, accept_labelled_completion1 |
| UnresolvedSettlementReason | unclassified0, refund_coverage_unverified1 |
| ContributionBlocker (journal/reference codecs) | settlement_record_only after settlement_review_required |

A row or document stored before this correction reads as require_settlement_review,
no decision, empty policy_ref and unclassified; that reproduces the earlier gate. An
unknown stored policy, choice or reason code fails closed as a typed storage failure
(`invalid_stored_data` here, the matching typed decode failure in the other codecs) and
is never mapped to a known code. A stored `clear` with `refund_coverage_unverified` is
likewise `invalid_stored_data` (the matching typed decode failure in the other codecs);
writers never store it. The growth is additive: existing columns, CHECKs and
migration statements of the [schema](sqlite-contributions-schema-v1.md) and of the plan
revision table stay unchanged.
DDL and the version number belong to the implementation's migration.

Clarification 1.1 (tests stage, advisor 1046.6 K3): a `create`, `append_observation`
or `update_state` whose conditions carry `clear` with `refund_coverage_unverified` is
refused as `SqliteContributionInputError::invalid_state`, like the other state shapes
in the input table below, and writes nothing.

**Clarification C1046-K-W (advisor 1046.7/1046.8).** Each carrier treats a present
settlement decision exactly as it treats a present evidence decision: a carrier that
requires non-empty decision_ref and actor_ref for the evidence decision (the review wire,
the modifier-capture budget) refuses a settlement decision with an empty decision_ref or
actor_ref; every other carrier preserves it exactly as it preserves the evidence decision.
The legacy default (`require_settlement_review`, no decision, empty policy_ref,
`unclassified`) is accepted on every carrier; otherwise each carrier treats an empty
settlement policy_ref exactly as it treats an empty evidence policy reference.

**Clarification C1046-L (layout; advisor 1046.12 Q3–Q6, Q11 and 1046.14).** Catalog step v26
`contribution-settlement-admission-v1` adds one side table per SQL carrier, keyed by and FK'd to
its parent row: `subathon_contribution_settlements(contribution_id)` (current state),
`subathon_observation_settlements(receipt_id)` (support conditions),
`subathon_plan_revision_settlements(plan_ref,revision)` and
`subathon_app_contribution_settlements(operation_scope,operation_ref)` (bundle snapshot). Each
holds policy (CHECK 0–2), policy_ref BLOB, reason (CHECK 0–1), an all-or-none decision group
(choice CHECK 0–1, decision_ref, decision_actor_ref BLOB) and a CHECK that refuses the default.
A side row is written only for a non-default admission; no row reads as the legacy default, and a
stored row that encodes the default is `invalid_stored_data`. The capture codec writes `AIC1\3`
only for a non-default admission and reads `AIC1\2` as the default; SRW1 gains an optional trailing
settlement section, written only when an entry is non-default. A `\3` capture or a trailing
section that encodes only the default is refused, so each value has one encoding.
C1046-STATUS: `pending_review` takes precedence over `settlement_record_only`, as over
`record_only_policy`. The bundle bounds each settlement reference by `reference_bytes` and counts
2 enum bytes (policy, reason) + policy_ref bytes, plus 1 + decision_ref + actor_ref bytes for a
present decision. Corrected citations: plan revision writer `sqlite_application_plans.cpp:529`,
reader `sqlite_plan_reader_p.hpp:386`; refund clause `sqlite_financial_refunds.cpp:1320`.
v26 is ACCT-012's step (1046.14), and [65]'s `verified_v26` is that step's witness until #730's re-pin renames its own.

> **2 January 2027 (#738):** the v26 witness is history, a release carries the settlement tables. K25 of [sqlite-successor-catalog-v1.md](sqlite-successor-catalog-v1.md) says what holds now.

**Clarification C1046-L2 (below v26; advisor 1046.15 Q1, corrected by 1046.18).** On a session whose verified catalog head is below 26, a carrier write that carries
a non-default admission throws `SqliteWorkFailure(WorkError::feature_not_implemented)` before any write, so it writes nothing; a default admission writes as today.

Policy/decision/actor/verification/resolution references have semantic retained-
meaning and authorization preconditions in their owning upstream contracts. This
adapter retains their exact known/unknown values but has no finalized SQL namespace
or resolver proving that meaning. Do not reinterpret them as configuration keys,
create fake retained rows, or claim permissions from nonempty bytes. Actual arrival
config/context resolution is physical SQL proof; those other versioned semantic
resolution/authorization gates remain explicit unfinished product work.

ContributionValuation contains no fetched/effective rate, rate source/time or
quote layout. Preserve its actual original_money spellings (for example20.0000,
20.00, signed/long exact decimals) and resolution reference without conversion.
Actual HistoricalValuation rate/source/timestamp/manual provenance belongs to
[application-plan capture](application-plans-v1.md) and STORAGE-015; numeric/valuation
policy remains its agreed scope. No unused rate column or omitted downstream proof
is introduced. Hydrated receipt values retain reviewed uint32/signed64/optional
representations; no new zero/time/version or monetary parser rule is added.

## Transaction ownership, limits and failures

Use the same controlled SqliteWorkContext/Session mechanism as receipt SQL.
Context-mode port begin performs one real context.begin; explicit adopt-active mode
transfers commit/cleanup authority over an already active unit only after wrapper
allocation succeeds, without nested BEGIN. Repository values are inert/single-use/
owner-thread values; the wrapper owns its session/options/state independently of
repository lifetime. A caught second port begin rejects locally and leaves the
first unit healthy. The adopted true-owner/active state is a trusted caller
precondition until actual session operations check it; no writer-state escape.
Construction/allocation failure preserves the caller's cleanup authority or cleans
an already begun unit exception-safely. Wrapper destruction is existing noexcept
cleanup; owner finalization remains the backstop. No hidden queue, SQL handle,
second writer, nested wait or retry appears behind synchronous primitives.

Successful observe returns only after the wrapper's actual session.commit; external
publication still waits for normal committed work completion. In adoption mode all
earlier valid staged work in that unit commits or rolls back with the contribution.
Adoption does not waive the already-committed-receipt upstream precondition.

Propose positive configurable reference_bytes4096, value_bytes262144 and
unresolved_per_lookup1024. Reference bytes cover identity/ref/proof/policy/decision/
resolution strings and the evidence decision's actor_ref. Value bytes cover both
original receipt actor strings, event/money strings, valuation money strings and
selected retained document payloads, preserving receipt13's field-bound roles. The limits
bound exact raw bytes/whole results, not product observation quotas or history
expiry. Selected well-typed larger values/results fail as result/resource limits,
not missing/corrupt/truncated. Counts/conversions/lookahead are checked for overflow;
concrete representable bounds and error priority need separate API precision review.
All original-only/target queries share cumulative existing session budgets, never
reset or split. No fixed internal query-count plan or SQL runtime deadline is promised.

Pure invalid input/options are pre-SQL input failures, not claims of known rollback;
caught input errors do not undo earlier caller writes. Actual malformed selected
rows/targets/allocator, ambiguity, missing write targets/receipts, projection mismatch,
association conflict, allocator exhaustion or incomplete-new-support guard require
confirmed active rollback before ContributionStorageError. Existing known SQL/busy/
resource/result failures retain actual outer outcome/error while mapping to the port
only when known uncommitted. Foreign/stale/terminal/protocol errors remain actual
SqliteWorkFailure. Unknown commit/cleanup stays SqliteWorkFailure(uncertain_outcome),
outranks all local reasons and is never relabelled known ContributionStorageError,
normal success or permission to replay. No automatic outcome resolution/reopening
or financial reconciliation is supplied. Direct SQL uniqueness prevents primitive
upserts; trusted arbitrary SQL is not sandboxed by this adapter.

## Literal future SQL acceptance examples

These are specification-derived future oracles, not authored tests/approval/runtime.
All receipt fixtures must be separately committed original records unless explicitly
exercising unsupported preconditions diagnostically; none may claim current SELECT
proves prior commitment.

| ID | Required independent observations |
| --- | --- |
| SC01 | Typed six literal IDs above, including first allocated0 and present optional0; raw typeofBLOB/length8, no signed/REAL path. Wrong7/9-byte/type and content-equivalent TEXT allocator reject |
| SC02 | NULL allocator/no rows ->0, then1; consistent literal signedMAX/MAX-1 seeds cross2^63/MAX once, exhaustion no wrap/reuse, unchanged snapshot on failure |
| SC03 | Real service first support creates one immutable anchor/conditions/observation; explicit confirmation links/promotes evidence only, preserving independent review/valuation/admission/application/reversal/settlement and original support context |
| SC04 | Confirmation-before-support stays unresolved without contribution; later matching support anchors its own committed original and links all matching pending observations atomically, including contribution0 |
| SC05 | Repeated receipt is duplicate, not another observation. Distinct confirmation receipts retain distinct proof/context audit; changed same-receipt observation throws existing invalid_argument, immutable history preserved |
| SC06 | Each verified four-tuple component and binary/NUL/FF/BOM branch remains exact; proof_ref changes provenance only. Raw payment/actor/money/times or no-key confirmation never imply linkage |
| SC07 | Find_receipt absent observation remains absent despite existing receipt; missing actual original/write target fails later. Supplied latest-attempt/conflict facts/arrival cannot replace original; correct original plus actual typed retained refs succeeds |
| SC08 | Full-state/default combinations, optionalNULL/presentempty/grouped money/proof/decision/support fields, exact long decimal and uint64zero survive reopen/owned results. No invented rate/policy authorization value appears |
| SC09 | Direct duplicate activity/original/observation insert is SQL uniqueness failure; same-target link no-op, retarget/mismatched key/missing row refuses. Corrupt ambiguous matches reject rather than choosing first |
| SC10 | Fail after observed +1 contribution/observation row, actual link NULL-to-ID, or actual state update: raw originals/observations/association/state/allocator snapshot unchanged after rollback; retry recomputes from durable data |
| SC11 | Adoption over an already active unit commits earlier valid staged work plus contribution before observe returns; abandonment/failed complete-support guard rolls back. It proves composition, not that a same-unit newly created receipt had previously committed |
| SC12 | Exact configured limits pass, one over/preflight priority refuses; complete unresolved read over cap never truncates and link/update have no read quota. Two individually fitting results exhaust cumulative budget only after external post-stage flags prove prior writes |
| SC13 | Selected malformed groups/types/enum/IDs/target and well-typed target/document limit map correctly; independent BEGIN IMMEDIATE inside catch proves synchronous rollback while wrapper alive, with exact errors/no normal payload/raw snapshot unchanged |
| SC14 | Foreign/stale/terminal/local-second-begin and repository/wrapper/result lifetimes preserve actual owner/capability/error rules; worker NotImplemented diagnostic must rethrow on owner without uncaught thread exception |
| SC15 | Real physical commit-ack loss leaves possible durable data but unknown/no observe result/failclosed; real cleanup-ack loss after proved staging outranks local reason. One body call/no auto-replay or fabricated rollback proof |

Root supplies the actual [migration3 physical proposal](sqlite-contributions-schema-v1.md)
with exact four SQL values/20-object projection/full literal digest, without
rewriting prefixes1/2. The different reviewer must accept that actual companion. Actual different contract review precedes minimal
API/explicit stubs, then separately reviewed tests/fixtures/harness, successful
compile/selected official Qt green setup and intended red before STORAGE-014.
The old21 simulations and completed receipt gates are preserved, not repeated.
No effects/jobs/application bundle, permission/evidence authority, semantic namespace
resolution, reconciliation, backup/update/recovery/power-loss or platform/provider
release gate is completed. All seven integrations and three rate providers remain.

## Concrete API precision for separate review

The new [sqlite_contributions.hpp](../../server/include/subathon/server/sqlite_contributions.hpp)
adds typed encode_contribution_id(ContributionId) -> QByteArray and
decode_contribution_id(QByteArray) -> ContributionId, pure
contribution_repository_manifest(), SqliteContributionLimits and the concrete
noncopyable/nonmovable SqliteContributionRepository over unchanged ports. The
manifest describes exact prefix1/2 plus the approved step3; it performs no SQL.
A private original-only decoder remains inside the new module, tested through
public primitives; no public receipt helper/current13 mutation is needed.

The typed codec accepts/returns every uint64 ContributionId including zero.
Decode rejects null/wrong-length buffers as invalid_codec. Canonical eight-byte
zero decodes to ContributionId{0}, never std::nullopt. SQL typeof checks are the
adapter's responsibility, not an invented QVariant conversion in this byte codec.
ReceiptId arguments remain nonzero independently. No input ContributionId value
is rejected as a sentinel, including link/update targets and optional association.

Options default reference_bytes4096/value_bytes262144/unresolved_per_lookup1024.
Byte bounds are positive qsizetype, at most that type's representable maximum.
For n=unresolved_per_lookup, reject n<1 as invalid_options before conversion. Let
U convert a nonnegative value to std::uintmax_t. The exact remaining preflight
predicate is all three strict comparisons:

- U(n) < U(std::numeric_limits<qsizetype>::max()).
- U(n) < U(std::numeric_limits<qint64>::max()).
- U(n) < U(std::vector<ContributionEvidenceRecord>{}.max_size()).

Otherwise reject invalid_options. These overflow-safe comparisons require the
lookahead count n+1, not only n, to fit qsizetype, signed64 SQL LIMIT and the exact
public result-vector type's max_size. Do not evaluate signed n+1 before those
checks. The named standard vector bound can be derived independently by tests;
there is no hidden quota, UUT calibration or requirement that memory for n+1 is
currently available. Configured bounds do not promise allocation success or
increase underlying writer budgets. Receipt actor/event/money and valuation money use value_bytes;
semantic decision actor_ref and identity/ref/proof/policy/decision/resolution use
reference_bytes. Existing retention checks receive the same reference/value
bounds, including selected document payloads, rather than hidden larger defaults.

Pure failures derive from std::invalid_argument as SqliteContributionInputFailure
with SqliteContributionInputError. They do no SQL/cleanup/state mutation if caught.
Future implemented primitives follow this exact pre-SQL priority:

| Entry point | Ordered checks and categories |
| --- | --- |
| decode_contribution_id | Null/length not8 -> invalid_codec |
| Repository begin | Options -> invalid_options; construction-owner thread; local single-use -> already_begun |
| find_receipt | ReceiptId0 -> invalid_receipt_id |
| find_activity / unresolved_activity | Required nonempty/bounded exact four-part key -> invalid_activity |
| create | Support ReceiptId0 -> invalid_receipt_id; full receipt identity/facts/arrival byte/required-ref shape -> invalid_receipt; optional activity key/origin -> invalid_activity; state enums/byte bounds -> invalid_state |
| append_observation | ReceiptId0 -> invalid_receipt_id; complete receipt shape -> invalid_receipt; kind/evidence/role-support-group shape -> invalid_observation; verified key/proof/origin -> invalid_activity; present support-condition enums/bounds -> invalid_state |
| link_observation | ReceiptId0 -> invalid_receipt_id; any ContributionId including0 remains valid |
| update_state | State enum/byte bounds -> invalid_state; any ContributionId remains valid |

Full receipt shape uses the accepted13 rules: nonempty/bounded four-part identity,
required nonempty cfg/context refs, bounded connection (empty allowed), exact
uint32/signed64 values and bounded optional source fields. No new event/time/version
zero/decimal syntax rule is added. Activity validation checks all four nonempty
components, source origin equality when a receipt is available, and nonempty proof
for a present VerifiedActivityLink. It does not prove the source/proof's authority.
Support requires support_conditions; confirmation requires no conditions and
confirmed evidence, as already required by the unchanged service. Present optional
money/decision structs have their typed members; validate enum vocabulary/bounds
without inventing nonempty policy/decision/actor/resolution or cross-dimension
semantic rules. Empty default/present strings remain exact BLOB values.

Pure primitive checks precede construction-thread/session/pending-state access.
With valid input, compare stored construction QThread identity before reading or
mutating local single-use/pending guards; a foreign call throws actual
SqliteWorkFailure(wrong_thread) without poisoning another owner. This identity
is not introspection of the supplied weak ticket's true owner/active phase. Actual
session operations enforce stale/terminal/real owner rules. Construct/use/destroy
repositories/wrappers on the authoritative owner; adopted true-owner/active state
and exclusive authority remain caller preconditions.

Repository values are inert. Context begin performs its single real context.begin;
a failed/busy actual attempt still consumes this repository. Explicit
adopt_active_contribution_session captures an inert Session by value/move and
transfers actual cleanup/commit authority only when begin successfully constructs
and returns its independent owning wrapper. The caller retains a cleanup ticket/
guard until transfer; moving one weak value cannot by itself prove exclusive
ownership. A repository yields at most one wrapper. A caught second port begin
throws local already_begun, leaves its first unit healthy and performs no fake SQL
or writer protocol poisoning. Callers must not double-adopt the same active unit
through other repository instances/copied tickets; no global ownership registry
or new writer capability is claimed.

Allocate the wrapper before context BEGIN or clean an already begun unit if
construction fails. Adoption allocation failure preserves caller authority and
local guard availability. A returned wrapper owns session/options/owner/pending
support IDs independently of repository lifetime; its destructor invokes only
existing noexcept cleanup. Before create writes allocator/new contribution,
reserve/register all potentially allocating pending bookkeeping. If allocation
fails after any adapter writes, establish cleanup or propagate actual uncertainty
rather than leave a catchable partially staged primitive. std::bad_alloc itself
is not a known ContributionStorageError or fake resource/outcome classification.
Existing owner finalization remains the backstop.

Own newly created contributions can be read speculatively by this wrapper before
their support observation exists. find_activity returns the new record; find_receipt
still returns absent until the observation is appended. Other/persisted contributions
must have a valid original support observation. Track own pending IDs explicitly;
never treat a missing persisted anchor as an allowed new row. A complete pending
anchor has the exact original ReceiptId, support kind with present conditions,
compatible optional verified identity, matching original receipt projection and
association to that exact ContributionId, including0. Its immutable support
conditions need not be equated to a separately updated current state. No promotion,
classification or authority is inferred by that structural check.

Commit first checks owner, then uses actual required session SQL to validate all
pending anchors; stale/terminal capability errors must win before local incomplete
claims. Missing/incompatible own-new anchor yields incomplete_contribution after
known active rollback. A malformed persisted anchor is invalid_stored_data.
A cleanup no-op on a stale/committed ticket alone cannot prove a unit uncommitted.
No pending anchor means commit directly delegates real session.commit. Trusted
callers must not terminate the unit behind the owning wrapper.

Before same-target link returns its no-op, validate the selected observation,
original/actual targets and the requested contribution/state/anchor, then association
compatibility. Existing malformed/dangling data cannot be masked by an equal ID.
NULL-to-ID uses the same checks; another existing target or incompatible key/no-key
relationship is association_conflict. append validates an optional linked target
(including own pending contribution) before insertion; it never skips validation
because ID0 is false. Direct duplicate inserts remain SQL uniqueness failures.
Unresolved lookup returns the complete selected ordered collection or result_limit;
link/update use targeted rows and do not materialize all pending observations or
apply unresolved_per_lookup as a write quota. Selected well-typed over-bound data
is result_limit; wrong type/enum/group/shape/association/ambiguity is corruption.

SqliteContributionStorageFailure derives from the unchanged ContributionStorageError
and carries SqliteContributionStorageReason only after a known uncommitted outcome:

| Cause | Exact reason |
| --- | --- |
| Confirmed busy BEGIN or known rollback after busy SQL/COMMIT | busy, preserving not_started/rolled_back as actually recorded |
| Known failed SQL/constraint or nonbusy BEGIN | sql_failure, preserving actual outer category |
| Existing sticky resource_limit / result_limit | Corresponding resource_limit / result_limit |
| No actual receipt original for create/append | missing_receipt |
| Valid selected original differs from supplied full projection | receipt_mismatch |
| Absent observation/contribution write target | missing_observation / missing_contribution |
| Incompatible key/no-key link or different already linked target | association_conflict |
| Selected malformed row/anchor/allocator/group/ID, ambiguity or dangling stored receipt/retained target | invalid_stored_data |
| Valid selected value/document/complete collection over configured bounds | result_limit |
| Already allocated MAX | allocator_exhausted |
| Missing/incompatible own pending support anchor at commit | incomplete_contribution |

Validate actual stored originals/targets before comparing a candidate projection;
corruption or selected-data limits cannot be disguised as receipt_mismatch. An
unobserved receipt lookup still returns absent; create/append perform actual
original validation. Retention's already-known invalid_stored_data/result_limit map
to those exact port reasons after its cleanup; a missing stored cfg/context is
invalid_stored_data, not an invented missing semantic-namespace error. No unused
missing-reference/permission/verification reason is needed.

Local failures establish active known rollback before the port exception. Pure
input/allocation/stub exceptions do not claim it. Underlying capability/protocol/
invalid_statement/other unmapped WorkFailure stays original; known mapped failures
preserve sticky outer error/outcome. Actual unknown commit/cleanup propagates
SqliteWorkFailure(uncertain_outcome), outranking every local reason and never deriving
from ContributionStorageError. Nothing auto-replays or fabricates a committed result.

The initial [source](../../server/src/sqlite_contributions.cpp) implements only
inert constructors and four immediate named SqliteContributionsNotImplemented
logic-error throws (typed encode/decode, manifest, repository begin). No pure
validation, lifetime enforcement, wrapper, codec/manifest, query/allocation/link/
state algorithm is implemented yet. Even invalid calls currently reach that marker;
this is an explicit baseline stub, not a claim that future validation passed or
adopted writes rolled back. Different actual API/stub/config precision review must
precede any new test/fixture authorization or production behavior.
