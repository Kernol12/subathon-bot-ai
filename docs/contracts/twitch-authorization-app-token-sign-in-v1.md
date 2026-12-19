# Twitch app token and optional sign-in, revision 1 draft

[TWITCH-001b #965](https://github.com/Kernol12/subathon-bot-ai/issues/965) (slice 2 of #333), Tier A, contract
stage (draft r1 with fix rounds 1–7; carried findings V333-23, V333-24 and the slice-2 part of V333-16; decisions
333.16, 333.21, 333.22, 965.1, 965.2, 965.3 and erratum 965.15).

**Scope:** the app-token lifecycle and optional Twitch sign-in. **Base:** the
[state contract](twitch-authorization-state-v1.md) (cited as "state §n") applies unchanged unless a rule here
names it; the [records contract](twitch-authorization-records-v1.md) owns the kind `02` bytes; the public header
`twitch_authorization.hpp` declares the #965 members (additive only, 965.2 C6). **Evidence:** every Twitch fact is
*documented, not observed* (D1–D5 as in PR #960 §0). Synthetic values only.

**Slice 1 is unchanged** (965.2 C4). In every state with no usable app token, with or without a consumer and
whether the app-token slot is missing, holds a record or is unreadable, slice-1 results (provider requests,
revokes, writes, refusals, reports and audit) are exactly those of the state contract; §2 "Slice-1 isolation"
shows how. The app token never refuses, delays or adds a guard to a slice-1 flow; the state §4 units are unchanged.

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

- **Consumers (965.3 N1).** `register_app_token_consumer(consumer)` declares a need, as C333-REG does for scopes;
  it makes no I/O. Without a registered consumer the app token is never validated, renewed, leased or written, no
  app-token provider request is sent, and `acquire_app_token` refuses `grant_unavailable`; the slot is only loaded.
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
- **`ended`** (`AppTokenObserver::ended(g)`), the ended-generation watermark, the expiry cutoff, clock loss and
  waiting follow state §2 for this owner. Consumers end every session using g on `ended` or on a false
  `app_token_current(g)`.
- **Start.** `start()`'s load also reads the `twitch.app-token` slot; the decoded record is kept in guarded memory,
  as grant records are. Classification runs on the first `maintain` turn with a registered consumer, also when the
  consumer registers after `start()`; it uses that kept record and adds no load:

| Stored | Rule |
| --- | --- |
| missing | `absent`; renew once the application is `validated` |
| `02` whose digest ≠ the current digest | `absent` (Mismatch rule), never validated or leased; renew |
| `02` usable | validate (§1): `valid` → `healthy`; `invalid` or `mismatch` → renew; `unavailable` → stays `uncertain`, retried by `maintain` |
| unreadable (C333-UNREAD (1)) | `uncertain`; no lease, no renewal and no provider request until #730 reset |

- **Mismatch.** A token that stops being usable (a credential change commits, or a load shows a different digest):
  - `ended(g)` if it was leasable; the state is `absent`, and the in-memory copy is erased at once;
  - it is never validated or leased and never enters the token-cleanup queue (state §3 "Token cleanup" covers
    tokens obtained but not installed); no app-token flow revokes it, and slice-1 revokes stay (l.100–102; A32);
  - no unit erases it. Its bytes stay at rest until the next committed renewal unit, which guards the slot at
    those exact bytes and replaces them at the next generation (§3 step 3; records "Generation rules"); without
    a consumer they stay until #730 reset;
  - whether Twitch still accepts it until its expiry is unknown (G-3 #342).
- **Validation** runs hourly for a leasable app token (D3) and at once on `report_app_token_rejected(g)` only
  when g is the current, leasable generation (state §5 l.197–199); any other report is ignored, with zero requests:

| Result | Hourly | After a report |
| --- | --- | --- |
| `valid` | `healthy` | unchanged |
| `invalid` | `ended(g)`, `uncertain`, renew | the same |
| `mismatch{client_id, user_id, login, scopes or expires_in}` | `ended(g)`, `uncertain`, renew; no revoke | the same |
| `unavailable` | `unverified`; leasable until the confirmed expiry | `ended(g)`, `uncertain`, renew |

- A confirmed expiry within 300000 ms starts a renewal (margin). While it runs, g stays leasable until it ends or
  expires, so a lease of g taken before it keeps `app_token_current(g)` true until then. An `acquire_app_token`
  that arrives while it runs waits (state §2 Waiting): queued (l.157), it is answered after the `maintain()` call
  like any later one. It receives a committed, leasable (§2) new generation (g + 1 after `committed`, or a usable
  `02` reconciled on a `stale` reload, l.144), otherwise g if g is still leasable, otherwise `grant_unavailable`. A
  `committed` unit ends g (§3 table), so no acquisition answered after the commit receives g.
- **Slice-1 isolation (965.2 C4, 965.3 obligation 1).** The app-token slot joins exactly two existing loads: the
  `start()` load of state §5 (and its `maintain` retry after `load_failed`) and the token-cleanup load of state §3.
  No other slice-1 load or unit reads or guards it, and no load is added. In those two loads its value (missing, a
  record, or unreadable under C333-UNREAD (1)) is never an input to a slice-1 decision:
  - the application and grant classifications, `loaded`/`unread` state and state §4 admission ignore it; an
    unreadable app-token slot is not a C333-UNREAD (3) case, because no slice-1 unit guards or reads it for its
    own decision;
  - the cleanup of a token from a slice-1 flow treats the app-token slot as missing, whether it is missing, holds
    a record (digest matching or not) or is unreadable, so of state §3's slot checks only "stored grant record"
    and "a grant slot is `credential_unreadable`" decide there; its other no-revoke conditions (`load_failed`,
    store-unavailable) still apply, and slice-1 revokes are unchanged. If that token's bytes equal
    the app token's, the service still sends the one best-effort revoke and changes no app-token state for it;
    the revoke's effect at Twitch is unknown (G-3 #342). An unreadable app token is never leased (§2 Start); a
    leased one that Twitch later rejects reaches the service only through `report_app_token_rejected` (§2
    Validation);
  - for a sign-in token (§4) an unreadable app-token slot blocks the revoke, as state §3 reads;
  - an SQL-level read failure of the app-token row fails the whole shared load (§5 "Persistently unreadable
    app-token row", 965.4 A1).

## 3. Renewal and its writer outcomes (V333-16, slice 2)

A renewal starts only with a registered consumer, while the application is `validated`, the current UTC is known
and the store is available. Budget: 2 requests (client credentials, validate); never a revoke.

- **One attempt per turn (965.3 N2).** Every renew path (the Start table, Mismatch, `stale`, `invalid`, a
  `mismatch`, `unavailable` after a report, margin, expiry and clock recovery) queues the owner's one coalesced
  renewal flow (state §5 l.209). `maintain` runs at most one renewal attempt (steps 1–3) per turn; nothing in a
  turn starts a second one, so a "renew" from a `stale` reclassification waits for a later turn.
  Clock recovery queues a renewal only when the owner holds no unended generation above the watermark; a g + 1
  committed while UTC was unknown is leasable once UTC is known again and earlier than its confirmed expiry, with
  no renewal and no validate request beyond the hourly one (state §2 "Recovery after `ended`", l.53–55); an
  acquisition in that turn receives g + 1; if UTC returns at or after that expiry, the expiry rule applies.
  "No renewal" means that clock recovery queues none; the margin rule (l.84–89) applies to g + 1 as to any
  leasable generation.
  A g + 1 committed while UTC is unknown follows slice 1 (V965C5-1; owner AO = R4). The first expiry-cutoff check
  after the commit (state §2 l.56–57; as slice 1 checks its grants: each `maintain` turn and each lease call,
  here `acquire_app_token` or `app_token_current`) that finds UTC still unknown, or at or after g + 1's confirmed
  expiry, ends g + 1 at once, although it was never leasable: `ended(g + 1)` fires once, the owner is `uncertain`,
  the watermark becomes g + 1, and the next renewal writes g + 2 (step 3: max(g + 1, g + 1) + 1; A34). So g + 1
  is leasable as above only when that first check finds UTC known and earlier than g + 1's confirmed expiry.

1. **Client credentials** with the stored pair (D2). A 200 is admitted under state §4 Probe step 1 (an
   `access_token` String of 1–4096 bytes; other fields ignored). Anything else fails the renewal.
2. **Validate** the new token (§1). Anything but `valid` fails the renewal.
3. **Stage** one service unit: guards are the application slot and the app-token slot at their exact bytes (or
   missing); the write is kind `02` at generation max(stored, ended watermark) + 1 with the current digest, the new
   token and its confirmed expiry. A missing slot counts as stored generation 0 (records "Generation rules"), and
   the watermark is this owner's highest ended generation in this process (0 if none), so the written generation
   is always above the watermark; leasing after `committed` follows the `committed` row and §2. No authority check.

| Unit result (state §3 matrix) | Then |
| --- | --- |
| `committed` | `healthy` at the generation step 3 wrote, which is above the watermark; it is leased only while every §2 "Leasable" predicate holds (current UTC known and before the confirmed expiry, usable, store available); `ended(g)` if g was leasable |
| `not_started` or `rolled_back` | nothing landed: the candidate is erased, never held, so state §4 single-flow admission is unaffected. g stays leasable until it ends or expires; `maintain` renews on a later turn |
| `stale` | erase the candidate and reload both slots, with `ended(g)` if g was leasable and the postimage is not a usable `02`@g. The reloaded postimage (also after a retried `load_failed` reload) is classified in this order. First the digest comparison (§2 "Usable app token"): a `02` whose digest ≠ the current digest follows Mismatch (§2) at any generation: `absent`, the in-memory copy erased at once, never validated or leased, its bytes at rest kept as the next renewal's guard. Then, only for a matching `02`, the ended watermark is checked before Start classification: a `02` at or below it is `uncertain`, never validated or leased, and renews on a later turn; any other postimage is classified as at Start (§2), so a missing slot is `absent` and renews on a later turn. Each of these renewals runs on a later turn (one attempt per turn) and writes (step 3) max(stored, watermark) + 1, above the watermark. A postimage at or below the watermark gets no validate request; a usable `02` above it follows Start (§2), including its validate, in the same turn, as reconciliation outside the 2-request renewal budget; the erased candidate was already validated (step 2) before the writer returned `stale`. A `load_failed` reload: the owner is `uncertain` (`ended(g)` if leasable) and the reload is retried on a later turn, one per turn, never through slice-1's `unread` set; its application bytes only feed the digest comparison, and if they differ from the service's current bytes no renewal starts until they match |
| `writer_unavailable` or `writer_terminal` | store-unavailable (state §3): `ended(g)` for every leasable owner, the candidate erased, no reload, no retry and no further provider request. Recovery is a process restart, which classifies the slot it actually loads (§2 Start; the restarted process has no ended watermark): the preimage if the write did not land (a `02` at its stored generation, or missing), or the landed `02` at the generation step 3 wrote, which can be more than one above the preimage's; a landed write is read back, never replayed. The app-token unit is only the first to observe a terminal or unavailable writer: it adds no new cause of store-unavailability (state §3 l.132, WT09; 965.4 B1) |

- **A failed renewal** (steps 1–2) leaves g leasable until it ends or expires; otherwise the owner is `uncertain`.
  `maintain` retries it on a later turn, at most one attempt per turn.
- **g during a renewal.** Whether issuing a new app token leaves earlier ones valid is undocumented (unknown,
  G-3). g stays leasable on the confirmed expiry alone; a consumer's 401 reaches `report_app_token_rejected`.
- **No revoke.** No app-token flow revokes an app token: a dropped, superseded or mismatched app token is erased
  from memory, as the setup probe's token is (state §4 Probe step 3). A slice-1 cleanup's revoke of equal bytes
  (§2 "Slice-1 isolation", l.100–102; A32) is unchanged.
- **Credential change** (333.22). The state §4 unit is unchanged. Once it commits, the current digest changes, so
  the app token is no longer usable (Mismatch). The next `maintain` renews under the new pair. A refused unit
  writes nothing: the digest still matches and the app token is unaffected.
- **Admission.** Calls are queued and synchronous on the authorization thread (PR #960 §2 Threading): a renewal
  runs inside one `maintain()` call and a sign-in callback inside one `complete_callback` call, and neither leaves
  a held unit (N2; sign-in stages nothing). So neither is "another flow in flight" for state §4 l.151 or state §7
  step 5 when those checks run, and slice-1 admission results are unchanged.
- **No audit.** A renewal is a service unit; state §3 "Audit" emits a fact only after a management unit.

## 4. Optional sign-in (V333-23)

- **Availability** (333.16). The #965 constructor overload takes `SignInAvailability`; production always passes
  `unavailable_until_live_check`, only tests pass `available`, and the slice-1 constructor behaves as
  `unavailable_until_live_check` with no app-token consumer. `sign_in_availability()` reports it; the UI shows a
  visible reason. While unavailable, `begin_sign_in` refuses `sign_in_unavailable` with no attempt and no I/O;
  local login stays available (l.339). Whether Twitch accepts an empty `scope` is unknown (G-3 #342).
- **`begin_sign_in(browser_binding, context)`**, in order: bounds (binding 1–64 bytes) → `resource_limit` or
  `invalid_input`; `sign_in_unavailable`; `callback_unconfigured`; the application as for `begin_authorization`
  (`credential_unreadable`, `store_failed` while unknown or store-unavailable, `application_missing`); at most 32
  pending sign-in attempts (a 33rd refuses `resource_limit`, pending attempts unchanged).
- **Refusal precedence** (PR #960 §4, closed set): `sign_in_unavailable` joins the row of `callback_unconfigured`
  and `application_missing`, before both; `binding_mismatch` joins the row of `unknown_state` and
  `attempt_expired`, after both.
- **Attempt.** As state §7, but kind sign-in; it records the binding, the exact `redirect_uri` and the
  application's `client_id`, and no `SessionBinding`. **Authorize URL:** exactly `client_id`, `redirect_uri`,
  `response_type=code`, `scope=` (present and empty) and `state`; no `force_verify` (333.3 covers the two grants).
- **Entry points.** `complete_callback(query, binding)` completes a grant or a sign-in attempt, chosen by `state`;
  a grant attempt follows state §7 unchanged. The one-argument `complete_callback(query)` sees grant attempts
  only: a sign-in state there is `unknown_state`, nothing consumed.
- **Sign-in callback.** It runs state §7 steps 1–4, 6 and 7; step 5 (busy admission) does not apply, because
  sign-in writes nothing. Then these callback steps:
  1. binding: absent or not byte-equal to the recorded one → `binding_mismatch` (consumed, no I/O);
  2. state §7 step 8 (`authorization_not_completed`) and step 9 (`stale_application`);
  3. no `AuthorityPort` call: ACCESS-004 decides what a verified identity may do;
  4. exchange with the recorded `redirect_uri` (D2); a 200 needs an `access_token` of 1–4096 bytes, else
     `provider_unclassified` (an ID token alone included, 333.14); a refresh token, if present, is erased unsent;
  5. validate (state §1): the application's `client_id`, *any* `user_id`, the exact empty scope set; a failure
     refuses under the callback mapping (PR #960 §4);
  6. queue the exchanged access token for token cleanup (state §3), whatever the result of callback step 5;
  7. on `valid`, return `VerifiedTwitchIdentity{user_id, login}`. Nothing is staged.
- **No audit.** Sign-in stages no management unit (state §3 "Audit"); audit of sign-in sessions belongs to
  ACCESS-004, which acts on the identity. 965.1's 333.18 fact shape covers the slice-1 management units.
- **Cleanup equal to a stored token** (V333-23). D1–D5 do not state that tokens from different exchanges differ.
  The sign-in token's revoke follows state §3 "Token cleanup". Blockers: a stored grant or app-token record with
  byte-equal bytes; a held unit's write or a held app token with byte-equal bytes (965.3 N3); an unreadable
  app-token slot or a `credential_unreadable` grant slot. A clean load of both grant slots and the app-token slot
  with no blocker sends exactly one best-effort revoke; if the load is not clean, the store is unavailable or any
  blocker holds, the token is erased without a revoke. The identity of callback step 7 above is returned either
  way, and the revoke result is never reported.
- **Budget:** sign-in 2 requests (exchange, validate); its cleanup revoke 1, as a separate queued flow.

## 5. Gates and limitations

- G-2 #294: the sign-in route, the browser-binding cookie and rate limiting of `begin_sign_in`. Until then, 32
  pending attempts can block Twitch sign-in for 10 minutes; local login remains.
- G-3 #342, unknown until the live check: empty `scope` acceptance; app-token `scopes` contents; token
  uniqueness; whether issuing a new app token leaves earlier ones valid; the validity of a dropped, unrevoked app
  token. There is no production path to `available` sign-in until G-3 passes and a later reviewed change sets it.
- **Dropped app tokens (965.3 N2).** Every renewal attempt that does not commit a token Twitch issued drops that
  token without a revoke. The cases include, and are not limited to: a `not_started` or `rolled_back` unit; a
  failed step 2; `stale`; `writer_unavailable` or `writer_terminal` after step 1; and a step-1 200 whose
  `access_token` fails admission (whether Twitch issued a usable token then is unknown). The limit on outstanding
  app tokens at Twitch is unknown (G-3 #342).
- **Persistently unreadable app-token row (965.4 A1).** If the app-token row is persistently unreadable at the SQL
  level, the `start()` load keeps failing for slice 1 as well (every role `uncertain`, retried). A decode failure
  is different: §2 "Slice-1 isolation" treats it as missing for slice-1 decisions. Recovery is the #730 reset, the
  same as for a persistently unreadable grant row today.
- **Credential round trip.** If the stored pair changes A → B → A and no renewal commits in between (for example
  without a consumer, or while every renewal attempt fails), the stored `02` issued under A matches the current
  digest again. A later classification (a `start()` after a restart, or a `stale` reload) can then validate it
  and, if Twitch answers `valid`, lease it; within one process a generation that was leasable stays at or below
  the ended watermark and is not leased again. Whether Twitch still accepts it is unknown (G-3 #342). This holds
  because an app token carries no authority beyond the client ID and secret it was issued under, which the
  digest binds.
- G-4 #963: no audit fact is defined for sign-in or the app token (no management unit, §§3–4). The durable
  management audit (#963, step v29, [twitch-management-audit-v1.md](twitch-management-audit-v1.md) §1) stores one
  row per management unit only and lists the app token and sign-in as not recorded.

## 6. Examples

Fake ports; synthetic values as PR #960 §6, plus `app-1`, `app-2` (app tokens), `sg-1`, `at-7` (sign-in tokens).
V1, V1′ (`sec-2`), V2 and V14 are the records vectors. "C" means a consumer is registered.

| # | Input | Expected result | Source |
| --- | --- | --- | --- |
| A1 | C; validate of `app-1`: `cid-A`, `user_id` and `login` null, `scopes` `[]`; separately `["x","x"]`, 65 elements, one 200-byte element | each `valid`, `healthy`; zero client-credentials requests | V333-24 |
| A2 | C; hourly validate of leasable g returns `scopes` `"x"`; separately `scopes` missing | `mismatch{scopes}`: `ended(g)`, `uncertain`, one renewal on the next turn, zero revokes | V333-24 (ex. 40) |
| A3 | As A2, `user_id` `"u-1"` | `mismatch{user_id}`, as A2 | V333-24 (ex. 40) |
| A4 | As A2, `login` missing | `mismatch{login}`, as A2 | V333-24 (ex. 40) |
| A5 | As A2, `client_id` `cid-B` | `mismatch{client_id}`, as A2 | V333-24 (ex. 40) |
| A6 | As A2, `expires_in` `0` | `mismatch{expires_in}`, as A2 | V333-24 (ex. 40) |
| A7 | No consumer; V1 stored, app-token slot missing; `start()`, then 4 `maintain` turns, then `acquire_app_token` | zero client-credentials and validate requests, zero stage calls, `grant_unavailable` | 965.3 N1, obligation 2 |
| A8 | As A7, then the consumer registers, then one `maintain` | load count unchanged by registration; that turn: client credentials, validate, one unit (guards V1, app-token missing; writes digest D1) `committed`, `healthy` g 1 | §2 Start, §3 |
| A9 | C; `start()` loads V2 beside V1′ | `absent`, zero validate requests for `app-1`; next turn one renewal guarded at V2 writes V14 | 965.2 C2 |
| A10 | C; lease of g; confirmed expiry within 300000 ms; an `acquire_app_token` queued during the renewal; renewal `committed` | `app_token_current(g)` true until the commit or g's confirmed expiry, whichever comes first; then `ended(g)`, once; `healthy` g + 1 at the commit; the queued acquisition receives g + 1 while g + 1 stays leasable. Separately g's confirmed expiry passes 1000 ms after the renewal starts and the unit commits g + 1 2000 ms after it starts: `app_token_current(g)` false from g's expiry on, 1000 ms before the commit; exactly one `ended(g)`, for that exit, and none at the commit; `healthy` g + 1; the queued acquisition still receives g + 1 if g + 1 is leasable. Separately, g + 1's confirmed expiry passes, or UTC is lost, before `committed`: `ended(g)`, the queued acquisition gets `grant_unavailable`, g + 1 is not leased. Separately UTC is lost during the renewal, the unit commits g + 1, and UTC returns more than 300000 ms before g + 1's confirmed expiry: in that recovery turn g + 1 is leasable with no renewal (zero client-credentials requests) and no validate request beyond the hourly one, and an `acquire_app_token` in that turn receives g + 1; separately UTC returns at or after that expiry: the expiry rule applies and g + 1 is not leased. Separately UTC is lost during the renewal, the unit commits g + 1, and UTC returns earlier than g + 1's confirmed expiry but within 300000 ms of it: in that recovery turn g + 1 is leasable and exactly one renewal starts, under the margin rule (one client-credentials request; clock recovery queues none); no validate request for g + 1 beyond the hourly one (the renewal's step-2 validate is of its new token); an `acquire_app_token` that arrives before that renewal runs receives g + 1, and one that arrives while it runs waits and, answered after that `maintain()` call, receives a new generation if one committed and is leasable (g + 2 after `committed`, or a usable `02` reconciled on a `stale` reload), otherwise g + 1 if g + 1 is still leasable, otherwise `grant_unavailable` | §2 margin; state §2 Waiting; V965C3-1; V965C4-1; 965.10; V965C5-2 |
| A11 | C; renewal unit `rolled_back`; separately `not_started`; `submit_application` in that turn; two more `maintain` turns | candidate erased, zero revokes; `app_token_current(g)` true until g ends or its confirmed expiry passes, which can happen during the later turns; submit admitted; exactly one client-credentials request per turn | 965.3 N2; C965-1; V965C5-2 |
| A12 | C; g 3 leasable; renewal unit `stale`, postimage `02`@2 with the current digest; separately the reload is `load_failed` | `ended(3)`, `uncertain`, zero validate requests for the postimage (the candidate was validated before `stale`), `acquire_app_token` `grant_unavailable`; the next renewal starts on a later turn, never the same, guarded at that `02`@2, writes generation 4; `committed`: `healthy` 4, `acquire_app_token` returns generation 4 and `app_token_current(4)` true. Separately `uncertain`, reload retried next turn, slice-1 admission unaffected. Separately the postimage is `02`@2 with a mismatched digest: `ended(3)` (3 was leasable), `absent`, copy erased, zero validate requests, `acquire_app_token` `grant_unavailable`; the next renewal on a later turn, guarded at those exact `02`@2 bytes, writes 4 | C965-1, C965-6; V965C-1; V965C3-2 |
| A13 | C; renewal unit `writer_terminal`; separately `writer_unavailable`; restart with disk holding the preimage, a matching `02`@g, and, after `writer_terminal` only, separately the landed matching `02`@g + 1 (`writer_unavailable` never began: state l.101). Also as the later renewal after A12 (guarded at `02`@2, writing 4): restart with the matching preimage `02`@2, separately A12's mismatched preimage `02`@2, and, after `writer_terminal` only, separately the landed matching `02`@4; and after A31 (guarded at missing, writing 2): restart with the slot missing, and, after `writer_terminal` only, separately the landed matching `02`@2 | store-unavailable, zero further loads, stages or requests; at restart the slot as loaded is classified: each matching `02` (including `02`@2 behind the lost watermark 3) is validated before any lease, zero client-credentials first; the mismatched `02`@2 is `absent` (Mismatch), zero validate requests for it, and the first successful renewal after restart, guarded at those bytes, writes generation 3 (stored 2, no watermark); the missing slot is `absent`, and its first renewal writes generation 1 | V333-16; V965C2-2; V965C5-3 |
| A14 | C; client credentials 401; separately `not_sent`; separately a 4097-byte `access_token`; separately validate `cid-B` | no write; g leasable until its expiry; retried on a later turn | §3 |
| A15 | C; V2 stored and leasable under V1; `submit_application(S1, cid-A, sec-2)` `committed`; separately `rolled_back` | the unit guards exactly application and both grants; after the commit `ended(1)`, `absent`; next turn a renewal with `sec-2` guarded at V1′ and V2 writes V14; a restart before it: no usable token. Separately nothing written, g 1 leasable, no `ended` | 965.2 C2 (A9 under B) |
| A16 | App-token slot unreadable, no consumer and separately C; PR #960 examples 2, 8, 9 (cleanup revoke), 31 and 34 | identical requests, revokes, writes, refusals, reports and audit; with C: app token `uncertain`, zero app-token requests | C965-4 |
| A17 | C; a renewal turn completes; separately a sign-in callback completes; then `submit_application`, `begin_authorization` and a grant callback | each admitted (no `store_failed` from admission) | C965-5 |
| A18 | No consumer, app-token slot missing; PR #960 examples 2, 8, 31 and 34 | identical results; load sets gain the app-token slot, load counts unchanged | 965.2 C4 |
| A19 | Production `begin_sign_in` | `sign_in_unavailable`, zero attempts, zero I/O | 333.16 |
| A20 | Test-only `available` `begin_sign_in`; separately a 33rd pending attempt | URL exactly `client_id`, `redirect_uri`, `response_type=code`, `scope=` (empty), `state`, no `force_verify`; separately `resource_limit` | 333.16; D2 |
| A21 | Sign-in callback with the binding; validate `u-500` `cid-A` `scopes` `[]`; separately `{chat:read}` | `VerifiedTwitchIdentity` `u-500`, zero authority calls, zero stages, no audit; separately `scope_mismatch`; the token goes to cleanup in both | l.339; 333.14 |
| A22 | Sign-in exchange returns `at-1`, the stored broadcaster access token | identity returned; cleanup load clean; zero revokes; broadcaster `lease_current(g)` true | V333-23 |
| A23 | Sign-in token equals a held refresh-result unit's access token | identity returned; zero revokes | V333-23; N3 |
| A24 | Sign-in token equals the stored app token `app-1`; separately the app-token slot is unreadable | identity returned; zero revokes | V333-23 |
| A25 | Sign-in cleanup load is `load_failed` | identity returned; zero revokes; token erased | V333-23 |
| A26 | Sign-in token `at-7`, distinct from every stored and held token | exactly one revoke, carrying `at-7` | V333-23 |
| A27 | Sign-in callback without a binding; separately with another binding; then the same state | `binding_mismatch`, consumed, zero I/O; then `unknown_state` | §4 |
| A28 | Sign-in exchange 200 with only an ID token; separately with `access_token` and `refresh_token` | `provider_unclassified`; separately identity returned, the refresh token never stored or sent | 333.14 |
| A29 | Sign-in callback while a grant unit is held; separately while store-unavailable | proceeds; separately `store_failed` before the state lookup | C8 |
| A30 | A sign-in state passed to the one-argument `complete_callback` | `unknown_state`, nothing consumed, zero I/O | §4 entry points |
| A31 | C; g 1 leasable; renewal unit `stale`, postimage missing | `ended(1)`, `absent`, `acquire_app_token` `grant_unavailable`; zero further client-credentials requests that turn; the next turn's renewal, guarded at missing, writes generation 2; `committed`: `healthy` 2, `acquire_app_token` returns generation 2 and `app_token_current(2)` true | V965C-1 |
| A32 | A token from a slice-1 flow queued for token cleanup, clean grant slots without its bytes; its bytes equal the stored `app-1` (V2 under V1); separately under V1′ (mismatched digest); separately the app-token slot unreadable | in each case exactly one revoke, carrying those bytes, as with the slot missing; app-token state and leases unchanged by the revoke; its effect at Twitch unknown (G-3) | 965.2 C4; V965C-4 |
| A33 | C; g leasable; a `report_app_token_rejected(g)` queued; g's confirmed expiry passes before the report is handled, no successor committed; separately UTC is lost instead | the report is ignored: no validate request and no renewal from it, so request counts equal those of the same run without the report; one `ended(g)`, from the cutoff, and `uncertain`; any renewal follows the expiry or clock-recovery rule (§3) | §2 Validation; state §5 l.197–199; V965C5-4 |
| A34 | C; g leasable; a renewal starts with UTC known; UTC is lost after its step-2 validate; the unit `committed` g + 1 with confirmed expiry E; the next `maintain` turn finds UTC still unknown; a later turn finds UTC known and earlier than E; separately the next turn already finds UTC known, at or after E | one `ended(g)`; `healthy` g + 1, never leasable; at that next turn's cutoff `ended(g + 1)`, once, `uncertain`, watermark g + 1; zero requests while UTC is unknown; once UTC is known, g + 1 is never leased (an `acquire_app_token` before the renewal runs gets `grant_unavailable`) and clock recovery queues one renewal (one client-credentials and one validate request), guarded at that `02`@g + 1, writing max(g + 1, g + 1) + 1 = g + 2; `committed`: `healthy` g + 2, no second `ended(g + 1)`. Separately: that turn's cutoff gives the same single `ended(g + 1)`, `uncertain` and watermark g + 1, then one coalesced renewal (expiry, clock recovery) writes g + 2. In both: 2 client-credentials and 2 validate requests, writes g + 1 then g + 2, `ended(g)` then `ended(g + 1)` | §3 clock recovery; state §2 l.56–57; `twitch_authorization.cpp` l.748–759 (`end_if_cut_off`), l.299–308 (`leave`); owner AO = R4; V965C5-1 |
