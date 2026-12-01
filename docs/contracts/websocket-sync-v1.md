# WebSocket synchronization — v1, revision 3

CONTRACT-007 ([#159](https://github.com/Kernol12/subathon-bot-ai/issues/159)), Tier A,
contract stage. Identity `subathon.ws-sync.v1`; selected protocol `ws.v1`. Authority:
specification v0.45 API-01/02/03, §2 (live updates, snapshots, Drogon/Qt bridge),
§10 (execution-time rights, immediate revocation), §11 (read-only overlays). Revision
3 is fix round 1 (I159C-1…16, decisions 159.1–159.8, 159.10). It supplies no schema,
implementation, running endpoint, topic or supported capability.

Imports (file:line at main `63b210a0`). Unchanged unless marked:

- [Common wire v1](wire-primitives-v1.md) §1, §3–§6 (l.32–271);
  [HTTP API v1 R3](http-api-v1.md) §4–§5 (l.95–185), §8 l.289 assigns live state here.
- [Account transport v1 R2](session-transport-v1.md): forms and Origin (§2,
  l.316–387), priority (§3, l.389–436). **Deviation D1** (§2) replaces step 5 at
  `/ws/v1` only, as l.29–34 delegate WebSocket handshake authentication here.
- [Session resolution v1](session-resolution-v1.md) §3 (l.225–247), [session clock
  v1](session-clock-v1.md) l.206, [effective permissions v1](effective-permissions-v1.md) §1, §6.
- [Host lifecycle v1](api-host-lifecycle-v1.md) (§1, l.29–33; §4, l.142–231; §5,
  l.235–249). **Not unchanged**: ws.v1 needs preconditions H1–H5 (§8), owned by
  its compatible growth in API-003, [#1020](https://github.com/Kernol12/subathon-bot-ai/issues/1020).
- [Bounded HTTP foundation v1](bounded-http-foundation-v1.md) §6 (l.1016–1028,
  l.843–845). **Not unchanged**: authenticated Upgrade needs preconditions F1–F3
  (§8), owned by its revision, [#1021](https://github.com/Kernol12/subathon-bot-ai/issues/1021).
- [Native WebSocket profile v1](native-websocket-profile-v1.md) (limits l.140–154,
  codes l.102–107, Close §3) and its [boundary](native-websocket-boundary-v1.md)
  (`try_send`/`start_close`, l.385–402). ws.v1 sits on top and changes neither.

## 1. Scope and roles

ws.v1 carries projections of authoritative state and no domain command; commands
stay on api.v1 HTTP (a later ws command reuses http-api §5). IO checks each client
message's envelope (§3) and submits it as a bounded command to the authoritative Qt
queue (H3), where sessions, permissions, snapshots and updates are resolved. IO never
reads state or SQL; the queue never waits for the network (host l.32).
Overlay and viewer links: not covered; owned by C1 (#982/#984).

## 2. Connection, Upgrade and credentials

The endpoint is `GET /ws/v1` on the native-profile listener, exact path, no query.
The server selects no subprotocol and no extension (native profile §2). Before 101:

1. Foundation §6 checks (l.1018–1028), with its statuses: target, query, Protocol
   field and malformed handshake get the fixed 66-byte 400 then close; Host length
   257 gets 431. These stand until #1021 defines others (F1).
2. session-transport §3 steps 1–4 and 6, purpose protected_access, with step 5
   replaced by D1. Results map through the http-api §4.1 table (431, 400, 401, 403,
   503) with the closed CommonFailure body. Needs F2.

**D1, step 5 at `/ws/v1`.** Checked before token crypto or session lookup:

| Form | Accepted only when | Otherwise |
| --- | --- | --- |
| Browser (account cookie) | Exactly one Origin, byte-equal to a configured public origin (scheme, host, port), and no `X-Subathon-CSRF` field | 403 origin_or_csrf_rejected: Origin missing, repeated, `null`, list or different; or marker present |
| Desktop (Bearer) | Unchanged: no Origin and no marker | 403 origin_or_csrf_rejected |

Browser WebSockets cannot send the marker (session-transport l.29–31) but always
send an Origin that page scripts cannot set ([RFC 6455 §4.1, §10.2](https://www.rfc-editor.org/rfc/rfc6455.html#section-10.2)).
A cookie Upgrade with the marker is refused: no browser sends it, and disjoint forms
leave no alternative to choose (session-transport l.342–343). Public origins are
installation configuration, never derived from Host or `X-Forwarded-*`; Origin is
used only as the admitted edge delivers it (session-transport §1.1), and forwarded
fields are trusted only from configured proxies (spec l.530). Whether a desktop
library can set Authorization and omit Origin is a desktop task gate. A missing
credential is 401: only account principals are admitted.

**Connection record.** At 101 IO moves the prepared digest, credential mode and
ingress-policy revision once, in a bounded registration command (H3), into a record
the queue owns, and wipes its copy; IO keeps only the connection handle. The record
is never serialized, logged or sent. The queue destroys it on IO's close report or
at the stop fence, whichever is first. Each turn building a message for the
connection re-resolves the session from it under session-transport l.426–427: "At
authoritative execution, require the SAME current ingress-policy revision; otherwise
reject503/unavailable and retry only a fresh actual client request". A changed
revision closes 4503.

## 3. Messages

Each message is one Text WebSocket message holding one closed JSON object (wire §6):
no BOM, duplicate key or JSON number; counters are Unsigned64 strings. Binary closes
1003. A client message over 4096 bytes, depth 4 or 64 members and elements in total
closes 1009, checked before decoding; `params` of a topic that is not enabled is
scanned within these bounds but not decoded.

| Client `type` | Other members (all required) | Meaning |
| --- | --- | --- |
| `hello` | `versions`: 1–16 unique ProtocolIdentifiers; `required_capabilities`: 0–16 unique CapabilityIdentifiers | First and only once |
| `subscribe` | `subscription`: SubscriptionId; `topic`: CapabilityIdentifier; `params`: object pinned by the topic (`{}` when none) | Open a subscription |
| `unsubscribe` | `subscription` | End it |
| `resync` | `subscription` | Ask for a fresh snapshot |

SubscriptionId is OpaqueBytes, 1–16 decoded bytes, chosen by the client, unique
among the connection's active subscriptions.

| Server `type` | Other members (all required) |
| --- | --- |
| `welcome` | `selected_version`: `ws.v1`; `capabilities`: 0–64 unique CapabilityIdentifiers |
| `snapshot` | `subscription`, `seq`, `reason` (§4), `data`: the topic's snapshot projection |
| `update` | `subscription`, `seq`, `data`: the topic's update projection |
| `ended` | `subscription`, `seq`, `reason`: `unsubscribed` or a CommonFailure code from §6 |
| `error` | `failure`: CommonFailure, `correlation_id` null. Only before Close 4401, 4409, 4422 or 4503 (§7) |

A server message is at most 1048576 bytes. `hello`, `error` and the §7 codes are
version-independent, so any ws server can refuse a later client with
incompatible_version. ws.v1 sends no upgrade guidance; on 4409 or 4422 the client
shows its localized text as for `/api/v1/negotiate` (http-api §3).

Each topic's owning feature pins `params`, both `data` shapes, its byte bound within
1048576 bytes, its read permission and its projection classes (§5). The topic
registry is empty; a feature adds a topic only in its own reviewed revision, as
http-api §6 registers capabilities. A topic identifier is also its capability
identifier, listed in `welcome` only once implemented and enabled. There is no
paging: a projection over its bound gets `ended` resource_limit, never truncation.

## 4. Hello, snapshot cut and ordered updates

**Hello.** `hello` comes first, within 5000 ms of 101 in the host elapsed domain
(host l.163), else Close 4408; another first message closes 4400. The server picks
the first entry of `[ws.v1]` that the client offers (wire §5). Order: envelope,
version (4409), required capabilities (4422), session resolution (4401 or 4503),
then `welcome`. Client messages run in received order (H3), so a `subscribe` sent
after `hello` runs after `welcome`. A second `hello` closes 4400.

**Sequence.** Each subscription has its own `seq`. Its first server message is `1`
and every later one adds exactly 1, never reused or reset within the subscription.
A new subscription, also one with a SubscriptionId reused after `ended`, starts at
`1`. A message that would take `seq` 18446744073709551615 is replaced by `ended`
resource_limit with that `seq`.

**Snapshot cut.** A snapshot is built in one queue turn from exactly the commits
whose normal completion the queue observed before that turn; provisional or
unknown-outcome state is never projected (ARCHITECTURE "Thread and transaction boundary").

**Updates.** In the turn that observes a commit's normal completion, the queue
builds one `update` per subscription whose projection changed, in commit order, so
each visible change is in the snapshot or exactly one later update. Updates `k+1..n`
applied to snapshot `k` equal the projection at update `n`. An invisible commit
produces no message and no `seq` step.

All server messages of one connection go from the queue to IO as push leases
(H1) through one FIFO (H2), and on the wire in that order.

**Snapshot reasons.** `subscribed`, `resync`, `authority_changed` (§5), `stream_reset`
(a server-side discontinuity such as restoration that updates cannot carry).

**Gaps and reconnects.** A client that receives a `seq` other than its last plus 1,
or an update it cannot apply, discards that subscription's state, ignores its
updates and sends `resync`. A `snapshot` always replaces the client's state. There
is no replay and no client cursor: a reconnecting client subscribes again and gets a
new snapshot (spec l.65). A `subscribe` with any extra member, such as a cursor from
an earlier connection, closes 4400. Earlier-connection state is stale until then.

## 5. Authorization, revocation and private projections

- **Current at production.** The queue resolves the session and the topic's read
  permission in the same turn that builds each `snapshot`, `update` or `ended`. An
  open connection, earlier `welcome` or active subscription grants nothing.
- **Revocation step.** In the queue turn that observes a commit which revokes a
  session, disables an account, changes a session, account or installation epoch,
  or rotates a token, the queue checks every connection whose record resolves to an
  affected session or account. For each one no longer current it builds nothing
  more, revokes its push leases not yet admitted to native output (H1), sends
  `error` not_authorized and Close 4401, all in that turn. Its record is then inert.
- **Session expiry.** The queue arms a wake (H5) for the session's expiry, as a
  hint only: the elapsed domain is not session time (host l.168–170). On wake it
  re-resolves with the trusted session clock (session-clock l.206): expired →
  `error` not_authorized and Close 4401; not yet expired → re-arm; clock
  unavailable → Close 4503. No ws.v1 operation requires fresh authentication.
- **Read permission denied** for one subscription: `ended` not_authorized in the
  turn that observes the permission commit; the connection stays.
- **Projection narrowed** but permitted: `snapshot` `authority_changed` in that
  same turn, before any later update. The client drops the private data it held.
- **Projection classes.** Each subscriber's projection is built from its own current
  authority, never a superset for clients to filter; a serialized message is shared
  only between subscriptions whose projections are identical by construction.
- **No disclosure in failures.** `ended` and `error` carry only the codes of §6.
  `not_authorized` does not tell denied, nonexistent or revoked apart (wire l.263,
  effective-permissions l.284). Permission explanations are never sent.

**Output admitted before the revocation step (159.8, 159.10).** No frame is built or
admitted to native after that step. Output admitted before it holds only earlier
state (session-resolution l.246–247) and may drain behind Close 4401, bounded by at
most 1048590 bytes per connection (§7) and the 1000 ms Close deadline that
`start_close` latches (boundary l.385–398); then the connection is force-closed.

## 6. Failures

| Scope | Condition | Result |
| --- | --- | --- |
| Subscription | Topic unknown, not enabled, or disabled at runtime | `ended` unsupported_capability |
| Subscription | Read permission denied or unknown | `ended` not_authorized |
| Subscription | `params` invalid for the topic | `ended` invalid_primitive |
| Subscription | More than 16 active; snapshot or update over its bound; `seq` exhausted (§4) | `ended` resource_limit |
| Subscription | Committed state not established; writer unavailable; permission facts invalid or result inability (http-api l.137–138) | `ended` unavailable |
| Subscription | `unsubscribe` or `resync` for an id that is not active | Ignored, no reply |
| Connection | `subscribe` with an already active SubscriptionId; any other client-message failure | Close 4400 invalid_primitive; Close per §7 |

An `ended` before any snapshot has `seq` `1`. Nothing follows `ended`.

## 7. Close, slow subscribers and shutdown

The client closes with 1000. Server codes, all in the native accepted set (native
profile l.102–107); the reason is the word shown, or empty:

| Code | Reason | When |
| --- | --- | --- |
| echo | per native | Reply to a client Close: echo per native profile §3 (l.112–118) |
| 1001 | empty | Host stop |
| 1002, 1007 | per native | Framing or UTF-8 failure |
| 1003 | empty | Binary message |
| 1009 | empty | Client message over its §3 bounds, or native resource refusal |
| 4400 | `invalid_json` or `invalid_primitive` | Bad JSON or envelope, message order, duplicate hello or active SubscriptionId |
| 4401 | `not_authorized` | Session not current (§5) |
| 4408 | empty | No `hello` within 5000 ms |
| 4409 | `incompatible_version` | No mutual version |
| 4413 | `resource_limit` | A built message did not reach native admission; association budget full |
| 4422 | `unsupported_capability` | Required capability not enabled |
| 4503 | `unavailable` | Session supplier or trusted clock unavailable, or ingress-policy revision changed |

`error` precedes Close only for 4401, 4409, 4422 and 4503, when output admits it.

**Slow subscribers (bound).** Commits never wait for a subscriber. A built message
must reach native admission within these numbers (H4): at most 8 push leases and
client commands outstanding per connection, 128 associations and 8388608 lease
bytes in total, 1048590 pending output bytes per connection (native profile
l.149), and the host handoff deadline of 5000 ms (host l.152). Any built message
that does not reach native admission ends the connection: a refused reservation,
a refused `try_send`, handoff expiry, a lease revoked other than by §5's revocation
step (which closes 4401), or an elapsed-time failure.
The server sends no later message on it and closes 4413. It never blocks the queue
or skips a message while the stream continues. The client reconnects into snapshots.

**Closes and races.** After a peer Close the native profile sends no data (native
profile l.63, l.80–81); `try_send` refuses later messages, which are dropped. IO
reports the close; the queue removes the subscriptions, destroys the record and
cancels waiting commands (host §4). After a server Close starts, nothing more is
admitted (boundary l.385–395). No message is retried, and handoff never proves receipt.

**Shutdown.** No queue turn after the host stop fence (host §5) builds a message or
runs a client command; the queue destroys every record. Messages handed to IO before
the fence drain within the 5000 ms stop deadline, then IO starts Close 1001 (1000 ms
Close deadline); remaining peers are force-closed at the stop deadline.

**Client reaction.** Reconnect with bounded backoff after 1001, 4408, 4413, 4503 or
loss without Close. After 4401, one fresh Upgrade with the current credential; user
action only if it gets 401 or 403. 4409 and 4422 need user action.

## 8. Preconditions owned elsewhere

| ID | Precondition | Owner |
| --- | --- | --- |
| H1 | Server-initiated, uncorrelated push lease for queue-built messages, revocable by the queue | #1020 |
| H2 | One FIFO per connection from the queue to IO, kept on the wire | #1020 |
| H3 | Each connection's client commands, including registration, run in received order | #1020 |
| H4 | Push leases charged against the 128 associations, 8 per connection and 8388608 lease bytes | #1020 |
| H5 | A queue wake facility for the expiry hint of §5 | #1020 |
| F1 | Foundation §6 statuses for `/ws/v1`, or its revised ones | #1021 |
| F2 | Projection of Cookie, Authorization, Origin and `X-Subathon-CSRF` at `/ws/v1` through an owned session-transport ingress source with its own budget | #1021 |
| F3 | At `/ws/v1` an extension offer is declined, not refused: the response omits `Sec-WebSocket-Extensions` (RFC 6455 §9.1); today l.1022–1023 refuse it. Whether browsers send one is unverified; ws.v1 depends on neither | #1021 |

They block only the implementation stage of #159.

## 9. Examples (acceptance oracles)

Hand-authored, not executed; `example.*` names are synthetic. Topic `example.timer.v1`
has `data` `{"remaining_ms":"<Unsigned64>"}` (full replacement) and read permission
`example.read`. `C→` client, `S→` server; `"type":` omitted; rows are in order.

| ID | Condition and trace | Required result |
| --- | --- | --- |
| S01 | Desktop Upgrade with valid Bearer, no Origin → 101. C→ hello `["ws.v1"]`, `[]`. S→ welcome `ws.v1`, `["example.timer.v1"]`. C→ subscribe `"0a"`, `example.timer.v1`, `{}`. Commit A (60000) observed before the subscribe turn, then B (59000), then C (58000) | S→ snapshot `0a` seq `1` subscribed `{"remaining_ms":"60000"}`; update seq `2` `59000`; update seq `3` `58000`. A is in the snapshot only; B and C each in one update |
| S02 | As S01; commit D is observed in the turn just before the subscribe turn | D is in the snapshot and produces no update for `0a` |
| S03 | Client has seq `2`; it receives seq `4` (seq `3` lost by a client fault) | Client discards `0a` state, ignores updates, sends resync `0a`. Server sends snapshot seq `n` resync, `n` the next seq after all messages already queued; client resumes at `n+1` |
| S04 | Connection lost after seq `3` = `58000`. New connection, hello, subscribe `0a` | New subscription: snapshot seq `1` subscribed with the current value. The old `58000` and seq `3` are stale and never sent |
| S05 | C→ subscribe with an extra member `"after":"3"` | Close 4400 `invalid_primitive`, no `error`, no snapshot |
| S06 | Subscribed as S01 at seq `2`; update seq `3` handed off, not yet admitted. Commit R revokes the session; then commit E (57000) | In the turn observing R: seq `3` lease revoked, error not_authorized, Close 4401. No message carries E |
| S23 | Update seq `2` (700 bytes) admitted to native and still pending when the revocation step for commit R runs | No new frame is admitted; seq `2` (pre-R state) may drain, then Close 4401 within 1000 ms of `start_close`, else force-close |
| S07 | Two subscribers of a topic with a private `note` field; commit P removes X's permission to see `note` but keeps `example.read`; commit F changes `note` and the public value | X: snapshot `authority_changed` without `note` in P's turn, then an update with the public value only. Y: one update with both fields for F. X never receives F's `note` |
| S08 | Commit removes `example.read` from X | X: `ended` `not_authorized` at the next seq; connection and other subscriptions stay |
| S09 | Queue hands update seq `5` to IO; the client's Close 1000 is received first | Native echoes Close 1000; `try_send` refuses seq `5`, dropped; on IO's report the queue removes `0a` and destroys the record. Later commits build nothing here |
| S10 | Update seq `6` handed off before the stop fence; the commit for seq `7` is observed after the fence | Seq `7` is never built. Seq `6` may drain, then Close 1001; or Close only if transport fails first. Neither proves receipt |
| S11 | Native output holds 1048000 pending bytes; the next update needs 700 bytes | 1048700 > 1048590: update dropped, Close 4413; the commit is unaffected; nothing later sent |
| S12 | Update seq `4` handed off; IO does not admit it within 5000 ms (lease expires) | Seq `4` dropped, Close 4413; seq `5` is never sent, so no silent gap |
| S13 | C→ hello `["ws.v2"]` | S→ error `incompatible_version`; Close 4409. No session resolution, no welcome |
| S14 | C→ hello `["ws.v1"]`, required `["example.future.v1"]` (not enabled) | S→ error `unsupported_capability`; Close 4422, after version selection, before session resolution |
| S15 | After welcome, C→ subscribe `"0b"` to `example.future.v1` (not enabled) | S→ ended `0b` seq `1` `unsupported_capability`; connection stays |
| S16 | C→ subscribe `"0a"` while `0a` is active | Close 4400 `invalid_primitive`; no `ended` for `0a` |
| S17 | Browser Upgrade with valid cookie and: no Origin; Origin `null`; Origin `https://evil.invalid`; matching Origin plus `X-Subathon-CSRF: 1` | Each 403/not_authorized before 101, token crypto or session lookup |
| S18 | Upgrade with Bearer and an account cookie; Upgrade with no credential | 401/not_authorized with `WWW-Authenticate: Bearer realm="subathon"`, no fallback; 401 |
| S19 | 101, then subscribe before hello; separately, nothing for 5000 ms | Close 4400 `invalid_primitive`; Close 4408 |
| S20 | Expiry wake fires; trusted clock: (a) at or after `expires`; (b) before it (clock slewed); (c) unavailable | (a) error not_authorized, Close 4401; (b) re-arm, nothing sent; (c) error unavailable, Close 4503 |
| S21 | Ingress-policy revision changes after 101; next turn building for the connection | error unavailable, Close 4503; client reconnects with a fresh Upgrade |
| S22 | Routine token rotation; connection closed 4401 | Client tries one fresh Upgrade with the new token: 101 and new snapshots, no user prompt |

## 10. Open questions and follow-ups

Decisions 159.1–159.8 and 159.10 are applied (D1, §1–§5, §7, §8); none stays open. Follow-ups:
`schemas/websocket/v1/` before clients or generated code; API-001/003/016 test-first
gates. Nothing here is implemented, run or verified. Full release scope remains.
