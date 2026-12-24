# Twitch authorization state and flows, revision 1 draft

[TWITCH-001 #333](https://github.com/Kernol12/subathon-bot-ai/issues/333) slice 1, Tier A, contract stage, [draft PR #960](https://github.com/Kernol12/subathon-bot-ai/pull/960)
(contract r11; decisions 333.19 split, 333.21 slice, 333.22 credentials, 333.23–333.28 writer and authority).

**Scope:** the state machine and flows for application setup, credential changes and the broadcaster and bot
grants; the app token and optional sign-in (#965) are in [twitch-authorization-app-token-sign-in-v1.md](twitch-authorization-app-token-sign-in-v1.md). **Consumers:** TWITCH-002, TWITCH-003
and TWITCH-004 depend on §2. **Related texts:** the PR body owns the public header, refusals and their mappings,
authorize URL, projection, budget, examples and gates; the persisted bytes are in
[twitch-authorization-records-v1.md](twitch-authorization-records-v1.md). **Evidence:** every Twitch fact is
*documented, not observed*; D1–D5 are cited as in the PR body §0.
**Clarifications and corrections** (C333-REG to C333-EMPTY, advisors 333.29–333.53): [twitch-authorization-clarifications-v1.md](twitch-authorization-clarifications-v1.md).
**Durable audit** (#963 corrections C1–C3, owner item DZ, §3): [twitch-management-audit-v1.md](twitch-management-audit-v1.md).

## 1. Validation classifier

The admission rule for a user access token, whether stored, exchanged or refreshed (D3 GET `/oauth2/validate`).
The `expires_in` and `scope` fields of token responses are ignored.

**Expectation:** `client_id` is the application's; `user_id` is either *stored* (equal to the grant's) or *any* (a
String of 1–256 bytes, for a link); `scopes` is an exact set (sorted, unique, each 1–128 bytes, at most 64).
Response fields not named in this contract are ignored and never mapped to a value.

**Evaluation**, in this order; the first failure decides:

1. **Status.** A `TransportFailure` is `unavailable{transport}`. HTTP 401 is `invalid` (D3). Any status other
   than 200 is `unavailable{status}`.
2. **Body.** A JSON object, then the fields `client_id`, `user_id`, `login`, `scopes` and `expires_in`, in that
   order.
   - Each needs its D3 type (String, String, String, String[], Int) and must match the expectation.
   - `login` is 1–256 bytes, and a duplicate scope fails.
   - `expires_in` is a JSON integer without fraction, exponent or sign, with 1 ≤ n ≤ 2147483647 (a local rule;
     D3: "Int", in seconds).
   - The first failure is `mismatch{field}`.
3. **Clock.** An unknown receipt UTC is `unavailable{clock}`.
4. **Expiry.** `expires_utc_ms = receipt_utc_ms + 1000·n`, computed in checked unsigned 64-bit arithmetic. An
   overflow is `mismatch{expires_in}`.
5. **Otherwise `valid`.** The computed value becomes the generation's *confirmed expiry*.

## 2. Grant states and leasing

- **States:** `absent`, `healthy`, `unverified`, `uncertain` and `reauthorization_required`.
- **Leasable at generation g** means all of:
  1. the state is `healthy` or `unverified`;
  2. g is current and not ended;
  3. the current UTC is known and earlier than g's confirmed expiry;
  4. the requested scopes are ⊆ granted;
  5. the store is available (§3).

  `lease_current(role, g)` is true exactly while that holds.
- **`ended(role, g)`** fires on every exit from leasable and is final. The highest ended generation is kept for the
  process lifetime; a record at or below it is never leasable after any reload or validation, and at most it is
  `uncertain`.
- **Recovery after `ended`.** Leasing resumes only at a newer generation from a confirmed refresh or link. The next
  step follows the stored postimage (§3 reconciliation): only an ended `02` whose refresh token this process has
  not sent (or proved `not_sent`) refreshes for g + 1.
- **Expiry cutoff.** When the known current UTC reaches the confirmed expiry, or the current UTC becomes unknown,
  emit `ended(g)`. The role becomes `uncertain`, and once the clock is known the recovery above applies.
- **Consumers** (TWITCH-002, TWITCH-003, TWITCH-004) end each session using g on `ended` or on a false
  `lease_current` (D3 "end all sessions that use the token").
- **Waiting.** While a role's flow is in flight, acquisitions wait. They then receive the new generation if one
  committed, otherwise g if g is still leasable, otherwise `grant_unavailable`.
- **`rejected`** (reason `01`) means a documented refresh 401, an `invalid` validation without a successful
  refresh, or a 200 validation that does not match the stored grant, outside §6's refresh-result row. Operator
  text: "Twitch did not confirm this authorization".

## 3. Store units, writer outcomes, authority, cleanup and audit

**Units.** A write is `GrantStore::stage(guards, writes, authority)`: one writer unit (#270 load/`stage_put`;
`writer-transactions-v1.md`) that runs in this order:
1. load every guarded slot and compare its exact plaintext with its guard (exact bytes, or missing);
2. for a management unit, run the authority check (below);
3. if a guard differs or the authority check fails, commit with no writes and return `stale` or `denied`;
4. otherwise `stage_put` every write and commit.

A clean committed unit's written slots hold its writes, and its guard-only slots still equal their guards, because
the unit is atomic. No readback is needed.

*Correction C2 (owner item DZ, #963 comment 7858987159).* Every management unit (setup, credential change, link or
replace, disconnect), for a session or a console caller, is staged through
`GrantStore::stage_management(guards, writes, ManagementContext)`, never through `stage`. The context is typed: the
unit's `UnitAuthority` or a `ConsoleUnit` (operation and role), and for a link the recorded `AuthorizationIntent`.
The unit runs the order above after C3's audit-head check; inside it the store derives the audit row's references (the in-unit decision, or the
console constants) and inserts the row after step 4's writes, before the commit
([twitch-management-audit-v1.md](twitch-management-audit-v1.md) §4). The `AuditPort` fact stays separate (C1). No
operation, outcome, permission or caller-supplied reference is added. `stage` keeps its contract for service units
and the component controls; the service has no other path to a management write.

**Loads.** `GrantStore::load(slots)` is a read-only unit. It returns the decoded records (a missing slot is
#270 `CredentialMissing` in a clean committed unit), `load_failed` (writer busy or rolled back), `writer_unavailable` (writer closed) or `writer_terminal`, mapped as below. A loaded
credential is released only after clean committed completion (#270 `finish_credential_load`). `load_failed` is
never read as a missing slot: the affected roles stay `uncertain`, and the load is retried by `maintain`.

**Session-bound authority** (l.348; `session-resolution-v1.md`):
- The host resolves each authenticated management request with `resolve_current_account_session`. It passes a
  `SessionBinding` built from that trusted resolution: installation reference, lookup digest, `session_ref` and
  the resolved `account_ref` (G-2).
- A grant attempt records the binding of its `begin_authorization`.
- In the unit, `resolve_current_account_session` resolves exactly that digest (with `require_fresh` for configure,
  l.347, l.353). Its `session_ref` and account must equal the binding's, and the §10 resolver must allow the
  operation and role for that account. Until #961 adds the permission keys, that resolver permits only the
  current enrolled owner over HTTP (`http-api-twitch-setup-v1.md`).
- Any failure is `denied`. Another active session of the same account never substitutes, even when that session is
  authorized.
- The thread pre-check (`AuthorityPort::current`, same binding) only avoids needless I/O.
- The binding is internal: it is never logged, returned or sent to Twitch.

**Console authority** (#977; advisor 977.4 points 1 and 4, owner decision DR Part 2 A). This is a second authority
kind beside the session path above, which is unchanged:
- A console caller holds a `ConsoleOperator` (`console_operator.hpp`, #1375). A console adapter mints one only for an
  invocation whose peer passed the IE C2 entitlement (`identity-enrollment-v1.md` §8: the peer's `SO_PEERCRED` uid
  equals the server's effective uid), checked once per invocation before any request byte is read. It ends with the
  invocation.
- `submit_application` and the broadcaster `begin_authorization` have overloads that take it in place of a
  `SessionBinding`. For them that entitlement is the authority: no `AuthorityPort` call, account, session or §10
  decision is involved, and a console caller is never `denied`. Fresh authentication (spec l.353) is a property of a
  session's sign-in, and a console caller holds no session. As for console issuance (guarded-enrollment-recovery G3,
  IE C2), the per-invocation entitlement is the console caller's authority in first setup and credential change (§4).
- A console unit is staged without a `UnitAuthority` while the caller holds its `ConsoleOperator` for the whole call.
  Its `committed` result carries no decision, as for every unit without authority (C333-STAGE).
- Its audit fact names the fixed nonsecret `principal_ref` `console-operator` and `decision_ref`
  `console-entitlement` (header `console_principal_ref` and `console_decision_ref`).
- Everything else, including the refusal precedence without its `denied` step, is the session overload's.

**Writer outcomes** (writer outcome matrix; 333.23 as clarified by 333.24 and refined by 333.26):

| Writer completion | Result | Effect |
| --- | --- | --- |
| committed / none, with the unit's logical result | `committed`, `stale` or `denied` (loads: the records) | as returned |
| not_started / writer_unavailable (queued behind fail-closed work; the unit never began) | `writer_unavailable` (loads: `writer_unavailable`), never `not_started` or `load_failed` (V333-40) | recoverable for the unit: nothing landed, no audit fact; the service enters store-unavailable until restart (333.24 as refined by 333.26) |
| not_started / busy, work_exception before BEGIN or missing_transaction (the unit never began) | `not_started` (loads: `load_failed`) | recoverable: nothing landed; the service stays admitted; retried later under the normal rules |
| rolled_back / a clean known rollback with no work exception (not_committed, uncommitted, a statement, constraint or budget error, or a commit error) | `rolled_back` (loads: `load_failed`) | recoverable: nothing landed |
| committed / work_exception; rolled_back / work_exception; any protocol-error completion; outcome_unknown; a `shutting_down` admission refusal (no completion) | `writer_terminal` | store-unavailable (WT09) |

Each writer completion has exactly one row (`rolled_back / work_exception` is terminal); the rows apply equally to write, read-only and no-write units.

**Management units** (setup, credential change, link, disconnect): `stale`, `denied`, `not_started` and
`rolled_back` refuse the request (`store_failed`, or `denied`) with nothing written. They are never held or
retried and release the single-flow admission at once; `stale` then reconciles the guarded slots (below); roles
that ended on entry stay ended.

*Correction C3 (owner item DZ, #963 comment 7858987159).* A management unit is refused before anything changes when
the store has no durable audit capability (a `GrantStore` that keeps the default `stage_management`, or a store
below the audit head) or when its context, its in-unit decision or its row is out of shape. Nothing is truncated and no client text
is stored. Each case maps through the matrix above as
[twitch-management-audit-v1.md](twitch-management-audit-v1.md) §5 states, refuses the request as above and leaves no
row and no fact.

**Service units** (a refresh result, a marker clear, `03` writes, the `04` rewrite):
- `not_started` or `rolled_back` → held in memory and re-staged with the same guards on each `maintain` turn while
  the store is available. The affected role is `uncertain`, with `ended(g)` if it was leasable.
- `stale` (first staging or re-stage) → drop the held candidate, reconcile, and release admission once nothing is
  held.

**Reconciliation by postimage.** After `stale`, reload the affected slots; a `load_failed` leaves the role
`uncertain` and retries. Then classify each actual postimage:

| Postimage | Result and next step |
| --- | --- |
| missing or `01` | `absent` |
| `03` | `reauthorization_required` with its stored reason |
| `04` | as a loaded `04`: never sent; stage V11's `03`{refresh_uncertain} at g + 1 |
| `02` above the ended watermark | validate as at `start()` (§5) |
| `02` at or below it | `uncertain`, never leased. If this process sent a refresh for that generation that did not end `not_sent` → `03`{refresh_uncertain} at g + 1; otherwise refresh for g + 1 |

A new token from the dropped candidate is cleaned up only under the rule below.

**Store-unavailable** follows any `writer_terminal` or `writer_unavailable` result (333.26; V333-40), applied before any retry or lease handling, whether from a stage or a load, and including at `start()`.
Every leasable role gets `ended(g)` and is `uncertain`; no further lease is granted. Callbacks and management calls refuse `store_failed`, and leases refuse
`grant_unavailable`. No provider request is sent. Held tokens are erased without a revoke, and attempts and held units are dropped. No loaded credential is released, and no audit fact is emitted for the unit.

Recovery is only by restarting the process (the host lifecycle). The restart re-derives state from storage under
§5: a COMMIT that landed is read back, never replayed or invented.

**Token cleanup.** A token obtained but not installed is revoked best-effort only after a clean `load` of both grant slots and the app-token slot shows
that no stored grant record holds byte-equal bytes (V333-23). The app-token slot's part (none for a slice-1 token; a byte-equal stored or held app token or an unreadable slot blocks a sign-in token's revoke) is app-token contract §2 "Slice-1 isolation" and §4. It is never revoked after `load_failed`, while store-unavailable, or when a grant slot
is `credential_unreadable`.

**Audit** (l.349; PR body §2): one `AuditFact` only after a management unit returns a clean `committed`. There is
none for `stale`, `denied`, `not_started`, `rolled_back`, `writer_unavailable` or `writer_terminal` (333.23), or for refused work.

*Correction C1 (owner item DZ, #963 comment 7858987159).* The paragraph above governs the emitted `AuditPort` fact,
which stays clean-only. The durable audit row is written by the management unit itself, in the same transaction as
its credential writes (C2): a COMMIT that landed holds both, also when the service sees `writer_terminal` and emits no
fact; a rollback holds neither. The service never inserts a second row, never replays one and never reads the relation.
"No audit" in this contract and in the PR body's examples means no emitted fact; the
stored row follows the landed COMMIT.

## 4. Setup and credential changes (333.22)

- **Callback URL.** `guidance` echoes the configured `installation_callback_url` byte for byte. Without one,
  `submit_application` and `begin_authorization` refuse `callback_unconfigured`. D1 states no redirect-URL rules,
  so none are checked. `submit_application` checks the callback before the probe (C333P2A-2).
- **Single-flow admission.** A management flow refuses `store_failed` before any I/O while another flow is in flight, while a
  service unit is held, or while store-unavailable; its `AuthorityPort` pre-check comes first (`denied` before `store_failed`; PR §4; C333-5). Callbacks are admitted by §7 steps 3 and 5.
- **Console caller** (#977). In first setup and credential change below, a console caller's authority is the
  entitlement of §3 "Console authority" in place of fresh authentication, and it has no pre-check. Its callback URL
  is the server file's `providers.twitch.installation_callback_url` (#1417), passed in the context by composition.

**Probe.** Every submission first runs one probe of the submitted pair (spec l.486):
1. **Client credentials** with the submitted pair (D2). A 200 must have a JSON object body with `access_token` a
   String of 1–4096 bytes; other fields are ignored. A missing, empty, mistyped or oversized token, or a non-object
   body, → `provider_unclassified` with no validate request.
2. **Validate that token** in §1's order. `client_id` must equal the submitted one. Each of `user_id` and
   `login` may independently be absent or JSON null. Any other value fails. `scopes` must be present and
   either JSON null or a String[] (each element a String), with no element bound, duplicate or content check.
   A repeated named field fails (C333-DUP). The `expires_in` and clock rules still apply.
   This expectation applies only to the setup probe (#1545) and leaves user-token validation (§1) unchanged.
   The reply form without either identity field has been reported but we have not observed it ourselves.
3. **Discard the token.** It is erased, never stored or leased, and not revoked. Keeping an app token is #965.

**Probe failures** write nothing and refuse as mapped in PR body §4 (probe mapping).

**First setup.** One unit guards the application slot as missing and writes the application record (`01`), with
authority checked using fresh authentication. Once `committed`: `validated`, and audit.

**Credential change** (333.22, replacing 333.6 and 333.20). This covers a new client ID, or a new secret for the
same client ID.
1. After the probe and before the write, emit `ended(g)` for each leasable grant; those roles are `uncertain`.
2. One unit, guarded by the application slot and both grant slots at their exact bytes, writes:
   - the new application record;
   - every grant in `02`, `03` or `04` → `03`{application_changed} at g + 1 (a `04`'s tokens are erased unsent).

   Missing and `01` grants are not written, so absent stays absent. Authority uses fresh authentication. A queued
   V11 rewrite of that `04` then fails its guard (`stale`) and reconciles to the stored `03` (§3).
3. No grant is validated, and no refresh or other Twitch call is made for the grants. Both need reauthorization.

A submission whose bytes equal the stored pair is not a change: after the probe it writes nothing and audits
nothing. As a defence on load, a grant whose `client_id` differs from the stored application's is treated as
`03`{application_changed}.

## 5. Load and validation

At `start()`:
- a load that returns `writer_unavailable` or `writer_terminal` means store-unavailable (§3);
- a `load_failed` leaves every role `uncertain` and is retried, and is never read as a missing slot;
- otherwise every loaded grant is `uncertain` (no lease) until it is classified.

| Stored | Rule |
| --- | --- |
| missing or `01` | `absent` |
| `03` | `reauthorization_required` with its reason |
| `04` | `uncertain`; stage `03`{refresh_uncertain} at g + 1 (V11, queued as a follow-up: C333-V11Q). Once committed, `reauthorization_required{refresh_uncertain}` |
| `02` | validate. `valid` → `healthy`; `invalid` → refresh (401 trigger); `mismatch` → `03`{rejected} at g + 1; `unavailable` → stays `uncertain`, retried by `maintain` |

Validation also runs hourly for each leasable grant (D3), and at once on `report_rejected(role, g)`. A report
counts only when g is the current, leasable generation of a stored `02` with no unit held for that role. Every
other report is ignored: a stale g, a loaded `04`, a pending `04` rewrite or a held unit.

| Result | Hourly | After `report_rejected` (a consumer saw a 401) |
| --- | --- | --- |
| `valid` | `healthy` | unchanged |
| `invalid` | `ended(g)`, `uncertain`, refresh (401 trigger) | the same |
| `mismatch` | `ended(g)`, `03`{rejected} at g + 1, then revoke the old token (cleanup rule) | the same |
| `unavailable` | `unverified`; leasable until the confirmed expiry | `ended(g)`, `uncertain`, refresh (401 trigger) |

- A confirmed expiry within 300000 ms starts a margin refresh.
- Every follow-up (a refresh after `invalid`, a `03` write) is a separate queued flow for that role. Repeated
  triggers coalesce into one pending item, and `maintain` runs at most one flow per role per turn.

## 6. Grant refresh

Every refresh in this revision is an ordinary refresh; 333.22 removed the rotation refresh.

1. **Marker.** Stage `04` at g, guarded by the exact current `02` bytes.
   - `not_started` or `rolled_back` write nothing: g is unchanged and stays leasable, and `maintain` retries.
   - `stale` → reconcile (§3).
   - `writer_unavailable` or `writer_terminal` → §3. On disk the slot is then `02`@g if the marker did not commit
     (validated normally after a restart) or `04`@g if it did (never sent, V11).
2. **Send** the URL-encoded refresh token once (D4), only after the marker committed. A `04` found on load is never
   sent (records file).

| Result | Then |
| --- | --- |
| 200 with an access token and a refresh token, each 1–4096 bytes | validate the new access token (stored `user_id` and scopes). `valid` → stage `02` at g + 1, guarded by `04`@g; once committed, `healthy` g + 1 and `ended(g)` if g was leasable. If that result unit is `not_started` or `rolled_back`, it is held (§3): the role is `uncertain` and `ended(g)` fires, because the old refresh token may be consumed. Any other validation result → `03`{refresh_uncertain} at g + 1, then cleanup of the new token |
| 401 (D4) | `03`{rejected} at g + 1 |
| `not_sent` (proof of no send) | clear the marker: stage `02` at g, guarded by `04`@g. If g has not ended and the clear commits, g stays leasable and waiters get g. Otherwise the role stays `uncertain` and waiters get `grant_unavailable`. The next refresh may send the same token, but only after the clear commits |
| `outcome_unknown`, any other status (including HTTP 400, which D4 shows only as a body), or a 200 without both tokens | `03`{refresh_uncertain} at g + 1 (333.5) |

- **No resend.** The refresh token of an attempt whose result is not `not_sent` is never sent again.
- **Next token.** The token in a confirmed replacement record is sent next, even with bytes identical to the
  previous one (D4 "may change").
- **After a terminal refresh-flow unit**, the restart classifies the landed postimage by §5: `04`@g → V11 →
  `refresh_uncertain`; `02`@g + 1 (result) or `02`@g (marker never landed, or a `not_sent` clear landed) → validated; `03`@g + 1 (a refused or uncertain refresh) → `reauthorization_required` with its stored reason, no refresh or validation.

## 7. Attempts and callbacks

**Attempts** live in memory, at most one per role (a new `begin_authorization` supersedes the old one), with a TTL
of 600000 ms elapsed (333.8; an unknown elapsed time expires the attempt). State is 32 random bytes, base64url,
single-use. Each attempt records the `SessionBinding`, operation, role, `AuthorizationIntent`, the requested
`ScopeSet`, the exact `redirect_uri` it sent, and the application's `client_id` at begin. Grant attempts are not
bound to a browser, because the desktop's system browser holds no application session (l.484). Remaining risk: a
leaked authorize URL can link an attacker's account while the role is absent or under `replace_account`; the
linked login is shown, and the identity and session checks apply.

**Console-begun attempts** (#977; owner decision DR Parts 1 A and 2 A). An attempt begun through the console overload
records the console authority (§3) in place of a `SessionBinding`, and it supersedes or is superseded like any other
attempt of its role. The one-argument `complete_callback` is unchanged and decides from the attempt's recorded
authority: at step 10 a recorded console authority passes without an `AuthorityPort` call, and at step 16 the unit is
staged without a `UnitAuthority` and audited as in §3 "Console authority". An attempt with a recorded binding keeps
steps 10 and 16 as written. The callback carries no caller authority of its own, so the TTL, the single-use state and
the remaining risk above bound a console-begun attempt as they bound any other.

**Completion with a caller** (#1657; decision 1573.1 point 10). The overload of `complete_callback` with a
`SessionBinding` completes only an attempt whose recorded binding is exactly the caller's. It differs from the
one-argument form in step 4 alone.

**`complete_callback` order:**
1. bounds;
2. parse (`code`, `scope`, `state`, `error`, `error_description`);
3. store-unavailable → `store_failed` for every callback, whatever its state (attempts were already dropped); no
   exchange and no write;
4. a missing `state`, or one matching no pending attempt → `unknown_state`: nothing consumed, no exchange (D2). With a
   caller, an attempt of another session or of the console is `unknown_state` too, before step 5;
5. busy admission: while another flow is in flight or a service unit is held → `store_failed`. The attempt is not
   consumed and stays usable until its TTL; no exchange request and no write;
6. consume the attempt;
7. TTL (`attempt_expired`);
8. `error` or a missing `code` → `authorization_not_completed` (uninterpreted, no I/O);
9. the application's current `client_id` must equal the recorded one, else `stale_application` (no exchange);
10. `AuthorityPort::current` pre-check with the recorded binding, else `denied` (no exchange);
11. exchange with the recorded `redirect_uri` (D2);
12. admit the pair: a 200 must carry an access token and a refresh token, each 1–4096 bytes, else
    `provider_unclassified` (non-200 statuses map as below). An access token from an incomplete pair is cleaned up;
13. validate (*any* `user_id`, the recorded `ScopeSet`);
14. for the recorded intent `link`, an existing grant's `user_id` must be unchanged (`account_changed`);
15. the `user_id` must differ from the other role's stored `user_id` in `02`, `03` or `04` (`bot_is_broadcaster`,
    l.381, 333.4);
16. stage one management unit:
    - guards: the target slot, the other role's slot and the application slot, each at the exact bytes read in
      steps 9 and 15;
    - write: `02` at g + 1;
    - authority resolved from the recorded binding (§3);
17. once committed: `healthy` g + 1 with the linked `login`, and audit.

**Validation and exchange results** refuse as mapped in PR body §4 (callback mapping).

**Unit results after the exchange:**
- `stale`, `not_started` and `rolled_back` refuse `store_failed`, and `denied` refuses `denied`. All four clean up
  the new token under the rule in §3; `stale` also reconciles. A revocation seen at step 10 means zero exchange; one
  first seen by the unit means zero credential writes and cleanup of the exchanged token (333.25).
- `writer_unavailable` and `writer_terminal` refuse `store_failed`, emit no audit and send no revoke. A restart reads back whatever
  committed.

## 8. Disconnect

1. The `AuthorityPort` pre-check, then admission (`denied` before `store_failed`; C333-5).
2. If the record is `02`, hold its access token in memory. Emit `ended(g)`; the role is `uncertain`.
3. Stage `01` at g + 1, guarded by the exact bytes, with authority resolved from the request's binding. Absence is
   durable before any provider call.
4. Once committed: `absent`, audit, then revoke the held token (D5). Map 200 → `confirmed`, 400 → `token_invalid`,
   404 → `client_unknown`, otherwise `unconfirmed`; no held token → `not_attempted`.
5. The refresh-token effect is always `unconfirmed`: neither D3 nor D5 states one. The UI tells the streamer to
   remove the app's access on Twitch.

- **`denied`, `not_started` or `rolled_back`.** Nothing is written and nothing revoked, and g stays ended. The
  unchanged `02` refreshes for g + 1, under the §3 reconciliation rule for an ended `02`.
- **`stale`.** Nothing is revoked, and the slot is reconciled by its actual postimage (§3).
- **`writer_unavailable` or `writer_terminal`.** No revoke and no audit. After a restart the role is `absent` if the unit committed,
  otherwise as loaded.
- **Stop after the commit, before the revoke.** This installation sent no revoke request; whether Twitch still
  accepts the token is unknown. D3 says a token "can" become invalid.
