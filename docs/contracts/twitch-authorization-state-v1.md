# Twitch authorization state and flows, revision 1 draft

[TWITCH-001 #333](https://github.com/Kernol12/subathon-bot-ai/issues/333) slice 1, Tier A, contract stage,
[draft PR #960](https://github.com/Kernol12/subathon-bot-ai/pull/960) (contract r7; split under 333.19, slice
under 333.21).

- **Scope.** The state machine and flows for application setup and secret handling, and for the broadcaster and
  bot grants. The app-token lifecycle and optional sign-in are #965 (TWITCH-001b) and are not defined here.
- **Consumers.** TWITCH-002, TWITCH-003 and TWITCH-004 depend on §2.
- **Related texts.** The PR body owns the public header, refusals, authorize URL, projection, budget, examples and
  gates. The persisted bytes are in [twitch-authorization-records-v1.md](twitch-authorization-records-v1.md).
- **Evidence.** Every Twitch fact is *documented, not observed*. D1–D5 are cited as in the PR body §0.

## 1. Validation classifier

The only admission rule for a user access token, whether stored, exchanged or refreshed (D3 GET
`/oauth2/validate`). The `expires_in` and `scope` fields of token responses are ignored.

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

- **States:** `absent`, `healthy`, `unverified`, `uncertain` and `reauthorization_required`. A
  *rotation-unconfirmed* grant (record `05`, §4) is `healthy` or `unverified` with that mark.
- **Leasable at generation g** means all of:
  1. the state is `healthy` or `unverified`;
  2. g is current and not ended;
  3. the current UTC is known and earlier than g's confirmed expiry;
  4. the requested scopes are ⊆ granted;
  5. the store is available (§3).

  `lease_current(role, g)` is true exactly while that holds.
- **`ended(role, g)`** fires on every exit from leasable. It is final: the highest ended generation is kept for the
  process lifetime, and a record at or below it is never leasable after any reload or validation; at most it is
  `uncertain`. Leasing resumes only at a newer generation from a confirmed refresh or link. `maintain` then
  refreshes (§6) unless the grant is rotation-unconfirmed (§4).
- **Expiry cutoff.** When the known current UTC reaches the confirmed expiry, or the current UTC becomes unknown,
  emit `ended(g)`. The role becomes `uncertain`, and `maintain` refreshes once the clock is known. A
  rotation-unconfirmed grant instead becomes `03`{application_changed} (§4).
- **Consumers** (TWITCH-002, TWITCH-003, TWITCH-004) end each session using g on `ended` or on a false
  `lease_current` (D3 "end all sessions that use the token").
- **Waiting.** While a role's flow is in flight, acquisitions wait. They then receive the new generation if one
  committed, otherwise g if g is still leasable, otherwise `grant_unavailable`.
- **`rejected`** (reason `01`) means one of three things:
  - a documented refresh 401;
  - an `invalid` validation without a successful refresh;
  - a 200 validation that does not match the stored grant.

  Operator text: "Twitch did not confirm this authorization".

## 3. Store units, authority, cleanup and audit

**Store units.**
- A write is `GrantStore::stage(guards, writes, authority)`, run in one writer unit (#270 load/`stage_put`;
  `writer-transactions-v1.md`). In order:
  1. Load every guarded slot and compare its exact plaintext with its guard (exact bytes or missing). Any
     difference → `stale`.
  2. For a management unit, `authority` evaluates the decision for the unit's principal, operation and role, and
     fresh authentication where required, against the permission and session facts read in the same unit. A
     non-qualifying decision → `denied`.
  3. `stage_put` every write.
- Results are `committed`, `stale`, `denied`, `rolled_back` (a known rollback) or `writer_terminal`.
- On `committed`, every written slot holds its write and every guard-only slot still equals its guard, because the
  unit is atomic. No readback is needed before publication.
- A `GrantStore` that cannot establish an outcome must report `writer_terminal`. There is no "unknown with a
  healthy writer" result, and a fake must not model one.
- A management unit that ends `stale`, `denied` or `rolled_back` refuses the request (`store_failed`, or `denied`)
  and writes nothing. It is never held or retried.
- The authorization-thread `AuthorityPort` check before any provider I/O avoids needless exchanges; the in-unit
  check is the binding one (l.348).

**`writer_terminal`** closes the writer for this process (`writer-transactions-v1.md`, outcome matrix and WT09):
- the service becomes *store-unavailable*;
- every leasable role gets `ended(g)` and is `uncertain`;
- every management and callback call refuses `store_failed`, and every lease refuses `grant_unavailable`;
- no further provider request (refresh, validation or revoke) is sent;
- held tokens are erased without a revoke;
- in-memory attempts are dropped.

Recovery is only by restarting the process (the host lifecycle), after which §5 applies to whatever committed.

**Service units** (a refresh result, a marker clear, `03` writes, the `04` rewrite, the `05` → `02` clear) that end
`rolled_back` are held in memory and re-staged with the same guards on each `maintain` turn while the store is
available. A held unit's affected role is `uncertain`, with `ended(g)` if it was leasable. A restart drops held
units.

**Token cleanup.** A token obtained but not installed is revoked best-effort only after a fresh load in a healthy
writer shows that no stored grant record holds it. It is never revoked while store-unavailable, or when a slot
cannot be read (`credential_unreadable`).

**Audit** (l.349; PR body §2):
- one `AuditFact{commit: confirmed}` after a `committed` management unit;
- one `AuditFact{commit: unknown}` when a management unit ends `writer_terminal`;
- nothing for `denied`, `stale` or `rolled_back`, or for refused work.

## 4. Setup and secret handling

- **Callback URL.** `guidance` echoes the configured `installation_callback_url` byte for byte. Without one,
  `submit_application` and `begin_authorization` refuse `callback_unconfigured`. D1 states no redirect-URL rules,
  so none are checked.
- **Single flow.** A management flow refuses `store_failed` while another flow is in flight, while a service unit
  is held, or while store-unavailable.
- **Configuration check.** Every submission validates the pair once:
  1. client credentials with the submitted pair (D2);
  2. validate the obtained app token, expecting the submitted `client_id` and a null `user_id` and `login`
     (otherwise as §1, scopes not compared);
  3. discard the app token: it is erased, never stored or leased, and not revoked.

  Spec l.486 needs only this check. Keeping an app token is #965.
- **Check failures**, with nothing written:

  | Failure | Refusal |
  | --- | --- |
  | `TransportFailure` | `transport` |
  | an undocumented status, or `invalid` | `provider_unclassified` |
  | `mismatch{client_id}` | `client_mismatch` |
  | any other `mismatch` | `provider_unclassified` |
  | unknown receipt UTC | `clock_unavailable` |

**First setup.** One unit: guard the application slot as missing, write the application record (`01`), and check
authority with fresh authentication. Once `committed`: `validated`, and audit.

**Same client ID, new secret** (333.6 as clarified by 333.20).
1. One unit guarding the application and both grant slots by their exact bytes. It writes the application record
   and rewrites each `02` grant as `05` (rotation-unconfirmed) at the same g, with tokens unchanged.
2. Once committed, validate each `05` grant at once:

| Result | Then |
| --- | --- |
| `valid` | clear `05` → `02` at g (service unit); still leasable; the mark clears once committed |
| `mismatch` | `ended(g)`, `03`{rejected} at g + 1 |
| `invalid` (401) | `ended(g)`, then exactly one refresh under the new secret (§6 rotation row) |
| `unavailable` | unchanged; leasable until the confirmed expiry |

While a grant is `05`:
- only scheduled and `report_rejected` validations run, with the same table, and no margin refresh;
- reaching the confirmed expiry (stored `expires_utc_ms`), or losing the current UTC, gives `ended(g)` and
  `03`{application_changed} at g + 1;
- nothing returns it to `healthy` without a `valid` Twitch response.

Because `05` is persisted, a stop between the rotation commit and the validations is recovered at load (§5).

**Different client ID.**
1. On entry, emit `ended(g)` for each leasable grant; it is `uncertain`.
2. One unit guards the application and both grant slots by their exact bytes. It writes the new application record
   and turns each `02` or `05` grant into `03`{application_changed} at g + 1. Grants in `01` or `03`, and missing
   ones, are not written: absent stays absent.
3. Authority is checked in the unit with fresh authentication.

A later return to the old client ID revives nothing. As a defence on load, a grant whose `client_id` differs from
the stored application's is treated as `03`{application_changed}.

## 5. Load and validation

At `start()` every loaded grant is `uncertain` (no lease) until it is classified.

| Stored | Rule |
| --- | --- |
| missing or `01` | `absent` |
| `03` | `reauthorization_required` with its reason |
| `04` | `uncertain`; stage `03`{refresh_uncertain} at g + 1 (V11). Once committed, `reauthorization_required{refresh_uncertain}` |
| `02` | validate. `valid` → `healthy`; `invalid` → refresh (401 trigger); `mismatch` → `03`{rejected} at g + 1; `unavailable` → stays `uncertain`, retried by `maintain` |
| `05` | validate with the §4 table: `valid` → clear to `02`, then `healthy`; `invalid` → the one rotation refresh; `mismatch` → `rejected`; `unavailable` → stays `uncertain` (not leased) and is retried; when the known UTC reaches the stored expiry, or that expiry is 0 or the clock is unknown, `03`{application_changed} at g + 1 |

Validation runs at `start()`, hourly for each leasable grant (D3), and at once on `report_rejected(role, g)` for
the current g (a stale g is ignored). For a `02` grant:

| Result | Hourly | After `report_rejected` (a consumer saw a 401) |
| --- | --- | --- |
| `valid` | `healthy` | unchanged |
| `invalid` | `ended(g)`, `uncertain`, refresh (401 trigger) | the same |
| `mismatch` | `ended(g)`, `03`{rejected} at g + 1, then revoke the old token best-effort (§3 cleanup) | the same |
| `unavailable` | `unverified`; leasable until the confirmed expiry | `ended(g)`, `uncertain`, refresh (401 trigger) |

- A confirmed expiry within 300000 ms starts a margin refresh for a `02` grant.
- Every follow-up (a refresh after `invalid`, a `03` write) is a separate queued flow for that role. Repeated
  triggers coalesce into one pending item, and `maintain` runs at most one flow per role per turn.

## 6. Grant refresh

1. **Marker.** Stage `04` at g, guarded by the exact current `02` (or `05`) bytes. A known rollback writes
   nothing: g is unchanged and stays leasable, and `maintain` retries. `writer_terminal` follows §3.
2. **Send** the URL-encoded refresh token once (D4). A `04` found on load is never sent (records file). This
   process's own marker is sent at most once, and only after its commit.

| Result | Then |
| --- | --- |
| 200 with an access token and a refresh token, each 1–4096 bytes | validate the new access token (stored `user_id` and scopes). `valid` → stage `02` at g + 1, guarded by `04`@g; once committed, `healthy` g + 1 and `ended(g)` if g was leasable. A `rolled_back` result write is held (§3): the role is `uncertain` and `ended(g)` fires, because the old refresh token may be consumed. Any other validation result → `03`{refresh_uncertain} at g + 1, then §3 cleanup of the new token |
| 401 (D4) | `03`{rejected} at g + 1 |
| `not_sent` (proof of no send) | clear the marker: stage `02` (or `05`) at g, guarded by `04`@g. If g has not ended and the clear commits, g stays leasable and waiters get g. Otherwise the role stays `uncertain` and waiters get `grant_unavailable`. The next refresh is retried only after the clear commits |
| `outcome_unknown`, any other status (including HTTP 400, which D4 shows only as a body), or a 200 without both tokens | `03`{refresh_uncertain} at g + 1 (333.5) |
| **rotation refresh** (`05` after a 401, 333.20) | as above, except that `not_sent` is not retried: it gives `03`{application_changed} at g + 1 |

- **No resend.** The refresh token of an attempt whose result is not `not_sent` is never sent again.
- **Next token.** The token in a confirmed replacement record is sent next, even with bytes identical to the
  previous one (D4 "may change").

## 7. Attempts and callbacks

**Attempts.**
- They live in memory, at most one per role; a new `begin_authorization` supersedes the old one.
- TTL is 600000 ms elapsed (333.8); an unknown elapsed time expires the attempt.
- State is 32 random bytes, base64url, single-use.
- Each attempt records `principal_ref`, operation, role, `AuthorizationIntent`, the requested `ScopeSet`, the exact
  `redirect_uri` it sent, and the application's `client_id` at begin.
- Grant attempts are not bound to a browser, because the desktop's system browser holds no application session
  (l.484). Remaining risk: a leaked authorize URL can link an attacker's account while the role is absent or under
  `replace_account`. The linked login is shown, and the identity checks apply.

**`complete_callback` order:**
1. bounds;
2. parse (`code`, `scope`, `state`, `error`, `error_description`);
3. a missing `state`, or one matching no pending attempt → `unknown_state`, nothing consumed, no exchange (D2);
4. consume the attempt;
5. TTL (`attempt_expired`);
6. `error` or a missing `code` → `authorization_not_completed` (uninterpreted, no I/O);
7. the application's current `client_id` must equal the recorded one, else `stale_application` (no exchange);
8. `AuthorityPort` pre-check, else `denied` (no exchange);
9. exchange with the recorded `redirect_uri` (D2);
10. admit the pair: a 200 must carry an access token and a refresh token, each 1–4096 bytes, else
    `provider_unclassified` (a non-200 or a `TransportFailure` maps as in the table below). An access token from an
    incomplete pair is cleaned up (§3);
11. validate (*any* `user_id`, the recorded `ScopeSet`);
12. for the recorded intent `link`, an existing grant's `user_id` must be unchanged (`account_changed`);
13. the `user_id` must differ from the other role's stored `user_id` in `02`, `03`, `04` or `05`
    (`bot_is_broadcaster`, l.381, 333.4);
14. stage one management unit:
    - guards: the target slot, the other role's slot and the application slot, each by its exact bytes as read in
      steps 7 and 13;
    - write: `02` at g + 1;
    - authority checked in the unit;
15. once committed: `healthy` g + 1 with the linked `login`, and audit.

**Validation mapping:**

| Result | Refusal |
| --- | --- |
| `invalid` | `provider_unclassified` |
| `unavailable{transport}` | `transport` |
| `unavailable{status}` | `provider_unclassified` |
| `unavailable{clock}` | `clock_unavailable` |
| `mismatch{client_id}` | `client_mismatch` |
| `mismatch{scopes}` | `scope_mismatch` |
| other `mismatch` | `provider_unclassified` |

**After the exchange**, unit results map as follows:
- `stale` and `rolled_back` refuse `store_failed`; `denied` refuses `denied`. All three run §3 cleanup of the new
  token.
- `writer_terminal` refuses `store_failed`, emits an `unknown` audit and sends no revoke.

## 8. Disconnect

1. `AuthorityPort` pre-check (`denied`).
2. If the record is `02` or `05`, hold its access token in memory. Emit `ended(g)`; the role is `uncertain`.
3. Stage `01` at g + 1, guarded by the exact bytes, with authority checked in the unit. Absence is durable before
   any provider call.
4. Once committed: `absent`, audit, then revoke the held token (D5). Map 200 → `confirmed`, 400 → `token_invalid`,
   404 → `client_unknown`, otherwise `unconfirmed`; no held token → `not_attempted`.
5. The refresh-token effect is always `unconfirmed`: neither D3 nor D5 states one. The UI tells the streamer to
   remove the app's access on Twitch.

- **`denied`, `stale` or `rolled_back`.** Nothing is written and nothing revoked. The stored grant remains, g has
  ended, and `maintain` refreshes for g + 1.
- **`writer_terminal`.** No revoke is sent, and the audit records `unknown`. After a restart the role is `absent`
  if the unit committed, otherwise as loaded.
- **Stop after the commit, before the revoke.** This installation sent no revoke request; whether Twitch still
  accepts the token is unknown. D3 says a token "can" become invalid.
