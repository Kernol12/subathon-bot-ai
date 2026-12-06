# Twitch app token and optional sign-in, revision 1 draft

[TWITCH-001b #965](https://github.com/Kernol12/subathon-bot-ai/issues/965) (slice 2 of #333), Tier A, contract
stage (draft r1; carried findings V333-23, V333-24 and the slice-2 part of V333-16; decisions 333.16, 333.21,
333.22, 965.1 and 965.2).

**Scope:** the app-token lifecycle and optional Twitch sign-in. **Base:** the
[state contract](twitch-authorization-state-v1.md) (cited as "state §n") applies unchanged unless a rule here
names it; the [records contract](twitch-authorization-records-v1.md) owns the kind `02` bytes. **Evidence:** every
Twitch fact is *documented, not observed* (D1–D5 as in PR #960 §0). Synthetic values only.

**Slice 1 is unchanged** (965.2 C4). In every state without an app-token consumer and without a stored app token,
slice-1 results (requests, revokes, writes, reports and audit) are exactly those of the state contract. The app
token never refuses, delays or adds a guard to a slice-1 flow; the state §4 units are unchanged.

## 1. App-token classifier (V333-24)

A D3 GET `/oauth2/validate` of an app token runs state §1's order (status, body, clock, expiry) with this
expectation, which is the setup probe's (state §4 Probe step 2) with the stored application's `client_id`:

| Field | Checked | Never checked |
| --- | --- | --- |
| `client_id` | a String equal to the stored application's | — |
| `user_id`, `login` | each present and JSON `null` (D3: null for app tokens) | — |
| `scopes` | present, a JSON array, every element a String | element count, element length, duplicates, values |
| `expires_in` | state §1 (integer, 1 ≤ n ≤ 2147483647) and the clock rules | — |

- **Shape only.** `scopes` is shape-checked because D3 types it as String[]. Its contents are ignored and are
  never mapped to a value: no scope is requested, kind `02` stores none, and D1–D5 state none for app tokens.
- **Renewal triggers.** Only `mismatch{field}` for a failure in the "Checked" column, `invalid` and `unavailable`
  (§2 table) lead to renewal. No content of `scopes` (`[]`, `["x","x"]`, 65 elements, a 200-byte element) can fail
  the classifier, so none can trigger renewal.
- The first failure is `mismatch{field}` with the failing field named (C333-DUP applies to repeated members).

## 2. Application binding, states and leasing

- **Consumers.** `register_app_token_consumer(consumer)` declares a need, as C333-REG does for scopes. Without a
  registered consumer the app token is never validated, renewed, leased or written; its slot is only loaded.
- **Application digest (965.2 C2 = B).** Kind `02` carries `application_digest`: SHA-256 (`QCryptographicHash`)
  of the complete plaintext kind `01` value as stored, from `TWA` through `client_secret`, 32 bytes. It sits inside
  #270's per-value encryption, like the secret. The *current digest* is that of the application bytes from the
  service's last clean load of the application slot, or of its own committed application write.
- **Usable app token.** A stored or held app token is usable only while its digest equals the current digest. The
  comparison runs on every load of the app-token slot and before every lease. A mismatch, or an application that
  is not `validated`, means no usable app token (the 333.22 discard): see "Mismatch" below.
- **States** are `absent`, `healthy`, `unverified` and `uncertain`; the app token never needs reauthorization.
- **Leasable at generation g:** the state is `healthy` or `unverified`; g is current and not ended; the current
  UTC is known and earlier than g's confirmed expiry; the token is usable; the store is available (state §3).
- **`ended`**, the ended-generation watermark, the expiry cutoff, clock loss and waiting follow state §2 for this
  owner. Its consumers end every session using g on `ended` or on a false `app_token_current(g)`.
- **Start.** `start()`'s load also reads the `twitch.app-token` slot. With a registered consumer, the record
  classifies as:

| Stored | Rule |
| --- | --- |
| missing | `absent`; renew once the application is `validated` |
| `02` whose digest ≠ the current digest | `absent` (Mismatch rule), never validated or leased; renew |
| `02` usable | validate (§1): `valid` → `healthy`; `invalid` or `mismatch` → renew; `unavailable` → stays `uncertain`, retried by `maintain` |
| unreadable (C333-UNREAD) | `uncertain`; no lease, no renewal and no provider request until #730 reset |

- **Mismatch.** A token that stops being usable (a credential change commits, or a load shows a different digest):
  - `ended(g)` if it was leasable; the state is `absent`, and the in-memory copy is erased at once;
  - it is never validated, leased or revoked, and never enters the token-cleanup queue: state §3 "Token cleanup"
    covers tokens obtained but not installed, and §3 here never revokes an app token;
  - no unit erases it. Its bytes stay at rest until the next committed renewal unit, which guards the slot at
    those exact bytes and replaces them at generation + 1 (records "Generation rules"); without a consumer they
    stay until #730 reset;
  - whether Twitch still accepts it until its expiry is unknown (G-3 #342).
- **Validation** runs hourly for a leasable app token (D3) and at once on `report_app_token_rejected(g)` for its
  current g (a stale g is ignored):

| Result | Hourly | After a report |
| --- | --- | --- |
| `valid` | `healthy` | unchanged |
| `invalid` | `ended(g)`, `uncertain`, renew | the same |
| `mismatch{client_id, user_id, login, scopes or expires_in}` | `ended(g)`, `uncertain`, renew; no revoke | the same |
| `unavailable` | `unverified`; leasable until the confirmed expiry | `ended(g)`, `uncertain`, renew |

- A confirmed expiry within 300000 ms starts a renewal (margin). While it runs, g stays leasable until it ends or
  expires.

## 3. Renewal and its writer outcomes (V333-16, slice 2)

A renewal starts only with a registered consumer, while the application is `validated`, the current UTC is known
and the store is available. It is one queued flow for this owner (state §5 l.209 coalescing).

1. **Client credentials** with the stored pair (D2). A 200 is admitted under state §4 Probe step 1 (an
   `access_token` String of 1–4096 bytes; other fields ignored). Anything else fails the renewal.
2. **Validate** the new token (§1). Anything but `valid` fails the renewal.
3. **Stage** one service unit: guards are the application slot and the app-token slot at their exact bytes (or
   missing); the write is kind `02` at stored generation + 1 with the current digest, the new token and its
   confirmed expiry. No authority check.

| Unit result (state §3 matrix) | Then |
| --- | --- |
| `committed` | `healthy` g + 1; `ended(g)` if g was leasable |
| `not_started` or `rolled_back` | nothing landed: the candidate is erased, never held, so state §4 single-flow admission is unaffected. g stays leasable until it ends or expires (client credentials consumes no single-use credential); `maintain` renews on a later turn |
| `stale` | erase the candidate, reload both slots and classify as at Start (§2); a `02` at or below the ended watermark renews |
| `writer_unavailable` or `writer_terminal` | store-unavailable (state §3): `ended(g)` for every leasable owner, the candidate erased, no reload, no retry and no further provider request. Recovery is a process restart, which loads `02`@g or the landed `02`@g + 1 and classifies it (§2 Start); a landed write is read back, never replayed |

- **A failed renewal** (steps 1–2) leaves g leasable until it ends or expires; otherwise the owner is `uncertain`.
  `maintain` retries on a later turn.
- **No revoke.** An app token is never revoked by this service: a dropped, superseded or mismatched app token is
  erased from memory, as the setup probe's token is (state §4 Probe step 3).
- **Credential change** (333.22). The state §4 unit is unchanged. Once it commits, the current digest changes, so
  the app token is no longer usable (Mismatch). The next `maintain` renews under the new pair. A refused unit
  writes nothing: the digest still matches and the app token is unaffected.

## 4. Optional sign-in (V333-23)

- **Availability** (333.16). `Authorization` takes `SignInAvailability`; production always passes
  `unavailable_until_live_check`, and only tests pass `available`. `guidance` reports it with a visible reason.
  While unavailable, `begin_sign_in` refuses `sign_in_unavailable` with no attempt and no I/O; local login stays
  available (l.339). Whether Twitch accepts an empty `scope` is unknown and is verified at G-3 (#342).
- **`begin_sign_in(browser_binding, context)`**, in order: bounds (binding 1–64 bytes) → `invalid_input` or
  `resource_limit`; availability; `callback_unconfigured`; the application as for `begin_authorization`
  (`credential_unreadable`, `store_failed` while unknown or store-unavailable, `application_missing`); at most 32
  pending sign-in attempts (a 33rd refuses `resource_limit`, pending attempts unchanged).
- **Attempt.** As state §7, but kind sign-in; it records the binding, the exact `redirect_uri` and the
  application's `client_id`, and no `SessionBinding`. **Authorize URL:** exactly `client_id`, `redirect_uri`,
  `response_type=code`, `scope=` (present and empty) and `state`; no `force_verify` (333.3 covers the two grants).
- **Callback.** `complete_callback(query, binding)` runs state §7 steps 1–4, 6 and 7 for a sign-in attempt; step 5
  (busy admission) does not apply, because sign-in writes nothing. Then:
  1. binding: absent or not byte-equal to the recorded one → `binding_mismatch` (consumed, no I/O);
  2. step 8 (`authorization_not_completed`) and step 9 (`stale_application`);
  3. no `AuthorityPort` call: ACCESS-004 decides what a verified identity may do;
  4. exchange with the recorded `redirect_uri` (D2); a 200 needs an `access_token` of 1–4096 bytes, else
     `provider_unclassified` (an ID token alone included, 333.14); a refresh token, if present, is erased unsent;
  5. validate (state §1): the application's `client_id`, *any* `user_id`, the exact empty scope set; a failure
     refuses under the callback mapping (PR #960 §4);
  6. queue the exchanged access token for token cleanup (state §3), whatever the result of 5;
  7. on `valid`, return `{user_id, login}`. Nothing is staged and no audit fact is emitted.
- **Cleanup equal to a stored token** (V333-23). D1–D5 do not state that tokens from different exchanges differ.
  The sign-in token's revoke follows state §3 "Token cleanup": a clean load of both grant slots and the app-token
  slot, and the revoke only if no stored record holds those bytes. For a sign-in token, a held unit's write or a
  held app token with those bytes also blocks the revoke. Otherwise it is erased without a revoke. The identity in
  step 7 is returned either way, and the revoke result is never reported.
- **Budget:** sign-in 2 requests (exchange, validate); its cleanup revoke 1, as a separate queued flow.

## 5. Gates and limitations

- G-2 #294: the sign-in route, the browser-binding cookie and rate limiting of `begin_sign_in`. Until then, 32
  pending attempts can block Twitch sign-in for 10 minutes; local login remains.
- G-3 #342: empty `scope` acceptance, app-token `scopes` contents, token uniqueness and the validity of a dropped,
  unrevoked app token stay unknown until the live check. There is no production path to `available` sign-in until
  G-3 passes and a later reviewed change sets it.
- G-4 #963: no audit fact is defined for sign-in or the app token; audit is not yet durable.
