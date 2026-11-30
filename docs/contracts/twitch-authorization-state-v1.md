# Twitch authorization state and flows, revision 1 draft

[TWITCH-001 #333](https://github.com/Kernol12/subathon-bot-ai/issues/333), Tier A, contract stage,
[draft PR #960](https://github.com/Kernol12/subathon-bot-ai/pull/960) (contract r6; split approved under 333.19).
This file defines the authorization state machine and flows. TWITCH-002, TWITCH-003 and TWITCH-004 depend on
its end-of-lease rules (§2). The PR body owns the public header, refusals, authorize URLs, the API-005
projection, the work budget, examples and gates. The persisted
bytes are in [twitch-authorization-records-v1.md](twitch-authorization-records-v1.md). Every Twitch fact is
*documented, not observed*. Facts D1–D5 are cited as in the PR body §0. Synthetic values only.

## 1. Validation classifier

The only admission rule for any access token, whether stored, exchanged, refreshed, from client credentials, or
for sign-in (D3 GET `/oauth2/validate`). The `expires_in` and `scope` fields of token responses are ignored.
Inputs are the response, the receipt UTC and an expectation:

- `client_id`: the application's (in setup, the submitted one).
- `user_id`: one of
  - *stored*: equal to the grant's;
  - *any*: a non-null String of 1–256 bytes (link, sign-in);
  - *null*: the app token, which also needs a null `login`.
- `scopes`: an exact set (sorted, unique, each 1–128 bytes, at most 64), or *ignored* for the app token (kind
  `02` stores none, none are requested, and D3 states none).

Evaluate in this order; the first failure decides:

1. **Status.** A `TransportFailure` is `unavailable{transport}`. HTTP 401 is `invalid` (D3). Any status other
   than 200 is `unavailable{status}`.
2. **Body.** A JSON object, then the fields in the order `client_id`, `user_id`, `login`, `scopes`, `expires_in`.
   - Each field needs its D3 type (String, String or null, String[], Int).
   - Each value must match the expectation. A user token's `login` must be 1–256 bytes, and a duplicate scope is
     a failure.
   - `expires_in` must be a JSON integer without fraction, exponent or sign, with 1 ≤ n ≤ 2147483647 (a local
     rule; D3 says "Int", in seconds).
   - The first failure is `mismatch{field}`.
3. **Clock.** An unknown receipt UTC is `unavailable{clock}`.
4. **Expiry.** Compute `expires_utc_ms = receipt_utc_ms + 1000·n` in checked unsigned 64-bit arithmetic; an
   overflow is `mismatch{expires_in}`.
5. **Otherwise `valid`.** The new expiry becomes the generation's *confirmed expiry*.

## 2. Owners, states and leasing

- **Owners and states.** The owners are the broadcaster, the bot and the app token (`TokenOwner` nullopt). The
  states are `absent`, `healthy`, `unverified`, `uncertain` and `reauthorization_required`. The app token never
  needs reauthorization; it renews.
- **Leasable.** An owner is leasable at generation g when all of these hold:
  1. its state is `healthy` or `unverified`;
  2. g is its current generation and g has not ended;
  3. the current UTC is known and earlier than g's confirmed expiry;
  4. for a grant, the requested scopes are ⊆ granted;
  5. for the app token, the application record is confirmed and its record's `client_id` equals the
     application's.
- **`lease_current(owner, g)`** is true exactly while g is leasable.
- **`ended(owner, g)`** fires on every exit from leasable and is final. Each owner keeps the highest ended
  generation for the life of the process. A record at or below it is never leasable after any reload or
  validation; it can at most be `uncertain`. Leasing resumes only at a newer generation from a confirmed refresh,
  renewal or link. For a grant, `maintain` then refreshes (§5); for the app token, it renews.
- **Expiry cutoff.** When the known current UTC reaches g's confirmed expiry, emit `ended(g)` and make the owner
  `uncertain`; it then refreshes or renews, except a rotation-unconfirmed grant (§3), which needs reauthorization.
  If the current UTC becomes unknown, the same happens: `ended(g)` and `uncertain`, with recovery once the clock
  is known.
- **Consumers.** TWITCH-002, TWITCH-003, TWITCH-004 and every app-token consumer must end each session using g on
  `ended` or on a false `lease_current` (D3 "end all sessions that use the token").
- **Waiting.** While an owner's flow is in flight, acquisitions for it wait. When the flow resolves they receive
  the new generation if one committed, otherwise g if g is still leasable, otherwise `grant_unavailable`.
- **`rejected`** (persisted reason `01`) means one of three things:
  - Twitch refused the token with a documented status (refresh 401 from any trigger);
  - a validation is `invalid` with no successful refresh;
  - a validation returned a 200 that does not match the stored grant.

  Operator text: "Twitch did not confirm this authorization".

## 3. Setup and application changes

- **Callback URL.** `guidance` echoes the configured `installation_callback_url` byte for byte. Without one,
  `submit_application`, `begin_authorization` and `begin_sign_in` refuse `callback_unconfigured`. D1 states no
  redirect-URL rules, so none are checked.
- **Production sign-in.** `guidance` reports `unavailable_until_live_check` with a visible reason. No sign-in link
  is offered, and local login stays available (l.339, 333.16).
- **Single flow.** A management flow runs only while no write is held (§6) and no other flow is in flight;
  otherwise it refuses `store_failed`.

**First setup.**
1. Request client credentials with the submitted pair (D2).
2. Validate the token, expecting the submitted `client_id`, null user and login.
3. Stage one writer unit: the application record (`01` validated) and the app-token record (generation 1),
   both guarded as missing.
4. Once confirmed: `validated`, and the app token is leasable.

Failure mapping, with nothing stored:

| Failure | Refusal |
| --- | --- |
| `TransportFailure` | `transport` |
| an undocumented status, or `invalid` | `provider_unclassified` |
| `mismatch{client_id}` | `client_mismatch` |
| any other `mismatch` | `provider_unclassified` |
| `unavailable{clock}` | `clock_unavailable` |

An unconfirmed unit is held (§6). Until it is reconciled, the application is `unverified`: no lease, and the
`begin_*` calls refuse `application_missing`.

**Same client ID, new secret** (333.6 as clarified by 333.20).
1. Validate the new pair as in setup.
2. Stage one unit: the application record and the renewed app token. The old app token ends on entry.
3. Once confirmed, validate each leasable grant at once:

| Result | Then |
| --- | --- |
| `valid` | unchanged |
| `mismatch` | `ended(g)`, `03`{rejected} at g + 1 |
| `invalid` (401) | `ended(g)`, then exactly one refresh under the new secret (§5; a first refresh, not a 333.5 retry). A confirmed, validated new pair → `healthy` g + 1. Any other result that reached Twitch → `03`{rejected} for 401, else `03`{refresh_uncertain}. `not_sent` reached no one and is retried |
| `unavailable` | unchanged and still leasable until the confirmed expiry (§2), but marked *rotation-unconfirmed* |

A later `valid` validation clears the mark; `invalid` follows the row above. At the expiry, a rotation-
unconfirmed grant becomes `03`{application_changed} at g + 1 (no refresh). After a rotation, the app token at
expiry makes a fresh client-credentials attempt; a failure means `unavailable` (§5). Nothing returns to
`healthy` without a confirmed Twitch response.

**Different client ID.**
1. Validate the new pair.
2. On entry, emit `ended` for each leasable grant and for the old app token; those owners are `uncertain`.
3. Stage one unit, guarded by the exact current bytes of all four slots:
   - the new application record;
   - the new app token at generation + 1;
   - each grant in `02` → `03`{application_changed} at g + 1.
4. Grants in `01` or `03`, and missing ones, are not written: absent stays absent.
5. Once confirmed, the new app token is leasable.

An unconfirmed unit is held (§6) with nothing leased. A later return to the old client ID revives nothing,
because the grants stay `03`. As a defence on load, a `02` grant or app token whose `client_id` differs from
the stored application's is treated as `03`{application_changed} or renewed.

## 4. Load and validation

At `start()` every loaded owner is `uncertain` (no lease) until it is classified.

| Stored | Rule |
| --- | --- |
| missing, or grant `01` | `absent` |
| grant `03` | `reauthorization_required` with its stored reason |
| grant `04` | `uncertain`; stage `03`{refresh_uncertain} at g + 1 (V11). Once confirmed, `reauthorization_required{refresh_uncertain}`; an unconfirmed rewrite follows §6 |
| grant `02` | validate. `valid` → `healthy`; `invalid` → refresh (401 trigger); `mismatch` → `03`{rejected} at g + 1; `unavailable` → stays `uncertain`, retried by `maintain` |
| app token | validate. `valid` → `healthy`; `invalid` or `mismatch` → renew; `unavailable` → stays `uncertain`, retried |

Validation runs at `start()`, hourly for each leasable owner (D3), and at once on `report_rejected(owner, g)`
for the current g (a stale g is ignored):

| Result | Hourly | After `report_rejected` (a consumer saw a 401) |
| --- | --- | --- |
| `valid` | `healthy` | unchanged |
| `invalid` | `ended(g)`, `uncertain`; grant refresh (401 trigger) or app renewal | the same |
| `mismatch` | `ended(g)`; grant: revoke best-effort and `03`{rejected} at g + 1; app token: renew | the same |
| `unavailable` | `unverified`; still leasable until the confirmed expiry (§2) | `ended(g)`, `uncertain`; grant refresh (401 trigger) or app renewal |

A confirmed expiry within 300000 ms starts a refresh (margin trigger) for a grant, or a renewal for the app
token.

## 5. Grant refresh and app-token renewal

1. **Marker.** Stage `04` at g, guarded by the exact current `02` bytes.
   - A known failure leaves everything unchanged; `maintain` retries.
   - An unknown outcome emits `ended(g)` and makes the role `uncertain`. The reload then shows `02`@g or `04`@g.
     Either way no request was sent, so the flow re-ensures the marker and continues.
2. **Send** the URL-encoded refresh token once (D4). The live marker's token is sent this one time; a `04` found
   on load is never sent (records file). Then:

| Result | Then |
| --- | --- |
| 200 with an access token and a refresh token, each 1–4096 bytes | validate the new access token (expecting the stored `user_id` and scopes). `valid` → stage `02` at g + 1, guarded by `04`@g; once confirmed, `healthy` g + 1 and `ended(g)` if g was still leasable. Any other result → discard the new tokens, `03`{refresh_uncertain} at g + 1, then revoke the new access token best-effort (§6 cleanup) |
| 401 (D4) | `03`{rejected} at g + 1 |
| `not_sent` | stage `02` at g, guarded by `04`@g (the marker is cleared, generation kept). If g has not ended (margin trigger, marker known), g stays leasable and waiters get g. Otherwise the role stays `uncertain`, waiters get `grant_unavailable`, and `maintain` retries for g + 1 |
| `outcome_unknown`, any other status (including HTTP 400, which D4 shows only as a body), or an incomplete 200 | `03`{refresh_uncertain} at g + 1 (333.5) |

- **No resend.** The refresh token of an attempt whose result is not `not_sent` is never sent again.
- **Next token.** The refresh token in a confirmed replacement record is the one to send next, even when its bytes
  equal the previous token (D4 says it "may change").
- **Margin waits.** During a margin refresh, g stays leasable unless it ended or expired.

**App-token renewal.** POST client credentials (D2), then validate the new token (app expectation). On `valid`,
stage kind `02` at g + 1, guarded by the exact current record (or its absence) and by the application record.
Once confirmed, the new token is leasable, with `ended(g)` for the previous one if it was still leasable. On any
failure, the previous token stays leasable until its confirmed expiry (§2); otherwise the app token is
`uncertain` and the application `unverified`. `maintain` retries; client credentials consumes no single-use
credential.

## 6. Writes, reconciliation and token cleanup

- **One unit.** A write is `GrantStore::stage(guards, writes)` in one writer unit. It loads every guarded slot and
  compares its exact stored plaintext with the guard (exact bytes or missing; a generation alone does not
  distinguish `02` from `04` at g). Only if all match does it `stage_put` every write. Any difference is
  `stale`, and nothing is written.
- **Guards** always cover the target slots.
  - A link or replace also guards the application record (its `client_id` binding) and the other role's record
    (the identity check, §7).
  - A renewal guards the application record.
- **Outcomes.**
  - Confirmed → the target states.
  - `stale` → drop the candidate and reload.
  - Known rollback → as "stored = guards" below.
  - Unknown (`store_failed` to the caller) → the affected owners are `uncertain` (with `ended(g)` if they were
    leasable). The unit is held, and the next turn reloads.
- **Reload of a held unit.**
  - **Every slot shows its write:** committed; apply the target states.
  - **Every slot shows its guard:** not committed.
    - A management unit re-checks `AuthorityPort` for its principal, and re-evaluates the application binding and
      the other role's identity check against the reloaded records. Then it re-stages with the same guards. If
      any check fails, it drops the unit.
    - A service unit (refresh result, `03`, the `04` rewrite, `application_changed`, app token) re-stages.
  - **Anything else:** superseded; drop the unit.
- **Dropping a unit** never lets an ended generation lease again (§2).
- **Restart.** Held units live in memory; a restart drops them, and the stored records then apply (§4).
- **Token cleanup.** A token obtained but not installed is revoked best-effort only once no stored record holds
  it:
  - a refusal before any staging;
  - or a reload proves its unit uncommitted and the unit is then dropped;
  - or the unit was superseded and the reloaded records do not contain it.

  Never while its unit's outcome is unknown.
- **Audit** is emitted only after a confirmed management unit (PR body §2).

## 7. Attempts and callbacks

- **Attempts** live in memory. There is at most one per role (a new `begin_authorization` supersedes it) and at
  most 32 sign-in attempts (a 33rd refuses `resource_limit`).
- **TTL** is 600000 ms elapsed (333.8); an unknown elapsed time expires the attempt.
- **State** is 32 random bytes, base64url, single-use.
- **Recorded data.** An attempt records its kind and the exact `redirect_uri` it sent. A grant attempt also
  records its `principal_ref`, operation, role and requested `ScopeSet`.
- **Binding.** Sign-in attempts are bound to the browser binding (login CSRF). Grant attempts are not, because
  the system browser opened from the desktop holds no application session (l.484). Remaining risk: a leaked
  authorize URL can link an attacker's account while the role is absent or under `replace_account`. The linked
  login is shown, and the identity checks apply.

Authorize URLs are defined in the PR body §3.

`complete_callback` runs in this order:
1. bounds;
2. parse (`code`, `scope`, `state`, `error`, `error_description`);
3. a missing `state` parameter, or one matching no pending attempt → `unknown_state`, nothing consumed, no exchange (D2);
4. consume the matched attempt (whatever follows);
5. TTL (`attempt_expired`);
6. sign-in binding (`binding_mismatch`);
7. `error` or a missing `code` → `authorization_not_completed` (uninterpreted; no authority call, no I/O);
8. branch by kind.

Every exchange sends the attempt's recorded `redirect_uri` (D2). Validation results map to refusals as follows:

| Result | Refusal |
| --- | --- |
| `invalid` | `provider_unclassified` |
| `unavailable{transport}` | `transport` |
| `unavailable{status}` | `provider_unclassified` |
| `unavailable{clock}` | `clock_unavailable` |
| `mismatch{client_id}` | `client_mismatch` |
| `mismatch{scopes}` | `scope_mismatch` |
| other `mismatch` | `provider_unclassified` |

- **Grant attempt.**
  1. `AuthorityPort` for the recorded principal, operation and role; no qualifying decision → `denied`, no
     exchange.
  2. Exchange, then validate, expecting the application's `client_id`, *any* `user_id` and the recorded `ScopeSet`.
  3. For `link`, an existing grant's `user_id` must be unchanged (`account_changed`).
  4. The `user_id` must differ from the other role's stored `user_id` in `02`, `03` or `04` (`bot_is_broadcaster`,
     l.381, 333.4).
  5. `AuthorityPort` again, then stage the unit (§6). The result is `healthy` g + 1 once confirmed, with the
     linked `login`.
- **Sign-in attempt.**
  1. No `AuthorityPort` call: sign-in is not a management operation, and ACCESS-004 decides what a verified
     identity may do.
  2. Exchange, then validate, expecting the application's `client_id`, *any* `user_id` and the empty scope set.
  3. Return `{user_id, login}`, then revoke best-effort. The identity is returned regardless, the revoke result is
     not reported, and nothing is staged.
  4. A response without an access token, including one with only an ID token, is `provider_unclassified` (333.14).

## 8. Disconnect

1. `AuthorityPort`; `denied` on failure.
2. If the record is `02`, hold its access token in memory. Emit `ended(g)`; the role is `uncertain`.
3. Stage `01` at g + 1, guarded by the current exact bytes. Absence is durable before any provider call.
4. Once confirmed: `absent`, audit, then revoke the held token (D5). Map 200 → `confirmed`, 400 → `token_invalid`,
   404 → `client_unknown`, otherwise `unconfirmed`; no held token → `not_attempted`.
5. The refresh-token effect is always `unconfirmed`: neither D3 nor D5 states one. The UI tells the streamer to
   remove the app's access on Twitch.

- **Unconfirmed unit.** No revoke is sent and `store_failed` is returned. The unit is held (§6) with authority
  re-checked.
  - If it later proves committed, the held token is revoked then, and the result is not reported.
  - If it is dropped, nothing is revoked, because the stored record still holds the token. The role stays
    `uncertain`, g has ended, and `maintain` refreshes for g + 1.
- **Stop after the commit, before the revoke.** After restart the role is `absent` and its tokens are erased at
  rest. This installation sent no revoke request; whether Twitch still accepts the token is unknown. D3 says a
  token "can" become invalid for reasons other than expiry.
