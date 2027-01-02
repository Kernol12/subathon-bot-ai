# HTTP API — v1, revision 47

CONTRACT-006 ([#158](https://github.com/Kernol12/subathon-bot-ai/issues/158)), identity `subathon.http-api.v1`.
Revision 25 (#1761) adds the save of one rule change in §8. Revision 26 (#1793) adds the milestone
details read and the overlay progress label there. Revision 27 (#1834) adds the setup milestones there.
Revision 28 (#1849) adds the overlay scenes, their links and the scene commands in §§4–6 and 8.
Revision 29 (#1874) adds the backup status in §§6 and 8. Revision 30 (#1847) adds held StreamElements
tips to the contribution review. In revision 31 (#1847) list, preview, Accept, Reject and reviewed
Resume cover one held Twitch contribution or StreamElements tip. Revision 32 (#1847): List and Resume
also cover interrupted first automatic credits of both providers.
Revision 33 (#1959) adds the owner’s read and save of automatic backup settings under
`api.backup-settings.v1`.
Revision 34: Contribution review also lets the owner preview and accept a held tip at the recorded
rate in force (#1576).
Revision 35 (#1960) adds the enrolled owner’s manual backup request and its state under
`api.backup-now.v1`.
Revision 36: The owner may also preview and accept one held tip at a rate entered by hand (#1967).
Revision 37 (#1877) adds restricted review and Continue after a restore.
Revision 38: The owner can also list support whose automatic credit stopped with no credit made (#1986).
Revision 39 adds the committed read and signed correction of the remaining time (#1588).
Revision 40 adds the owner’s read of credited support (#2029).
Revision 41 adds a timer read with the outstanding time debt (#2069).
Revision 42 adds reported refunds of credited tips (#2029).
Revision 43 adds the owner’s exchange-rate source, status and manual refresh (#1927).
Revision 44 adds a preview of several held contributions (#1677).
Revision 45 adds changes of the rules while the event runs (#1944).
Revision 46 adds four more sample events to the setup trial (#1680).
Revision 47 adds the list and the end of one’s own sign-ins (#976).
See git history for earlier revisions.
Authority: specification v0.45 §2, §10, §11, API-01/02/03.
Package: [manifest.json](../../schemas/http/api-v1/manifest.json) with one
[OpenAPI 3.1.1 document](../../schemas/http/api-v1/api.json) and synthetic examples.
This authored contract supplies no implementation, running endpoint, supported
server version or capability.

Imports, all unchanged:

- [Common wire v1](wire-primitives-v1.md): primitives, CommonFailure, correlation,
  operation and revision rules (§4), version and capability vocabulary (§5).
- [Reference HTTP v1 R2](reference-http-v1.md): its package, both routes and every
  rule; this contract reuses its POST negotiation envelope by reference (§3).
- [Account transport v1 R2](session-transport-v1.md): the public request guard that
  reference §4 phase 4 applies to public POST, and (§4.1) the credential forms,
  browser binding, priority and status table.
- [Current-session supplier v1](session-resolution-v1.md) and
  [effective permissions API v1](effective-permissions-api-v1.md) (§4.1).

Package-local primitive schemas are bounded field profiles of the common
definitions, as in the reference package. No scene, WebSocket, provider or account
credential schema is imported or referenced by `$ref`.

## 1. Package, routes and path rules

| Method and exact external path | Access and result |
| --- | --- |
| POST `/api/v1/negotiate` | Public and nonsecret; never authenticates, creates a session or inspects protected state |

Every api.v1 route lives under `/api/v1/`. Paths are case-sensitive and have no
trailing slash, percent-encoded alias, query component or fragment. An exact path
without an api.v1 handler returns 404/invalid_primitive with the closed envelope of
§4. An unsupported method on a defined path returns 405/invalid_primitive with an
`Allow` header naming its methods. HEAD and OPTIONS are not implicit handlers, and
no CORS permission or redirect is produced.
Until [#1339](https://github.com/Kernol12/subathon-bot-ai/issues/1339), a path or method
outside the host's route table is refused by the bounded listener with its fixed 400 and
close.

Endpoint families add routes in their own revisions (§8). A route is part of api.v1
only when a reviewed revision lists it here or in the family's own table.

## 2. Version identity and reference.v1 coexistence

`api.v1` is a new ProtocolIdentifier. It is selected only by the api.v1 negotiate
route, and every api.v1 route is bound to it by its path prefix.

- `reference.v1` keeps its package, its two routes under `/api/reference/v1/`, its
  examples and its callers exactly as they are. Neither negotiate route ever
  selects the other version, and no route is an alias of another.
- A client that offers both identifiers to one negotiate route gets that route's
  own version or 409/incompatible_version (examples A02, A03). Unknown valid
  offered identifiers are skipped.
- Negotiation is stateless and grants no lease, principal or permission; the server
  does not remember it. An api.v1 path is read only as api.v1; an unknown or
  incompatible client gets the closed failures of §4, never best-effort decoding.

## 3. Negotiation

The api.v1 negotiate route uses the reference POST negotiation rules unchanged:
reference §1 (envelope, headers, content types, correlation), §2 (closed
representations, selection order) and §4 (limit rows for the edge, application
semantic request, imported transport, JSON scan and scratch, response publication;
failure phases 1–4). Only these substitutions apply:

| Reference text | api.v1 negotiate |
| --- | --- |
| Path `/api/reference/v1/negotiate` | `/api/v1/negotiate` |
| Trusted preference list `[reference.v1]` or empty | `[api.v1]` or empty |
| `selected_version` literal `reference.v1` | literal `api.v1` |
| `capabilities`: 0..1 entries, only `reference.timer-snapshot.v1` | 0..64 unique ProtocolIdentifiers; the server lists only the registered, implemented and enabled capabilities of §6 |
| Queued HTTP work and snapshot rows, GET phases 5–6 | Not used; this route has no queue, protected read or GET form |

The selection order is unchanged: first mutual version in the server's preference
order, then 409/incompatible_version before any capability check, then
422/unsupported_capability if a required capability is unknown or not enabled.
Both carry `X-Subathon-Upgrade: compatible-client-or-server`; the client localizes
the code and tells the user to use a mutually supported client and server release.
No version range, URL or upgrade success is returned.

Clients ignore response capability identifiers they do not understand and hide
features whose capability is absent (wire §5). A listed capability makes nothing
implemented or permitted; each later request checks its own current authority.

## 4. Shared envelope

Every application-generated api.v1 response uses the reference §1 headers:
`Cache-Control: no-store`, `Content-Type: application/json`,
`X-Content-Type-Options: nosniff`, uncompressed UTF-8 JSON without BOM. There is no
Set-Cookie, credential-bearing Location, access-control allow header, ETag or
Last-Modified unless a later revision states one for a named route.
`X-Subathon-Correlation-Id` follows reference §1 on every api.v1 route.
For GET `/api/v1/overlay/scene-part` only, a 200 response carries uncompressed original bytes
with `Content-Type: application/octet-stream` and refusals remain JSON.

Failures use the closed CommonFailure body (≤1024 UTF-8 bytes), restricted per status:

| Status | Component | Codes | Used for |
| --- | --- | --- | --- |
| 400 | InvalidRequestFailure | invalid_encoding, invalid_json, invalid_primitive | Encoding, JSON, primitive, query, conditional or correlation errors |
| 401 | NotAuthorizedFailure | not_authorized | Account credential missing, malformed, duplicate, mixed, or not a current session (§4.1) |
| 403 | NotAuthorizedFailure | not_authorized | Public Origin/marker refusal; account Origin/CSRF refusal; fresh authentication required; permission denied (§4.1); every local login refusal (#585 RC13, 973.3 Q1) and overlay credential refusal (#982) |
| 404, 405, 406, 415 | InvalidPrimitiveFailure | invalid_primitive | Route, method, Accept, Content-Type/Encoding |
| 409 (negotiate) | IncompatibleVersionFailure | incompatible_version | No mutual version |
| 409 (command) | ConflictFailure | conflict | The owning family's conflict, such as a stale expected revision |
| 413, 431 | ResourceLimitFailure | resource_limit | Body, JSON or header bounds |
| 422 | UnsupportedCapabilityFailure | unsupported_capability | Required capability unknown or not enabled |
| 503 (negotiate, reads, owner setup, login, logout, the end of an own sign-in, re-authentication) | UnavailableFailure | unavailable | Unknown ingress, policy, readiness or output ability; every owner setup refusal (974.1 Q2); a cut login, logout or re-authentication part (#973) |
| 503 (command) | CommandUnavailableFailure | unavailable, outcome_unknown | Command not served, or its outcome is not known. [Twitch setup](http-api-twitch-setup-v1.md) §2 and [StreamElements setup](http-api-streamelements-setup-v1.md) §3 send only unavailable and have no `operation_id`. Continue after restore takes no operation ID, stores no retry and closes without a reply on an unknown commit. Its sole decision is safe to repeat under [http-api-restore-v1](http-api-restore-v1.md). |

No failure body carries a message, request echo, path, credential, supporter field
or stack trace. Clients map codes to localized labels. Failure order before routing
and representation follows reference §4 phases 1–3 on every api.v1 route.

### 4.1 Account credentials and execution-time authorization

A protected api.v1 route lists both security schemes as alternatives:
`DesktopAccountSession` (one `Authorization: Bearer` field) and
`BrowserAccountSession` (the `__Host-subathon_session` cookie). Credential syntax,
multiplicity, mixed-form refusal, the marker `X-Subathon-CSRF: 1`, Origin and the
closed CORS policy are session-transport §2, unchanged; the OpenAPI alternatives
alone do not express them. Public routes (`security: []`) never resolve an account.

All seven rows of session-transport §4, restated exactly, then the
effective-permissions-api-v1 results, mapped as reference-http-v1 phase 6
(l.284–289) maps them; a citation, not a new value (158.7):

| Observation | Status, code, fixed header | Component |
| --- | --- | --- |
| Resource limit in transport pre-scan/projection | 431/resource_limit | HeaderTooLarge |
| Invalid request/header/cookie syntax | 400/invalid_primitive | BadRequest |
| Missing, malformed, duplicate or mixed account credential; supplier missing/revoked/expired/invalid_input | 401/not_authorized, `WWW-Authenticate: Bearer realm="subathon"` | NotAuthenticated |
| Origin/CSRF rejection | 403/not_authorized | AccountForbidden |
| Actual valid session, required freshness absent | 403/not_authorized, `X-Subathon-Reauthenticate: 1` | ReauthenticationRequired |
| Valid session/current permission denies | 403/not_authorized | AccountForbidden |
| Invalid trusted limits, ingress/crypto unavailable, supplier unavailable/invalid_stored_data/resource_limit, changed ingress-policy revision | 503/unavailable | Unavailable; CommandUnavailable on a command |
| Permission outcome deny, or error `facts_unavailable` (phase 6: "denied or unknown permission") | 403/not_authorized | AccountForbidden |
| Permission error `invalid_limits`, `invalid_reference`, `invalid_catalog`, `invalid_facts`, `invalid_request`, `invalid_policy`, `invalid_number`, `contradictory_individual` (phase 6: "Invalid stored facts") | 503/unavailable | Unavailable; CommandUnavailable on a command |
| Permission error `input_limit`, `result_limit`, `allocation_failure` (phase 6: "queue/read/result inability") | 503/unavailable | Unavailable; CommandUnavailable on a command |

Supplier resource_limit in the 503 row means current stored-fact or result
inability; a token-lexeme length failure is 401 (transport §4). If a family's merged
domain contract already turns unknown access into its own unavailable outcome before
HTTP (e.g. contribution-review), that family's split maps that outcome; the
permission rows cover the raw permission results only.

- Order: K1's phases before routing and representation; the bounded body scan
  (reference §4 phase 4) may come next, before credentials. Then transport §3
  steps 4–6, the same current ingress-policy revision (otherwise 503), the current
  session and permission, then the family's checks. The family states where closed
  schema validation falls; nothing touches protected state before authorization.
- Execution time: every protected request and command retry resolves the current
  session and permission when it executes. An unknown permission fact never
  permits; a negotiated capability, open page, preview, stored operation or client
  claim grants nothing. A family names its fresh-authentication routes; the
  reauthenticate header follows only actual current valid-session resolution.
- Disclosure: no credential in a URL, query, body or response, except the desktop
  session token in the 200 body of POST `/api/v1/login` ([http-api-login-v1](http-api-login-v1.md)
  §3, session-transport-v1 l.473–475) and four values of the owner's provider setup: the
  Twitch application secret, the StreamElements token and the pasted callback address with
  its one-time code, each only in its own request body, and the authorization address in
  the [Twitch setup](http-api-twitch-setup-v1.md) state read. No route sets a cookie. Browser sign-in,
  cookie deletion and fresh re-authentication go to #973's follow-up. 401 and 403
  bodies do not distinguish expired, revoked, unknown or denied. Viewer and overlay
  link credentials are separate from accounts. Decision 982.1 settles C1 for
  overlays. Viewer links remain open under #984.
- Overlay link exception (#1649, owner decision HG = A): the 200 body of POST
  `/api/v1/overlay-links/issue` or POST `/api/v1/scene-links/issue` carries the new overlay link once
  ([http-api-overlay-links-v1](http-api-overlay-links-v1.md),
  [http-api-overlay-scenes-v1](http-api-overlay-scenes-v1.md)). No request, other
  response, URL of this API, log or audit row carries it.

## 5. Command conventions

These rules bind every api.v1 command family that a later revision adds. They
define field names and failure codes only. Deduplication, retry-result retention,
payload identity and conflict rules belong to the owning family contract and the
host. This schema implies no idempotency, durability or authority.

- A command request carries `operation_id`, a nonempty OperationReference with the
  owning family's byte bound (wire §4). It identifies one intended operation in
  the family's installation, principal and operation scope. A retry after a lost
  response reuses the same `operation_id`; a new correlation is allowed.
- A command on a revision-checked resource carries `expected_revision`, the resource's
  own revision type (RevisionReference or RevisionCounter, pinned by the family). A
  mismatch is reported as 409/conflict, unless the owning family returns a stored result
  for a retry of the same operation (wire §4). The closed CommonFailure body discloses
  no current state; any typed conflict detail is the family's, subject to current
  disclosure permission (wire §6). The owning family defines the check and its order.
- 503/unavailable and 503/outcome_unknown on a command never prove rollback or
  success. The client keeps the operation's `operation_id` and does not report a
  confirmed failure; whether a retry returns the stored result is the family's rule.
- If the writer refuses the first write step of a command, nothing of it ran or is
  stored, and the server answers 503/unavailable at once. If the outcome of a commit is
  unknown, the server answers the 503/outcome_unknown that the family promises for it;
  if the family promises none, it sends no reply and closes the connection at once. If a
  later step is refused after a part may be stored, it sends no reply and closes the
  connection at once. The server never repeats a command. The client cannot tell the
  causes of a 503 apart, so the rule above stays.
- Current execution-time authorization applies to every command and every retry,
  including stored-operation retries (wire §4, WP25; specification §10). A command
  never accepts a client preview, another resource's revision or a negotiation
  response as current server state.
- Of the scene commands, only POST `/api/v1/scenes/part` omits `operation_id`. The upload, item
  and part in `X-Subathon-Part` identify the write and every retry, including after 503 or loss.
  The same bytes return the same acknowledgement while the upload is active. Changed bytes or a
  gap give 409/conflict.
- Continue after restore takes no operation ID, stores no retry and closes without a reply on an
  unknown commit. Its sole decision is safe to repeat under
  [http-api-restore-v1](http-api-restore-v1.md).
- Logout and the end of an own sign-in take no operation ID and no expected revision, and store no
  retry. On an unknown commit both close without a reply. Ending the same sign-in again is safe
  under [http-api-own-sessions-v1](http-api-own-sessions-v1.md).

## 6. Capability registry and supported combinations

The api.v1 capability registry lists every CapabilityIdentifier that an api.v1
server may advertise, with its owning family. A server advertises an entry only
after that family's implementation is accepted and while it is enabled.

| Capability | Family | Status |
| --- | --- | --- |
| `api.timer-editorial.v1` | Timer editorial commands, [http-api-timer-commands-v1](http-api-timer-commands-v1.md) | Registered; advertised only once implemented and enabled |
| `api.milestone-progress.v1` | Milestone progress read, [http-api-milestone-progress-v1](http-api-milestone-progress-v1.md) | Registered; advertised only once implemented and enabled |
| `api.timer-lifecycle.v1` | Timer lifecycle, [http-api-timer-lifecycle-v1](http-api-timer-lifecycle-v1.md) | Registered; advertised only once implemented and enabled |
| `api.owner-setup.v1` | Owner setup, [http-api-owner-setup-v1](http-api-owner-setup-v1.md) | Registered; advertised only once implemented and enabled |
| `api.login.v1` | Login and logout, [http-api-login-v1](http-api-login-v1.md) | Registered; advertised only once implemented and enabled |
| `api.setup-status.v1` | Setup status, [http-api-setup-status-v1](http-api-setup-status-v1.md) | Registered; advertised only once implemented and enabled |
| `api.setup-trial.v1` | Setup trial, [http-api-setup-trial-v1](http-api-setup-trial-v1.md) | Registered; advertised only once implemented and enabled |
| `api.provider-status.v1` | Provider status, [http-api-provider-status-v1](http-api-provider-status-v1.md) | Registered, advertised only with the verified edge when enabled |
| `api.overlay-links.v1` | Overlay links, [http-api-overlay-links-v1](http-api-overlay-links-v1.md) | Registered, advertised only with the verified edge when enabled |
| `api.twitch-setup.v1` | Twitch setup, [http-api-twitch-setup-v1](http-api-twitch-setup-v1.md) | Registered, advertised only with the verified edge when enabled |
| `api.streamelements-setup.v1` | StreamElements setup, [http-api-streamelements-setup-v1](http-api-streamelements-setup-v1.md) | Registered, advertised only with the verified edge when enabled |
| `api.contribution-review.v1` | Contribution review, [http-api-contribution-review-v1](http-api-contribution-review-v1.md) | Registered, advertised only with the verified edge when enabled |
| `api.setup-time.v1` | Setup time, [http-api-setup-time-v1](http-api-setup-time-v1.md) | Registered, advertised only with the verified edge when enabled |
| `api.setup-rules.v1` | Setup rules, [http-api-setup-rules-v1](http-api-setup-rules-v1.md) | Registered, advertised only with the verified edge when enabled |
| `api.milestone-details.v1` | Milestone details read, [http-api-milestone-progress-v1](http-api-milestone-progress-v1.md) §2.1 | Registered, advertised only with the verified edge when enabled |
| `api.setup-milestones.v1` | Setup milestones, [http-api-setup-milestones-v1](http-api-setup-milestones-v1.md) | Registered, advertised only with the verified edge when enabled |
| `api.scenes.v1` | Scene commands, [http-api-scenes-v1](http-api-scenes-v1.md) | Registered, advertised only with the verified edge when enabled and scenes with PNG work |
| `api.scene-links.v1` | Scene links, [http-api-overlay-scenes-v1](http-api-overlay-scenes-v1.md) §2.1 | Registered, advertised only with the verified edge when enabled and the page `/overlay/scene` is built into the same release |
| `api.backup-status.v1` | Backup status, [http-api-backups-v1](http-api-backups-v1.md) | Registered, advertised only with the verified edge when enabled |
| `api.backup-settings.v1` | Backup settings, [http-api-backups-v1](http-api-backups-v1.md) §4 | Registered, advertised only with the verified edge when enabled |
| `api.backup-now.v1` | Manual backup, [http-api-backups-v1](http-api-backups-v1.md) §5 | Registered, advertised only with the verified edge when enabled |
| `api.restore-review.v1` | Review after restore, [http-api-restore-v1](http-api-restore-v1.md) | Only in the restricted profile with the verified edge |
| `api.timer-adjustment.v1` | Read and correct the remaining time, [http-api-timer-commands-v1](http-api-timer-commands-v1.md) | Advertised only with the verified edge in ordinary service when both routes and stored replay are enabled |
| `api.credited-support.v1` | [Credited support](http-api-credited-support-v1.md) | Only in ordinary service with the verified edge |
| `api.timer-debt.v1` | [Timer with outstanding time debt](http-api-timer-lifecycle-v1.md) §2.1 | Only in ordinary service with the verified edge and both timer lifecycle and adjustment enabled |
| `api.support-refund.v1` | [Reported refunds](http-api-support-refund-v1.md) | Only in ordinary service with the verified edge |
| `api.rates.v1` | [Exchange rates](http-api-rates-v1.md) | Only in ordinary service with the verified edge |
| `api.review-previews.v1` | [Several contribution previews](http-api-contribution-review-v1.md) | Only in ordinary service with the verified edge |
| `api.live-rules.v1` | [Rules of a running event](http-api-setup-rules-v1.md) §§6–7 | Only in ordinary service with the verified edge, together with `api.setup-rules.v1` |
| `api.setup-trial-kinds.v1` | [Further sample events of the setup trial](http-api-setup-trial-v1.md) §1 | Only in ordinary service with the verified edge, together with `api.setup-trial.v1` |
| `api.own-sessions.v1` | [Own sign-ins](http-api-own-sessions-v1.md) | Only in ordinary service with the verified edge, together with `api.login.v1` |

Supported combinations:

- A server serves the browser pages that were built into its own release and no
  other. In the MVP these are the two overlay pages `/overlay/timer` and
  `/overlay/progress` (GET, `text/html; charset=utf-8`, `Cache-Control: no-store`,
  `X-Content-Type-Options: nosniff`). When built, the scene page `/overlay/scene`
  ([overlay scenes](http-api-overlay-scenes-v1.md)) is one more page of its release, served in
  the same way. A page not built into the release answers
  503/unavailable. Browser management and viewer pages follow with #461 and #984.
  The restricted profile serves no pages or event streams.
- Browser management negotiates before its first other api.v1 request.
- A desktop client negotiates before its first other api.v1 request. On 409 or 422
  it shows the localized explanation and upgrade guidance and sends no operation.
- `docs/compatibility.md` lists each desktop release with the protocol versions and
  capabilities it requires, and the server releases it was checked against. This
  contract defines the wire terms only.

## 7. Examples (acceptance oracles)

Values are hand-authored and synthetic. Bound examples live in the package; the
schema test file holds the valid and invalid cases for every component.

| ID | Input or condition | Required result |
| --- | --- | --- |
| A01 | Offer `["api.v1"]`, required `[]`, api.v1 enabled, empty registry | 200 `{"selected_version":"api.v1","capabilities":[]}` |
| A02 | Offer `["example.v9","api.v1","reference.v1"]` to api.v1 negotiate | 200, `api.v1`; unknown and other-route identifiers skipped |
| A03 | Offer `["reference.v1"]` to api.v1 negotiate | 409/incompatible_version with the upgrade header; no reference selection |
| A04 | Offer `["api.v1"]`, required `["example.unregistered.v1"]` | 422/unsupported_capability with the upgrade header |
| A05 | Offer `["example.v9"]` only | 409/incompatible_version before any capability check |
| A06 | Trusted preference list empty (api.v1 disabled), offer `["api.v1"]` | 409/incompatible_version; no partial support claim |
| A07 | Response capabilities `["example.future.v1"]` received by a client | Valid shape; the client ignores the unknown entry |
| A08 | Request to `/api/v1/unknown` that passes the admission phases before routing (reference §4 phases 1–2) | 404/invalid_primitive, closed envelope |
| A09 | GET `/api/v1/negotiate` | 405/invalid_primitive, `Allow: POST` |
| A10 | Body with a duplicate decoded key | 400/invalid_json; no map overwrite |
| A11 | An extra or missing member, or a JSON-number identifier | 400/invalid_primitive |
| A12 | Body over 4096 bytes, or an array of 17 entries | 413/resource_limit at the first excess (reference §4 phase 4), never a fitting prefix |
| A13 | Present `X-Subathon-CSRF: 2` on public POST | 403/not_authorized |
| A14 | Reference callers: POST `/api/reference/v1/negotiate`, GET `/api/reference/v1/timer` | Unchanged reference behaviour and package |
| A15 | Command with a stale `expected_revision` that the owning family answers with the closed CommonFailure | 409/conflict; that body discloses no current state. A stored-result retry or reviewed typed conflict detail follows the family contract (§5) |
| A16 | Command whose commit outcome is unknown | 503/outcome_unknown; the client reports no confirmed failure, and any retry keeps the same `operation_id`; a family that does not promise this code closes without a reply (§5). Continue after restore takes no operation ID, stores no retry and closes without a reply on an unknown commit. Its sole decision is safe to repeat under [http-api-restore-v1](http-api-restore-v1.md). |
| A17 | Valid correlation `0a1b` on a failing request | Failure body `correlation_id` is `"0a1b"` |
| A18 | Protected route, no credential (`example-token` below stands for a well-formed token) | 401/not_authorized with `WWW-Authenticate: Bearer realm="subathon"` |
| A19 | `Authorization: Bearer example-token` plus an account cookie | 401; no fallback to either form |
| A20 | Account cookie without the marker, or Bearer with an Origin | 403/not_authorized before token crypto or account lookup |
| A21 | Valid session; the route requires freshness; last authentication older than five minutes | 403/not_authorized with `X-Subathon-Reauthenticate: 1` |
| A22 | Command retried with the same `operation_id` after its permission was revoked | 403/not_authorized; no stored result disclosed |
| A23 | Supplier unavailable during session resolution | 503/unavailable, never a fabricated 401 |

## 8. Endpoint-family map

Every HTTP family that the specification requires, with its owning issue and the merged
domain contracts it will describe, followed by the required surfaces that are not api.v1
HTTP families. "None merged" means the family has no merged domain contract yet; it adds
no route until it has. "Partly" names the part still open. Each split issue is a
sub-issue of [#153](https://github.com/Kernol12/subathon-bot-ai/issues/153) CONTRACT-003
and imports §§1–6 unchanged.

| Family | Spec | Owner | Domain contracts | Label |
| --- | --- | --- | --- | --- |
| Envelope, negotiation, command conventions (K1) | §2, API-01/02/03 | #158, this revision | [wire-primitives](wire-primitives-v1.md), [reference-http](reference-http-v1.md) | mvp |
| Account credential transport, authorization results (K2) | §10, AUTH-05/12 | #158, revision 2 | [session-transport](session-transport-v1.md), [session-resolution](session-resolution-v1.md), [effective-permissions-api](effective-permissions-api-v1.md) | mvp |
| Timer editorial commands (K4) and the read for a correction | §4, §10 | #158, [http-api-timer-commands-v1](http-api-timer-commands-v1.md) | [timer-editorial-commands-api](timer-editorial-commands-api-v1.md) | mvp |
| Reference negotiation and timer snapshot | §2, §17 | #555 (merged), #560 runtime | [reference-http](reference-http-v1.md); separate package `reference.v1` | mvp |
| Login, logout, fresh re-authentication | §10 | [#973](https://github.com/Kernol12/subathon-bot-ai/issues/973), [http-api-login-v1](http-api-login-v1.md) | [local-login-authority](local-login-authority-v1.md), [host-auth-continuations](host-auth-continuations-v1.md), [session-lifecycle](session-lifecycle-v1.md); partly: browser cookie sign-in and logout and fresh re-authentication are not part of the MVP (cut under #1303 l.44–45 and decision 973.1, to #973's follow-up) | mvp |
| Owner setup, invitations, registration | §10 | [#974](https://github.com/Kernol12/subathon-bot-ai/issues/974), [http-api-owner-setup-v1](http-api-owner-setup-v1.md) | [guarded-enrollment-recovery](guarded-enrollment-recovery-v1.md), [identity-enrollment](identity-enrollment-v1.md); partly: invitations and registration are not part of the MVP (cut under #1303 S2 and decision 974.1, to #1406) | mvp |
| Recovery and ownership transfer | §10 | [#975](https://github.com/Kernol12/subathon-bot-ai/issues/975) | [guarded-enrollment-recovery](guarded-enrollment-recovery-v1.md); partly: ownership transfer depends on open #255 | after-mvp |
| Sessions, roles, delegation, audit | §10 | [#976](https://github.com/Kernol12/subathon-bot-ai/issues/976), [http-api-own-sessions-v1](http-api-own-sessions-v1.md) | [session-lifecycle](session-lifecycle-v1.md), [effective-permissions-api](effective-permissions-api-v1.md); partly: only one’s own sign-ins. The sign-ins of others, roles, delegation and the history remain open | after-mvp |
| Twitch authorization flows | §10, §14 | [#977](https://github.com/Kernol12/subathon-bot-ai/issues/977), [#1573](https://github.com/Kernol12/subathon-bot-ai/issues/1573), [#1657](https://github.com/Kernol12/subathon-bot-ai/issues/1657), [http-api-twitch-setup-v1](http-api-twitch-setup-v1.md) | [Twitch authorization](twitch-authorization-state-v1.md); partly: a callback route, the bot account and disconnecting remain open | mvp |
| Twitch and StreamElements status | §10, §14 | [#978](https://github.com/Kernol12/subathon-bot-ai/issues/978), [http-api-provider-status-v1](http-api-provider-status-v1.md) | [Setup access](http-api-setup-status-v1.md). Twitch credential entry and linking are in [Twitch setup](http-api-twitch-setup-v1.md). Token entry is in [StreamElements setup](http-api-streamelements-setup-v1.md) ([#1652](https://github.com/Kernol12/subathon-bot-ai/issues/1652)). Removal and recovery reset over HTTP remain open | mvp |
| Other five integrations' setup, credentials, health | §10, §14 | [#979](https://github.com/Kernol12/subathon-bot-ai/issues/979) | None merged | after-mvp |
| Milestone progress and details reads | §8, §10 | [#980](https://github.com/Kernol12/subathon-bot-ai/issues/980), [#1793](https://github.com/Kernol12/subathon-bot-ai/issues/1793), [http-api-milestone-progress-v1](http-api-milestone-progress-v1.md) | [milestone-progression-api](milestone-progression-api-v1.md); the server file (#1305) | mvp |
| Review, reversals, rules, modifiers, milestone editing | §3, §5–§8 | [#1330](https://github.com/Kernol12/subathon-bot-ai/issues/1330), [http-api-contribution-review-v1](http-api-contribution-review-v1.md) | [contribution-review-writer](contribution-review-writer-v1.md), [milestone-progression-api](milestone-progression-api-v1.md), [rule-chain-state](rule-chain-state-v1.md); partly. List, preview, Accept, Reject and reviewed Resume cover one held Twitch contribution or StreamElements tip. List and Resume also cover interrupted first automatic credits of both providers. Contribution review also lets the owner preview and accept a held tip at the recorded rate in force (#1576). The owner may also preview and accept one held tip at a rate entered by hand (#1967). The owner can also list support whose automatic credit stopped with no credit made (#1986). The owner can [list credited support](http-api-credited-support-v1.md) (#2029). The owner can [preview, record and read a refund](http-api-support-refund-v1.md) (#2029). The owner can preview several held contributions in receipt order (#1677). Silent acceptance (#1598) and the desktop command for several decisions (#1677) follow; the integrated path depends on open #294 | after-mvp |
| Timer lifecycle and configuration | §4 | [#988](https://github.com/Kernol12/subathon-bot-ai/issues/988), [http-api-timer-lifecycle-v1](http-api-timer-lifecycle-v1.md) | [timer-lifecycle](timer-lifecycle-v1.md), [pause-policy](pause-policy-v1.md), [time-debt](time-debt-v1.md); partly: the recovery-review decision route is not part of the MVP (cut under decision 988.1 D2, to #988's follow-up) | mvp |
| Operations: backups, key rotation, diagnostics, updates, job queues | §16 | [#989](https://github.com/Kernol12/subathon-bot-ai/issues/989), [#1874](https://github.com/Kernol12/subathon-bot-ai/issues/1874), [#1959](https://github.com/Kernol12/subathon-bot-ai/issues/1959), [#1960](https://github.com/Kernol12/subathon-bot-ai/issues/1960), [http-api-backups-v1](http-api-backups-v1.md) | [Setup sections](sqlite-setup-sections-v1.md). Partly: only the backup status, the backup settings and the manual backup are done | after-mvp |
| Review after restore | §16 | [#1877](https://github.com/Kernol12/subathon-bot-ai/issues/1877), [http-api-restore-v1](http-api-restore-v1.md) | [storage-007-restore-v1](storage-007-restore-v1.md) §8 | after-mvp |
| Setup status | §16 | [#290](https://github.com/Kernol12/subathon-bot-ai/issues/290), [http-api-setup-status-v1](http-api-setup-status-v1.md) | [Timer lifecycle](http-api-timer-lifecycle-v1.md), [permission graph](sqlite-permission-graph-v1.md), server file (#1305) | mvp |
| Setup trial | §16 | [#1527](https://github.com/Kernol12/subathon-bot-ai/issues/1527), [#1680](https://github.com/Kernol12/subathon-bot-ai/issues/1680), [http-api-setup-trial-v1](http-api-setup-trial-v1.md) | [Setup access](http-api-setup-status-v1.md), server file (#1305), rule simulator | mvp |
| Setup time | §4, §16 | [#1716](https://github.com/Kernol12/subathon-bot-ai/issues/1716), [#1678](https://github.com/Kernol12/subathon-bot-ai/issues/1678), [http-api-setup-time-v1](http-api-setup-time-v1.md) | [Setup sections](sqlite-setup-sections-v1.md), server file (#1305) | after-mvp |
| Setup rules | §6, §16 | [#1729](https://github.com/Kernol12/subathon-bot-ai/issues/1729), [#1730](https://github.com/Kernol12/subathon-bot-ai/issues/1730), [#1760](https://github.com/Kernol12/subathon-bot-ai/issues/1760), [#1761](https://github.com/Kernol12/subathon-bot-ai/issues/1761), [#1944](https://github.com/Kernol12/subathon-bot-ai/issues/1944), [http-api-setup-rules-v1](http-api-setup-rules-v1.md) | [Setup sections](sqlite-setup-sections-v1.md), server file (#1305), rule simulator | after-mvp |
| Setup milestones | §8, §16 | [#1834](https://github.com/Kernol12/subathon-bot-ai/issues/1834), [http-api-setup-milestones-v1](http-api-setup-milestones-v1.md) | [Setup sections](sqlite-setup-sections-v1.md), server file (#1305); changes after the Start stay with [#1598](https://github.com/Kernol12/subathon-bot-ai/issues/1598) | after-mvp |
| Stored setup draft and installation settings | §16 | [#990](https://github.com/Kernol12/subathon-bot-ai/issues/990) | None merged | after-mvp |
| Rate configuration and conversion review | §9 | [#981](https://github.com/Kernol12/subathon-bot-ai/issues/981) | [rate-snapshots-api](rate-snapshots-api-v1.md), [exact-retained-valuations](exact-retained-valuations-v1.md), [sqlite-rate-overrides](sqlite-rate-overrides-v1.md). The owner can [choose the source, read status and refresh by hand](http-api-rates-v1.md) (#1927). | after-mvp |
| Overlay credential and published-scene delivery | §11, §13 | [#982](https://github.com/Kernol12/subathon-bot-ai/issues/982), [overlay reads](http-api-overlay-reads-v1.md), [#1649](https://github.com/Kernol12/subathon-bot-ai/issues/1649), [overlay links](http-api-overlay-links-v1.md) | [Overlay grants](overlay-grants-v1.md) for timer, progress and the progress label (#1793). Published scenes, their files and links: [overlay scenes](http-api-overlay-scenes-v1.md) ([#1849](https://github.com/Kernol12/subathon-bot-ai/issues/1849), [#1517](https://github.com/Kernol12/subathon-bot-ai/issues/1517), [#1521](https://github.com/Kernol12/subathon-bot-ai/issues/1521)); the implementation remains open | mvp |
| Publishing, restoring and listing the live revisions of one scene | §11 | [#983](https://github.com/Kernol12/subathon-bot-ai/issues/983) | Scene schemas below, [scene commands](http-api-scenes-v1.md) | after-mvp |
| Scene drafts and revisions, file and font uploads, theme import and export | §11 | [#1185](https://github.com/Kernol12/subathon-bot-ai/issues/1185) | Scene schemas below, [scene-assets-packages](scene-assets-packages-v1.md), [scene commands](http-api-scenes-v1.md) in part. Further editing, uploads and themes remain open | after-mvp |
| Viewer pages, links, statistics, exports | §13 | [#984](https://github.com/Kernol12/subathon-bot-ai/issues/984) | None merged | after-mvp |
| Chat commands and delivery review | §10 | [#985](https://github.com/Kernol12/subathon-bot-ai/issues/985) | None merged | after-mvp |
| User interface preferences | §12 | [#986](https://github.com/Kernol12/subathon-bot-ai/issues/986) | None merged | after-mvp |

The scene families (#982, #983, #1185) use these CONTRACT-008 schema resources by
their `$id`. The package has no `$ref` to them. Its descriptions name `document`, `revision`,
`assets` and `bindings`. These use the common primitives, and `package` is kept for later work:

- `https://schemas.subathon.invalid/scene/v1/document.schema.json`
- `https://schemas.subathon.invalid/scene/v1/revision.schema.json`
- `https://schemas.subathon.invalid/scene/v1/package.schema.json`
- `https://schemas.subathon.invalid/scene/v1/assets.schema.json`
- `https://schemas.subathon.invalid/scene/v1/bindings.schema.json`
- `https://schemas.subathon.invalid/common/v1/wire-primitives.schema.json`

Required surfaces that are not api.v1 HTTP families:

| Surface | Spec | Owner | Why not in api.v1 |
| --- | --- | --- | --- |
| Console issuance of the initial-owner setup code and of the owner-recovery reset | §10 | Server console (`issue_setup`, `issue_console_reset` in [guarded-enrollment-recovery](guarded-enrollment-recovery-v1.md)); network redemption is #974 and #975 | Host-only console issuer scope, never an HTTP route |
| Console Twitch application setup and broadcaster link | §14 | Server console (`server/src/twitch_console.hpp`, #977); the HTTP family is [Twitch setup](http-api-twitch-setup-v1.md) (#1573); the browser callback route and bot or sign-in flows are its `after-mvp` follow-up | Host-only console authority (`twitch-authorization-state-v1.md` §3 "Console authority"), never an HTTP route in the MVP (#1303) |
| Backup restoration | §16 | Server console, while the server is stopped (#989 records it) | No running HTTP server |
| Inbound provider webhooks | §2, §14 | Each integration task | Provider-defined bodies; outside the client OpenAPI document |
| Live state and resynchronization | §2 | CONTRACT-007 [#159](https://github.com/Kernol12/subathon-bot-ai/issues/159) | Separately versioned WebSocket schemas |
| Static web asset delivery | §2 | #284 (overlay pages); #461, #984 later | Not a JSON route; served under §6 Supported combinations |

Gap C1 is decided for overlays (982.1). Each page sends its fragment credential
as a Bearer header on its own GET. Viewer link transport remains open under #984.
AUTH-12 keeps account session tokens out of URLs.

## 9. What this revision does not establish

No running route, server support, client conformance, provider or platform result follows from this document or a
passing schema check. Revision 4 (#980) adds only the milestone progress rows in §6 and §8. Revision 5 (#284) changes
only §6 Supported combinations, the §8 static web asset row and one §1 sentence. The full release scope remains required.
