# SESSION-016 credential removal and exceptional reset

Tier A contract draft for #730 against protected aca04e43 and the #270
credential repository contract. The existing exact-scope and encrypted
record formats are the starting boundary. Synthetic fixtures only.

## Proposed logical boundary

A server-owned command carries the exact installation, provider,
connector instance, subject variant/ref and secret slot, a typed action
(remove or recovery reset), an authenticated intent identity and an
opaque expected record selection. The selection identifies the exact
stored state under a trusted owner. It carries no secret material or
record bytes across the command boundary. Invalid or over-bound scope is
refused under #270's bounds. No wildcard, fallback slot or default scope.

The principal is the signed-in application account of the current session.
Use the existing §10 effective-permission resolver for complete current
grants in the integrations/credentials family.
An applicable individual override for the exact connector resource takes
precedence over role grants. Denial or failed constraints on a covering
override prevent role fallback. Among covering role grants, explicit
deny wins over allow. Only a complete matching allowed grant qualifies.
Received grants delegated within the grantor's bounds participate normally.
Authority to delegate never confers authority to use. Remove and recovery
reset require their respective distinct granular grants.

Read current session and revocation state and authenticated time from
the authoritative session record inside the serialized writer turn. Read
the trusted execution clock there as well. Authentication is fresh only
when the checked age is in [0, 300000) ms. Exactly 300000 ms, unknown time
and future authentication require renewal. Client-supplied time cannot
qualify. Denial precedes selection and discloses no presence, record health
or key facts. Reset requires typed confirmation of exact scope and
expected selection.

## Exact selection issuance and application

The server offers a read-only prepare operation for one action and scope.
Apply the same current action grant and freshness checks as apply. A
successful selection contains an opaque reference to a server-held
selection, bound to the principal, session, action, scope and exact row.
The reply carries only action eligibility or a redacted refusal category.
Only an eligible selection can be confirmed or submitted. The handle
stays valid only within its issuing session and while the issuing
authentication is fresh, as checked again at execution. Process loss
invalidates unaccepted handles. A committed receipt is separately replayable
under refreshed current authority without the original in-memory handle.

Read SQL class and a sound byte-extent bound before payload materialization.
An over-bound or unbounded value refuses without fetching payload, even
when the class is wrong. Classify a wrong class as invalid_record for reset
only after exact bounded selection is possible. This reset-specific guard
does not change #270's ordinary read error precedence. Never issue a
selection for an over-bound row. For
admitted rows bind the exact stored bytes and shape under reviewed bounds.
The handle exposes neither a record digest nor any credential data.
On new work verify the held selection against the exact selected row
before authenticating or classifying it. A changed or missing selected
row makes the selection stale. No caller digest, metadata-only lookup
or scope hint proves selection. Deletion and accepted audit stage in the
same writer boundary.

Normal removal requires authentication of the selected record. Reset
allows only a positively matched invalid record of a known format,
failed authentication, or a well-formed record whose key ID is absent
under a successfully provisioned live key handle. The repository
classifies this known missing-ID case internally. A key provisioning or
loading failure prevents repository selection and cannot authorize reset.
Refuse healthy and absent rows, over-bound records, framed unknown
versions, crypto/runtime unavailability, and unsupported or unverified
selection. An over-bound payload stays unfetched. Unknown versions may
be valid in another release. Neither class can be removed through #730.
Use a bounded, version-independent envelope discriminator before decoding a
known version. A recognizable envelope carrying an unknown version refuses
as compatibility data, even where #270 load reports invalid_record. Only
malformed known-version data or a bounded wrong SQL class may qualify under
invalid_record. If the format cannot be determined safely, refuse reset.
A typed cause is redacted, with no key ID, path, ciphertext, nonce,
credential bytes or raw native error.

Audit only accepted committed removals and resets. Its authority reference
is an approved nonsecret grant, role or override identity and never a
session token, token digest or secret. Denied and refused work leaves no
durable audit in this boundary. Fixed-category diagnostics disclose no
protected values. The connector owner derives current local eligibility
from the committed receipt and the current store, deduplicates by
installation and intent identity and suppresses stale state. It owns
in-memory disposal and restart recovery. This command neither pushes a
disconnect signal nor revokes remotely. Provisioning remains separate.

## Writer certainty

The active caller-owned SqliteWorkSession owns the atomic state transition.
Staging never means committed success. Confirm success from a normal work
completion with acknowledged COMMIT. Known rollback preserves the current
record and any durable accepted audit record must not claim a removal.
Uncertain completion grants no automatic retry, no connector state change
and no substitute provisioning. A fresh authorized readback of retained
intent and current scope is required before any new effect. A replacement
committed in between must survive retry of an earlier remove/reset.

## Logical durable records and exact retry (730.3)

Add an installation-scoped accepted intent relation keyed by a stable
owner-issued intent ID. It retains the command kind, principal identity,
canonical scope and expected-selection binding, and the typed confirmation
binding for reset. Exact canonical intent bytes are compared before any
fresh record state is used. Selection verification material is private
writer data under the same retention and disclosure limits as the
credential boundary. Keep no plaintext, key ID, key path, raw ciphertext
or native detail in the intent or audit. The physical representation, bounds, retention and lifecycle of
private selection material require separate unbound SQL review under
DATA-01. Audit follows the authorized retention policy. During any supported replay
window the receipt and its audit closure remain verifiable together.
After expiry or authorized removal of both, an old intent may no longer
admit a new destructive effect. Receipt absence alone never reactivates
an expired identity. The physical expiry and non-reuse mechanism belongs
to the unbound SQL review.

One durable audit row references that exact intent. Record the nonsecret
principal, action, scoped identifiers, accepted authority reference,
trusted execution time and committed disposition. The audit row, intent
receipt and exact deletion are atomic. Refused or rolled-back commands
have no committed accepted receipt and no success audit. A committed
receipt without compatible audit closure is inconsistent stored data.
Uncertain work reconciles through authoritative scoped receipt readback
only after resolution of the writer outcome. Absence of the target is
never receipt evidence.

Before receipt lookup re-evaluate the requested exact-scope grant,
principal and freshness. Exact retry with the same principal, intent,
kind and selection binding returns the retained outcome without selecting
or deleting the current credential, inserting a second audit. A different canonical command under the same installation and intent ID,
including a different principal, conflicts. Return no other receipt,
scope or credential presence information.
If no receipt exists after authoritative resolution, take no automatic
action. An explicit resubmission may evaluate the original selection
only if still valid and exact. A reset may reuse its confirmation only
while it remains bound to that same valid selection. A later replacement
makes the earlier selection stale. An unavailable or contradictory receipt leaves the outcome
uncertain or refuses retained data respectively.

This relation has no binding, step, prefix, digest or manifest budget.
The slot-independent SQL stage reviews keys, checks and populated
preservation before binding waits on #609. Existing accounting audit
relations remain outside this scope.

## Independent synthetic examples

| Case | Supplied state | Expected |
| --- | --- | --- |
| Freshness boundary | Trusted age 299999 ms, 300000 ms, future or unknown | First qualifies current exact authority; the other three require renewal before protected lookup. |
| Covering override fails constraints | Covering individual override fails its condition while a role allows | Denied, with no role fallback or protected lookup. |
| Role disagreement | Covering role allow and explicit role deny | Denied, with no protected lookup. |
| Received delegation | In-scope delegated complete remove grant with current fresh session | Eligible for exact remove preparation. |
| Delegation alone | Actor can grant reset and has no effective reset use | Denied, even with valid confirmation. |
| Remove grant only | A reset request has a valid confirmation but no reset grant | Denied with no record or receipt disclosure. |
| Wrong reset confirmation | Current fresh reset grant, confirmation names B or a prior A selection | Refuse before record mutation. |
| Transient loading fault | Key handle unavailable, rejected or invalid | Refuse before repository selection. Preserve A and B. |
| Runtime authentication fault | Selected A cannot be classified because crypto is unavailable | Refuse reset and preserve A and B. |
| Over-bound stored row | Metadata proves A exceeds the selected payload bound | Resource refusal without fetching payload. No removal or reset. |
| Oversized wrong SQL class | A is a wrong-class value whose extent exceeds the payload bound | Resource refusal before fetching, no selection or deletion. |
| Unknown version | Recognizable envelope selects an unsupported version | Compatibility refusal and unchanged row. |
| Malformed known version | Bounded recognized version fails framing | Exact reset may qualify as invalid_record under current authority. |
| Exact removal | Healthy authenticated A and unrelated B; active fresh exact authority and expected A | Confirmed work removes A alone and records accepted removal. B remains byte-identical. |
| Ordinary removal on unreadable A | A selects an unknown key ID or a well-formed record fails authentication | Typed local refusal, no deletion, no provisioning, no diagnosis leak. |
| Invalid-record reset | Positively selected A has invalid SQL class or malformed known-format framing | Confirmed explicit reset removes only A and records reset. |
| Authentication-failure reset | Positively selected A fails authentication under its loaded key | Same exact reset result, B unchanged. |
| Missing-ID reset | Well-formed A references an ID absent from the successfully provisioned handle | Same exact reset result, B unchanged. |
| Normal removal on absence | An exact prepare selects no row with a ready handle | Redacted absence and no selection, receipt or audit. |
| Stale selection | Select A, then commit replacement A2 before apply | Refuse as stale and preserve A2 and B. |
| Denied action | Revoked or unauthorized intent for A, with a valid or malformed selector | No protected-record selection or durable mutation. |
| Ambiguous completion | Remove A and lose commit acknowledgement | No success or automatic destructive retry. Fresh authorized readback either finds a verified receipt or, once the writer resolves the work, proves no accepted receipt. Neither path deletes a subsequently created A2. |
| Exact committed replay | Fresh current authority on the original command after A2 is provisioned | Return the original receipt with no write and no duplicate consumer signal. |
| Committed replay after restart | Fresh current authority and exact old command, both receipt rows retained | Original receipt returned despite loss of the prepare handle, no repeat effect. |
| Unaccepted handle lost | Restart or issuing authentication expires before apply, with no receipt | Refuse old selection, require new preparation. |
| Explicit retry after rollback | Known rollback, same valid selection and unchanged A, fresh resubmission | No action until resubmission. Then apply once with the original bound confirmation if required. |
| Expired intent | Receipt and audit are past replay retention, A2 now exists | Old intent cannot delete A2 or admit new work. |
| Intent collision | Same installation and intent ID, different action, scope, principal, selection, or confirmation | Conflict with no other receipt or scope payload and zero writes. |
| Broken receipt closure | Intent row exists, expected audit is absent | Inconsistent stored data, no replay or repair. |
| Revoked retry | Same admitted intent but grant or session revoked before readback | Denied before receipt lookup, zero disclosure and writes. |
| Known rollback | Force rollback after staging deletion and accepted audit | Exact original A and B retained, no committed removal audit. |
| Healthy or absent target for reset | Selected healthy A, or a well-formed exact lookup shows no row | Exceptional reset refuses; absence proves no earlier removal. |

## Review anchors

Decisions 730.1–730.6 settle the granular access and freshness rules,
reset eligibility and separate durable audit/intent owner. The proof for
each success path uses synthetic data and an acknowledged database writer
result. No provider calls, migration binding or live credential inputs.
