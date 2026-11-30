# Twitch authorization state and flows, revision 1 draft

[TWITCH-001 #333](https://github.com/Kernol12/subathon-bot-ai/issues/333), Tier A, contract stage,
[draft PR #960](https://github.com/Kernol12/subathon-bot-ai/pull/960) (contract r5).
This file defines the authorization state machine and flows. TWITCH-002, TWITCH-003 and TWITCH-004 depend on
its end-of-lease rules. The PR body owns the public header, refusals, examples and gates. The persisted bytes
are in [twitch-authorization-records-v1.md](twitch-authorization-records-v1.md).

Every Twitch fact is *documented, not observed*. Facts D1–D5 are cited as in the PR body §0. Synthetic values
only.

## 1. Validation classifier

The only admission rule for any access token, whether stored, exchanged, refreshed, from client credentials, or
for sign-in (D3 GET `/oauth2/validate`). The `expires_in` and `scope` fields of token responses are ignored.
Inputs are the response, the receipt UTC and an expectation:

- `client_id`: the application's (during setup, the submitted one).
- `user_id`: one of
  - *stored*: equal to the grant's;
  - *any*: a non-null string of 1–256 bytes (link, sign-in);
  - *null*: the app token, which also needs a null `login`.
- `scopes`: either an exact set (sorted, unique, each 1–128 bytes, at most 64), or *ignored* for the app token.
  Kind `02` stores no scopes, no scope is requested, and D3 states nothing about app-token scopes.

Results:

- **`valid`**: all of the following hold:
  - HTTP 200 with a JSON object body;
  - `client_id` (String) equals the expectation;
  - `user_id` and `login` (String or null) match it, and a user token's `login` is 1–256 bytes;
  - `scopes` (String[]), when compared, equals the set (a duplicate is a mismatch);
  - `expires_in` (D3 "Int") is a JSON integer without fraction, exponent or sign, with 1 ≤ n ≤ 2147483647;
  - the receipt UTC is known;
  - `expires_utc_ms = receipt_utc_ms + 1000·n` computes in checked unsigned 64-bit arithmetic.
- **`invalid`**: HTTP 401 (D3).
- **`mismatch`**: any other HTTP 200, including a wrong type, range, overflow or field value.
- **`unavailable`**: a `TransportFailure`, any other status, or an unknown receipt UTC (the expiry cannot be
  established).

## 2. Owners, states and leasing

- **Owners:** broadcaster, bot, and the app token (`TokenOwner` nullopt).
- **States:** `absent`, `healthy`, `unverified`, `uncertain` and `reauthorization_required`. The app token never
  enters `reauthorization_required`; it renews instead.
- **Leasable** means `healthy` or `unverified`, with generation g current and not ended. For a grant, the
  requested scopes must also be ⊆ granted.
- **`ended(owner, g)`** fires on every exit from leasable and is final: g is never leased again in this process.
  `lease_current(owner, g)` is true exactly while g is leasable.
- TWITCH-002, TWITCH-003, TWITCH-004 and every app-token consumer must end each session using g on either signal
  (D3 "end all sessions that use the token").
- **Waiting.** While an owner's refresh or renewal is in flight, acquisitions for it wait for the result (D4:
  refresh in one thread). They receive the new generation, g when it stays leasable, or `grant_unavailable`.
- **Rejected.** Persisted reason `rejected` means Twitch refused the token (a validate 401 followed by a refresh
  401) or a validation returned a 200 that does not match the stored grant. Operator text says "Twitch did not
  confirm this authorization", not "Twitch rejected it".

## 3. Load and periodic validation

At `start()` every loaded owner is `uncertain` (no lease) until it is classified.

| Stored | Rule |
| --- | --- |
| missing, or grant `01` | `absent` |
| grant `03` | `reauthorization_required` with its stored reason |
| grant `04` | `uncertain`; stage `03`{refresh_uncertain} at g + 1. Once confirmed, `reauthorization_required{refresh_uncertain}`; an unconfirmed rewrite follows §6 |
| grant `02` with `client_id` ≠ the application's | stage `03`{application_changed} at g + 1 |
| grant `02` | validate. `valid` → `healthy` (with the expiry within margin, refresh first); `invalid` → refresh (401 trigger); `mismatch` → `03`{rejected} at g + 1; `unavailable` → stays `uncertain`, retried by `maintain` |
| app token, `client_id` ≠ the application's | renew |
| app token | validate. `valid` → `healthy`; `invalid` or `mismatch` → renew; `unavailable` → stays `uncertain`, retried |

Hourly (D3), for each leasable owner:

| Result | Grant | App token |
| --- | --- | --- |
| `valid` | `healthy` | `healthy` |
| `invalid` | `ended(g)`, `uncertain`, refresh (401 trigger) | `ended(g)`, `uncertain`, renew |
| `mismatch` | `ended(g)`, `03`{rejected} at g + 1; the token is revoked best-effort | `ended(g)`, `uncertain`, renew |
| `unavailable`, an hour after the last `valid` | `unverified`, still leasable, no `ended` | the same |

`report_rejected(owner, g)` for the current g runs this validation at once; a stale g is ignored. An expiry
within 300000 ms starts a refresh (margin trigger) for a grant, or a renewal for the app token.

## 4. Grant refresh

1. **Marker.** Stage `04` at g, expecting the exact current `02` bytes.
   - A known failure leaves everything unchanged; `maintain` retries.
   - An unknown outcome makes the role `uncertain` (with `ended(g)`). The reload then shows `02`@g or `04`@g;
     either way no refresh request was sent, so the refresh proceeds once the marker is confirmed.
2. **Send** the URL-encoded refresh token (D4). Then:

| Result | Then |
| --- | --- |
| 200 with an access token and a refresh token, each 1–4096 bytes | validate the new access token (expecting the stored `user_id` and scopes). `valid` → hold `02` at g + 1 and stage it, expecting `04`@g; confirmed → `healthy` g + 1, `ended(g)` for a margin trigger. Any other result → revoke the new access token best-effort, then `03`{refresh_uncertain} at g + 1 |
| 401 (D4 "no longer valid") | `03`{rejected} at g + 1 |
| `not_sent` | stage `02` at g, expecting `04`@g (the marker is cleared, generation kept). Margin trigger: the role and g are unchanged and stay leasable. 401 trigger: stays `uncertain` (g already ended). `maintain` retries |
| `outcome_unknown`, any other status (including 400, which D4 shows only as a body), or an incomplete 200 | `03`{refresh_uncertain} at g + 1 (333.5) |

- During a margin refresh, g stays leasable until the refresh resolves, and waiting acquisitions get g + 1 or g.
  During a 401-trigger refresh, g is already ended, and waiting acquisitions get g + 1 or `grant_unavailable`.
- The refresh token sent next is the one in the committed current `02` record, even when its bytes equal the
  previous one (D4 says it "may change"). A refresh token whose attempt ended other than `not_sent` is never sent
  again. A loaded `04`'s tokens are never sent to any endpoint.

**App-token renewal.** POST client credentials (D2), then validate the new token (§1, app expectation). On
`valid`, stage kind `02` at g + 1, expecting the exact current record or its absence. Once confirmed, the new
token is `healthy` g + 1, with `ended(g)` for the previous one. Any failure keeps the previous token where it is
still leasable (a margin renewal); otherwise the app token is `uncertain` and the application `unverified`.
`maintain` retries. Client credentials consumes no single-use credential, so a later renewal may resend it.

## 5. Application changes

**Different client ID.**
1. Validate the new pair (client credentials, then §1).
2. For each role in `02`: `ended(g)`, `uncertain`, then stage `03`{application_changed} at g + 1.
3. Roles in `01`, `03` or `04`, and missing roles, are not written. Absent stays absent.
4. Only after every such write is confirmed, stage the application record, then the app-token record.

A stop between steps leaves the old application and `03` grants (fail-closed; the operator resubmits). A later
return to the old client ID does not revive a `03` grant; it needs reauthorization. As a defence on load, a
`02` grant whose `client_id` differs from the stored application's becomes `03`{application_changed}.

**Same client ID, new secret** (333.6). Validate the new pair, stage the application, renew the app token, then
validate each leasable grant at once:

| Result | Then |
| --- | --- |
| `valid` | unchanged |
| `invalid` | `ended(g)`, refresh with the new secret (§4) |
| `mismatch` | `ended(g)`, `03`{rejected} |
| `unavailable` | unchanged; the hourly rule applies |

**Unconfirmed application write.** The application is `unverified`, so `begin_authorization` refuses
`application_missing` and the app token is not leased. Grant refreshes keep using the stored secret until the
write is reconciled (§6).

## 6. Writes and reconciliation

- **One unit.** Every write is `GrantStore::stage(slot, expected, candidate)` in one writer unit: load, compare
  the exact stored plaintext with `expected` (exact bytes or missing; a generation alone does not distinguish
  `02` from `04` at g), then `stage_put(candidate)`. A difference is `stale`, and nothing is written.
- **Outcomes.** Confirmed → the target state. `stale` → drop the candidate and reload. Known rollback → as
  "stored = expected" below. Unknown → the owner is `uncertain` (`ended(g)` if it was leasable), the candidate is
  held, and the next turn reloads.
- **Reload of a held candidate:**
  - **stored = candidate:** committed, so apply the target state.
  - **stored = expected:** not committed. A management write (configure, link, replace, disconnect) re-checks
    `AuthorityPort` for its principal before re-staging; if no qualifying decision is returned, it drops the
    candidate, revokes a held unlinked token best-effort, and applies the load rules. A service write (refresh
    result, `03`, the `04` rewrite, `application_changed`, app token) re-stages.
  - **stored = anything else:** drop the candidate (revoking a held unlinked token best-effort) and apply the
    load rules.
- **Restart.** Held candidates live in memory; a restart drops them, and the stored record then applies.
- **Audit.** It is emitted only after a confirmed management write (PR body §2).

## 7. Attempts and callbacks

- **Attempts** live in memory. There is at most one per role (a new `begin_authorization` supersedes it) and at
  most 32 sign-in attempts (a 33rd refuses `resource_limit`).
- **TTL** is 600000 ms elapsed (333.8); an unknown elapsed time expires the attempt.
- **State** is 32 random bytes, base64url, single-use. An attempt records its kind, and for a grant also its
  `principal_ref`, operation, role and requested `ScopeSet`.
- **Binding.** Sign-in attempts are bound to the browser binding (login CSRF). Grant attempts are not, because
  the system browser opened from the desktop holds no application session (l.484). Remaining risk: a leaked
  authorize URL can link an attacker's account while the role is absent or under `replace_account`. The linked
  login is shown, and the symmetric checks apply.

`complete_callback` runs in this order:
1. bounds;
2. parse (`code`, `scope`, `state`, `error`, `error_description`);
3. state lookup (`unknown_state`; no exchange, D2);
4. TTL (`attempt_expired`);
5. sign-in binding (`binding_mismatch`);
6. consume the attempt;
7. `error` (`authorization_not_completed`; uninterpreted, no authority call, no I/O; `authorization_not_completed` also covers a missing `code`);
8. branch by kind.

- **Grant attempt.**
  - `AuthorityPort` for the recorded principal, operation and role; no qualifying decision → `denied`, no exchange.
  - Exchange with the secret, then validate, expecting the application's `client_id`, *any* `user_id` and the
    recorded `ScopeSet`.
  - Result mapping: `invalid` → `provider_unclassified`; `unavailable` → `transport` (or `provider_unclassified`
    for an undocumented status); `mismatch` → `client_mismatch`, `scope_mismatch` or `provider_unclassified` by
    the first failing field.
  - For `link`, an existing grant's `user_id` must be unchanged (`account_changed`).
  - The `user_id` must differ from the other role's stored `user_id` in `02`, `03` or `04` (`bot_is_broadcaster`,
    l.381, 333.4).
  - `AuthorityPort` again, then stage the management write. `healthy` g + 1 only once confirmed, and the result
    shows the linked `login`.
  - Any refusal after the exchange revokes the obtained token best-effort.
- **Sign-in attempt.** No `AuthorityPort` call: sign-in is not a management operation, and ACCESS-004 decides
  what a verified identity may do.
  - Exchange, then validate, expecting the application's `client_id`, *any* `user_id` and the empty scope set.
    Mapping as for grants.
  - Return `{user_id, login}`, revoke best-effort (the identity is returned regardless; the revoke result is not
    reported), stage nothing.
  - A response without an access token, including one with only an ID token, is `provider_unclassified` (333.14).

**Authorize URLs.**
- Grants carry exactly `client_id`, `force_verify=true`, `redirect_uri`, `response_type=code`, `scope` (space-delimited and URL-encoded; present and empty for a role without registered scopes) and `state` (D2; 333.3, 333.16).
- Sign-in carries exactly `client_id`, `redirect_uri`, `response_type=code`, an empty `scope=` and `state`; whether Twitch accepts the empty scope is unknown and is verified at G-3.
- Production sign-in is `unavailable_until_live_check`: `begin_sign_in` refuses `sign_in_unavailable` (333.16).

## 8. Disconnect

1. `AuthorityPort` (`denied` on failure).
2. If the record is `02`, hold its access token in memory; for a role holding a refreshed candidate, hold the
   candidate's new token. `ended(g)`; the role is `uncertain`.
3. Stage `01` at g + 1, expecting the current exact bytes. This makes absence durable before any provider call.
4. Once confirmed: `absent`, audit, then revoke the held token (D5). Map 200 → `confirmed`, 400 → `token_invalid`,
   404 → `client_unknown`, otherwise `unconfirmed`; no held token → `not_attempted`.
5. The refresh-token effect is always `unconfirmed` (D5 states none). The UI tells the streamer to remove the
   app's access on Twitch.

- **Unconfirmed absence write.** No revoke is sent, `store_failed` is returned, and §6 applies, with authority
  re-checked before each re-stage.
- **Stop after the commit, before the revoke.** The role is `absent` after restart and its tokens are erased. The
  access token stays valid at Twitch until it expires or the streamer removes the app's access; the refresh-token
  effect is unknown.
- A revoked access token is invalid (D3: "the token was revoked").

## 9. API-005 projection

- **`installation`:** `validated` → `validated`; `absent` → `missing`; `unverified` → `unknown`.
  `ApplicationState::validated` requires a confirmed application record and a leasable app token.
- **`account_consent`:** `healthy`/`unverified` → `granted` (a non-empty `missing` set does not change it);
  `absent`/`reauthorization_required` → `missing`; `uncertain` → `unknown`.
- **`connection` and `gap`:** `unknown` (TWITCH-005).
- **Features:** `application_registration` and `browser_link` → `supported`; `public_client_setup` → `unsupported`;
  all others are omitted.

## 10. Work budget

- **Deadline:** 10000 ms per HTTP request.
- **Requests per flow:**

  | Flow | At most |
  | --- | --- |
  | callback (exchange, validate, revoke) | 3 |
  | sign-in | 3 |
  | grant refresh (refresh, validate, revoke) | 3 |
  | app-token renewal | 2 |
  | configure (client credentials, validate) | 2 |
  | disconnect | 1 |
  | hourly or `report_rejected` validation | 1 |

- **Queued work.** Configure queues one revalidation item per leasable grant. `maintain` runs at most one flow per
  owner per turn, and repeated triggers for an owner coalesce into one pending item. Queued work is therefore
  bounded by the three owners.
