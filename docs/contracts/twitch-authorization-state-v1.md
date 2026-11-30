# Twitch authorization state and flows, revision 1 draft

[TWITCH-001 #333](https://github.com/Kernol12/subathon-bot-ai/issues/333) slice 1, Tier A, contract stage,
[draft PR #960](https://github.com/Kernol12/subathon-bot-ai/pull/960) (contract r8; split under 333.19, slice
under 333.21, credential changes under 333.22).

- **Scope.** The state machine and flows for application setup and credential changes, and for the broadcaster and
  bot grants.
- **Not here.** The app-token lifecycle and optional sign-in are #965 (TWITCH-001b).
- **Consumers.** TWITCH-002, TWITCH-003 and TWITCH-004 depend on §2.
- **Related texts.** The PR body owns the public header, refusals and their mappings, authorize URL, projection,
  budget, examples and gates. The persisted bytes are in [twitch-authorization-records-v1.md](twitch-authorization-records-v1.md).
- **Evidence.** Every Twitch fact is *documented, not observed*. D1–D5 are cited as in the PR body §0.

## 1. Validation classifier

The admission rule for a user access token, whether stored, exchanged or refreshed (D3 GET `/oauth2/validate`).
The `expires_in` and `scope` fields of token responses are ignored.

**Expectation:**
- `client_id`: the application's.
- `user_id`: either *stored* (equal to the grant's) or *any* (a String of 1–256 bytes, for a link).
- `scopes`: an exact set (sorted, unique, each 1–128 bytes, at most 64).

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
- **Recovery after `ended`.** Leasing resumes only at a newer generation from a confirmed refresh or link. If the
  stored record is an unchanged `02`, `maintain` refreshes for g + 1 (§6). Any other record follows the load
  rules of §5 and does not refresh.
- **Expiry cutoff.** When the known current UTC reaches the confirmed expiry, or the current UTC becomes unknown,
  emit `ended(g)`. The role becomes `uncertain`, and once the clock is known the recovery above applies.
- **Consumers** (TWITCH-002, TWITCH-003, TWITCH-004) end each session using g on `ended` or on a false
  `lease_current` (D3 "end all sessions that use the token").
- **Waiting.** While a role's flow is in flight, acquisitions wait. They then receive the new generation if one
  committed, otherwise g if g is still leasable, otherwise `grant_unavailable`.
- **`rejected`** (reason `01`) means one of three things:
  - a documented refresh 401;
  - an `invalid` validation without a successful refresh;
  - a 200 validation that does not match the stored grant.

  Operator text: "Twitch did not confirm this authorization".

## 3. Store units, writer outcomes, authority, cleanup and audit

**Units.** A write is `GrantStore::stage(guards, writes, authority)`: one writer unit (#270 load/`stage_put`;
`writer-transactions-v1.md`) that runs in this order:
1. load every guarded slot and compare its exact plaintext with its guard (exact bytes, or missing);
2. for a management unit, run the authority check (below);
3. if a guard differs or the authority check fails, commit with no writes and return `stale` or `denied`;
4. otherwise `stage_put` every write and commit.

A committed unit's written slots hold its writes, and its guard-only slots still equal their guards, because the
unit is atomic. No readback is needed. `GrantStore::load(slots)` is a read-only unit and maps its outcomes the
same way.

**Session-bound authority** (l.348; `session-resolution-v1.md`). Every management request carries the initiating
session's `SessionBinding`: the installation reference and the session lookup digest from the authenticated
request, plus its `session_ref`. A grant attempt records the binding of `begin_authorization`. In the unit:
1. `resolve_current_account_session` resolves exactly that session, with `require_fresh` for configure (l.347,
   l.353);
2. its `session_ref` and account must equal the recorded ones;
3. the §10 resolver must allow the operation and role for that account.

Any failure is `denied`. Another active session of the same account never substitutes. The thread pre-check
(`AuthorityPort::current`, same binding) only avoids needless I/O. The binding is internal: it is never logged,
returned or sent to Twitch.

**Mapping of the shipped writer outcomes** to `StageResult`:

| Writer outcome / work error | `StageResult` | Effect |
| --- | --- | --- |
| committed / none | the unit's logical result: `committed`, `stale` or `denied` | as returned |
| committed / work_exception (after a confirmed COMMIT) | `committed` | the writes are durable; no replay |
| not_started / busy, work_exception or missing_transaction | `not_started` | nothing ran; the writer is healthy |
| rolled_back / any | `rolled_back` | nothing became durable; the writer is healthy |
| not_started / writer_unavailable (queued behind terminal work) | `writer_unavailable` | store-unavailable; the unit never ran |
| outcome_unknown / uncertain_outcome | `writer_terminal` | store-unavailable; the unit's effect is unknown |

**Management units** (setup, credential change, link, disconnect):
- `stale`, `denied`, `not_started` and `rolled_back` refuse the request (`store_failed`, or `denied`) with nothing
  written. They are never held or retried, and they release the single-flow admission at once.
- Roles that ended on entry stay ended, and recovery follows §2.

**Service units** (a refresh result, a marker clear, `03` writes, the `04` rewrite):
- `not_started` or `rolled_back` → held in memory, then re-staged with the same guards on each `maintain` turn while
  the store is available. The affected role is `uncertain`, with `ended(g)` if it was leasable.
- `stale` (first staging or re-stage) → drop the held candidate. Reload the role's slot and apply §5 to it, without
  re-leasing an ended generation. The new token is cleaned up only under the rule below. Admission is released
  once nothing is held.

**Store-unavailable** follows `writer_unavailable`, `writer_terminal`, or either one at `start()` or any load (the
writer outcome matrix and WT09):
- every leasable role gets `ended(g)` and is `uncertain`;
- management and callback calls refuse `store_failed`, and leases refuse `grant_unavailable`;
- no provider request is sent, held tokens are erased without a revoke, and attempts and held units are dropped.

Recovery is only by restarting the process (the host lifecycle), after which §5 applies to whatever committed.

**Token cleanup.** A token obtained but not installed is revoked best-effort only after a fresh `load` returns
`committed` and shows that no stored grant record holds it. It is never revoked while store-unavailable, or when a
slot is `credential_unreadable`.

**Audit** (l.349; PR body §2):
- `AuditFact{commit: confirmed}` after a management unit returns `committed`;
- `AuditFact{commit: unknown}` after a management unit returns `writer_terminal`;
- nothing for `stale`, `denied`, `not_started`, `rolled_back` or `writer_unavailable` (that unit never ran), or for
  refused work.

## 4. Setup and credential changes (333.22)

- **Callback URL.** `guidance` echoes the configured `installation_callback_url` byte for byte. Without one,
  `submit_application` and `begin_authorization` refuse `callback_unconfigured`. D1 states no redirect-URL rules,
  so none are checked.
- **Single-flow admission.** A management flow refuses `store_failed` before any I/O while another flow is in
  flight, while a service unit is held, or while store-unavailable. Callbacks are admitted the same way (§7).

**Probe.** Every submission first runs one probe of the submitted pair (spec l.486):
1. **Client credentials** with the submitted pair (D2). A 200 must have a JSON object body with `access_token` a
   String of 1–4096 bytes; other fields are ignored. A missing, empty, mistyped or oversized token, or a non-object
   body, → `provider_unclassified` with no validate request.
2. **Validate that token** with §1's order and the setup expectation:
   - `client_id` equals the submitted one;
   - `user_id` and `login` are null;
   - `scopes` must be present and of type String[] (each element a String). Element bounds, duplicates and
     contents are not checked;
   - `expires_in` and the clock rules apply.
3. **Discard the token.** It is erased, never stored or leased, and not revoked. Keeping an app token is #965.

**Probe failures** write nothing and refuse as mapped in PR body §4 (probe mapping).

**First setup.** One unit guards the application slot as missing and writes the application record (`01`), with
authority checked using fresh authentication. Once `committed`: `validated`, and audit.

**Credential change** (333.22, replacing 333.6 and 333.20). This covers a new client ID, or a new secret for the
same client ID.
1. After the probe, emit `ended(g)` for each leasable grant; those roles are `uncertain`.
2. One unit, guarded by the application slot and both grant slots at their exact bytes, writes:
   - the new application record;
   - every grant in `02` or `03` → `03`{application_changed} at g + 1.

   Missing and `01` grants are not written, so absent stays absent. Authority is checked with fresh
   authentication.
3. No grant is validated, and no refresh or other Twitch call is made for the grants. Both need reauthorization.

A submission whose bytes equal the stored pair is not a change: after the probe it writes nothing and audits
nothing. As a defence on load, a grant whose `client_id` differs from the stored application's is treated as
`03`{application_changed}.

## 5. Load and validation

At `start()`:
- a load that returns `writer_unavailable` or `writer_terminal` means store-unavailable (§3);
- otherwise every loaded grant is `uncertain` (no lease) until it is classified.

| Stored | Rule |
| --- | --- |
| missing or `01` | `absent` |
| `03` | `reauthorization_required` with its reason |
| `04` | `uncertain`; stage `03`{refresh_uncertain} at g + 1 (V11). Once committed, `reauthorization_required{refresh_uncertain}` |
| `02` | validate. `valid` → `healthy`; `invalid` → refresh (401 trigger); `mismatch` → `03`{rejected} at g + 1; `unavailable` → stays `uncertain`, retried by `maintain` |

Validation also runs hourly for each leasable grant (D3), and at once on `report_rejected(role, g)` for the
current g (a stale g is ignored):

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
   - `stale` → reload and apply §5.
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
- **Physical state after a fault in the result unit.** `writer_terminal` leaves `04`@g (refresh_uncertain at the
  next start) or `02`@g + 1 (validated freshly at the next start). Both are fail-closed.

## 7. Attempts and callbacks

**Attempts.**
- They live in memory, at most one per role; a new `begin_authorization` supersedes the old one.
- TTL is 600000 ms elapsed (333.8); an unknown elapsed time expires the attempt.
- State is 32 random bytes, base64url, single-use.
- Each attempt records the `SessionBinding`, operation, role, `AuthorizationIntent`, the requested `ScopeSet`, the
  exact `redirect_uri` it sent, and the application's `client_id` at begin.
- Grant attempts are not bound to a browser, because the desktop's system browser holds no application session
  (l.484). Remaining risk: a leaked authorize URL can link an attacker's account while the role is absent or under
  `replace_account`. The linked login is shown, and the identity and session checks apply.

**`complete_callback` order:**
1. bounds;
2. parse (`code`, `scope`, `state`, `error`, `error_description`);
3. a missing `state`, or one matching no pending attempt → `unknown_state`: nothing consumed, no exchange (D2);
4. admission: while another flow is in flight, a service unit is held, or store-unavailable → `store_failed`. The
   attempt is not consumed and stays usable until its TTL; no exchange request and no write;
5. consume the attempt;
6. TTL (`attempt_expired`);
7. `error` or a missing `code` → `authorization_not_completed` (uninterpreted, no I/O);
8. the application's current `client_id` must equal the recorded one, else `stale_application` (no exchange);
9. `AuthorityPort::current` pre-check with the recorded binding, else `denied` (no exchange);
10. exchange with the recorded `redirect_uri` (D2);
11. admit the pair: a 200 must carry an access token and a refresh token, each 1–4096 bytes, else
    `provider_unclassified` (non-200 statuses map as below). An access token from an incomplete pair is cleaned up;
12. validate (*any* `user_id`, the recorded `ScopeSet`);
13. for the recorded intent `link`, an existing grant's `user_id` must be unchanged (`account_changed`);
14. the `user_id` must differ from the other role's stored `user_id` in `02`, `03` or `04` (`bot_is_broadcaster`,
    l.381, 333.4);
15. stage one management unit:
    - guards: the target slot, the other role's slot and the application slot, each at the exact bytes read in
      steps 8 and 14;
    - write: `02` at g + 1;
    - authority resolved from the recorded binding (§3);
16. once committed: `healthy` g + 1 with the linked `login`, and audit.

**Validation and exchange results** refuse as mapped in PR body §4 (callback mapping).

**Unit results after the exchange:**
- `stale`, `not_started` and `rolled_back` refuse `store_failed`; `denied` refuses `denied`. All four clean up the
  new token.
- `writer_unavailable` refuses `store_failed` with no audit and no revoke.
- `writer_terminal` refuses `store_failed`, emits an `unknown` audit and sends no revoke.

## 8. Disconnect

1. Admission and the `AuthorityPort` pre-check (`store_failed` or `denied`).
2. If the record is `02`, hold its access token in memory. Emit `ended(g)`; the role is `uncertain`.
3. Stage `01` at g + 1, guarded by the exact bytes, with authority resolved from the request's binding. Absence is
   durable before any provider call.
4. Once committed: `absent`, audit, then revoke the held token (D5). Map 200 → `confirmed`, 400 → `token_invalid`,
   404 → `client_unknown`, otherwise `unconfirmed`; no held token → `not_attempted`.
5. The refresh-token effect is always `unconfirmed`: neither D3 nor D5 states one. The UI tells the streamer to
   remove the app's access on Twitch.

- **`stale`, `denied`, `not_started` or `rolled_back`.** Nothing is written and nothing revoked, and g stays ended.
  An unchanged `02` refreshes for g + 1. Under `stale`, the slot is reloaded and §5 applies.
- **`writer_unavailable` or `writer_terminal`.** No revoke is sent; only `writer_terminal` emits an `unknown`
  audit. After a restart the role is `absent` if the unit committed, otherwise as loaded.
- **Stop after the commit, before the revoke.** This installation sent no revoke request; whether Twitch still
  accepts the token is unknown. D3 says a token "can" become invalid.
