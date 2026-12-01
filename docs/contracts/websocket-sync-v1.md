# WebSocket synchronization — v1, revision 1

CONTRACT-007 ([#159](https://github.com/Kernol12/subathon-bot-ai/issues/159)), Tier A,
contract stage. Identity `subathon.ws-sync.v1`; selected protocol `ws.v1`. Authority:
specification v0.45 API-01, API-02, API-03, §2 (live updates, snapshots, Drogon/Qt
bridge), §10 (execution-time rights, revocable sessions) and §11 (read-only overlay
scope). This document defines wire messages and required behaviour. It supplies no
schema file, implementation, running endpoint, topic or supported capability.

Imports, all unchanged (file:line at main `63b210a0`):

- [Common wire v1](wire-primitives-v1.md): primitives (§1, l.32–42), presence states
  (§3, l.141–157), correlation and revisions (§4), version and capability rules
  (§5, l.192–215), finite profiles and CommonFailure (§6, l.224–271).
- [HTTP API v1 R3](http-api-v1.md): failure statuses (§4, l.95–108), account
  credential results (§4.1, l.127–138), command conventions (§5, l.161–185). §8
  l.289 assigns live state and resynchronization to this contract.
- [Account transport v1 R2](session-transport-v1.md): credential forms and Origin
  (§2, l.316–387) and priority (§3, l.389–436). l.29–34 leave WebSocket handshake
  authentication and message-time authority to this contract.
- [Session resolution v1](session-resolution-v1.md) §3 (l.240–247) and
  [effective permissions v1](effective-permissions-v1.md) §1 (l.35–39), §6 (l.284–298).
- [Host lifecycle v1](api-host-lifecycle-v1.md): owners (§1, l.29–33), bridge limits
  and elapsed domain (§4, l.142–163), stop order (§5, l.235–249).
- [Native WebSocket profile v1](native-websocket-profile-v1.md) (framing, Close, limits
  l.140–154, codes l.102–107) and its [boundary](native-websocket-boundary-v1.md)
  (`try_send`/`start_close`, l.385–402). ws.v1 sits on top and changes neither.

## 1. Scope and roles

ws.v1 carries server-to-client projections of authoritative state and has no domain
command. Commands and configuration stay on api.v1 HTTP; a later ws revision that
adds one reuses http-api §5 unchanged.

IO validates the envelope of each client message (§3) and submits it as a bounded
owned command to the authoritative Qt queue under the host association budgets
(host §4 l.145–146). Session resolution, permission checks, snapshots and updates
all run on that queue. IO never reads state or SQL, and the queue never waits for a
network callback (host l.32).

## 2. Connection, Upgrade and credentials

The endpoint is `GET /ws/v1` on the native-profile listener, exact path, no query.
The server selects no subprotocol and negotiates no extension (native profile §2).
Before `101 Switching Protocols`, IO checks in this order and refuses with a bounded
non-101 response carrying the closed CommonFailure body of http-api §4:

1. The native and listener handshake checks (their own contracts).
2. Path other than exactly `/ws/v1`, or any query: 404/invalid_primitive.
   A `Sec-WebSocket-Protocol` field: 400/invalid_primitive.
3. session-transport §3 steps 1–6 with purpose protected_access, mapped by the
   http-api §4.1 table: 431, 400, 401, 403 or 503.

Credential forms (session-transport §2), with one substitution for browsers:

| Client | Upgrade must carry | Must not carry |
| --- | --- | --- |
| Desktop | One `Authorization: Bearer` field | Origin, `X-Subathon-CSRF`, account cookie |
| Browser management | One `__Host-subathon_session` cookie and exactly one Origin equal to configured_origin | Authorization |

Browsers cannot set the `X-Subathon-CSRF` marker on a WebSocket handshake
(session-transport l.29–31). For ws.v1 the browser form therefore replaces the
marker with a mandatory exact Origin match, the server-side Origin check of
[RFC 6455 §10.2](https://www.rfc-editor.org/rfc/rfc6455.html#section-10.2). An absent
Origin with a cookie is 403, never treated as same-origin. This substitution applies
only to `/ws/v1` and is open question Q1. Whether a desktop client library can set
the Authorization field on its handshake is a desktop task gate, not established here.

Revision 1 admits only account principals. A missing credential is 401. Overlay and
viewer link credentials are not account credentials (http-api l.158–159) and are
not accepted until gap C1 (#982, #984) is decided; see Q2.

After 101, IO keeps the prepared digest, credential mode and ingress-policy revision
as private connection state for the connection's lifetime. It is never sent, logged
or accepted from a message. Every queue execution for the connection re-resolves the
session from that digest and requires the same current ingress-policy revision
(session-transport l.426–436); a changed revision closes 4503 (§7). See Q8.

## 3. Messages

Every message is one complete Text WebSocket message holding one JSON object (wire
§6): UTF-8, no BOM, no duplicate keys, closed members. All counters are Unsigned64
strings; no JSON number appears. A Binary message closes 1003. A client message over
4096 bytes closes 1009. Client messages:

| `type` | Other members (all required) | Meaning |
| --- | --- | --- |
| `hello` | `versions`: 1–16 unique ProtocolIdentifiers; `required_capabilities`: 0–16 unique CapabilityIdentifiers | First and only once |
| `subscribe` | `subscription`: SubscriptionId; `topic`: CapabilityIdentifier; `params`: object pinned by the topic (`{}` when none) | Open a subscription |
| `unsubscribe` | `subscription` | End it |
| `resync` | `subscription` | Ask for a fresh snapshot |

SubscriptionId is OpaqueBytes, 1–16 decoded bytes, chosen by the client, unique
among the connection's active subscriptions. Server messages:

| `type` | Other members (all required) |
| --- | --- |
| `welcome` | `selected_version`: `ws.v1`; `capabilities`: 0–64 unique CapabilityIdentifiers |
| `snapshot` | `subscription`, `seq`, `reason` (§4), `data`: the topic's snapshot projection |
| `update` | `subscription`, `seq`, `data`: the topic's update projection |
| `ended` | `subscription`, `seq`, `reason`: `unsubscribed` or a CommonFailure code from §6 |
| `error` | `failure`: CommonFailure with `correlation_id` null. Sent at most once, just before a 4xxx Close |

A server message is at most 1048576 bytes, the native message bound. The `hello` and
`error` shapes and the §7 close codes are version-independent: a later ws version
keeps them, so any ws server can refuse any later client with incompatible_version.

Each topic's owning family pins `params`, both `data` shapes, its byte bound within
1048576, the read permission it requires and its projection classes (§5). The
topic registry is empty in this revision; a family adds a topic only through its own
reviewed revision, exactly as http-api §6 registers capabilities. A topic identifier
is also its capability identifier and appears in `welcome` only once implemented
and enabled.

## 4. Hello, snapshot cut and ordered updates

**Hello.** The client sends `hello` first, within 5000 ms of 101 in the host elapsed
domain (host §4 l.163); otherwise Close 4408. Any other first message closes 4400.
The server selects the first entry of its preference list `[ws.v1]` that the client
offers (wire §5). Order: envelope, then version (4409), then required capabilities
(4422), then current session resolution (4401 or 4503). Only then is `welcome` sent.
A `subscribe` sent after `hello` runs after `welcome`; a second `hello` closes 4400.

**Sequence.** Each subscription has its own `seq`. Its first server message is `1`
and every later message for it adds exactly 1. `seq` is never reused or reset within
a subscription and has no meaning outside it. A new subscription, including one with
a reused SubscriptionId after `ended`, starts again at `1`.

**Snapshot cut.** The queue builds a snapshot in one queue turn from committed state
only: every commit whose normal work completion the queue has observed before that
turn is in it, and no other. Provisional, active-transaction and unknown-outcome
state is never projected (ARCHITECTURE "Thread and transaction boundary").

**Updates.** A commit affects a stream at the queue turn in which its normal
completion is observed. In that turn the queue projects one `update` for each
subscription whose current projection changed, in commit order. Each visible change
is thus in the snapshot or in exactly one later update, never both, never neither. Applying updates `k+1..n` in order to snapshot `k` must equal the projection
at the turn of update `n`; the family's update shape must make this true. A commit
that changes nothing a subscriber may see produces no message and no `seq` step.

**Order.** All server messages of one connection pass from the queue to IO through
one FIFO and go on the wire in that order. Host §4 promises no ordering of request
replies (l.231); ws.v1 requires it for its own messages (Q5).

**Snapshot reasons.** `subscribed` (answer to subscribe), `resync` (answer to
resync), `authority_changed` (§5) and `stream_reset` (server-side discontinuity,
such as restoration or projection rebuild, where updates cannot carry the change).

**Gaps and reconnects.** A client that receives a `seq` other than its last plus 1,
or an update it cannot apply, discards that subscription's state, ignores its
`update` messages and sends `resync`. A `snapshot` always replaces the client's
state. There is no replay and no client cursor in v1: a reconnecting client
subscribes again and receives a new snapshot (Q3). A client never sends a cursor or
revision from an earlier connection; a `subscribe` with any extra member closes 4400.
State held from an earlier connection is stale until that snapshot arrives.

## 5. Authorization, revocation and private projections

- **Current at production.** The queue resolves the session and the topic's read
  permission in the same turn that builds each `snapshot`, `update` or `ended`. A
  message built in a turn ordered after a revocation commit is never built for the
  revoked principal (session-resolution l.240–247). An open connection, an earlier
  `welcome` or an active subscription grants nothing.
- **Session no longer current** (missing, revoked, expired, account disabled, epoch
  change, token rotation): in that turn every subscription of the connection stops,
  the server sends `error` not_authorized and Close 4401. A queue deadline at the
  session's `expires` instant does the same for an idle connection. No ws.v1
  operation requires fresh authentication.
- **Read permission denied** for one subscription: `ended` with `not_authorized` in
  the same turn as the permission commit; the connection stays.
- **Projection narrowed** but still permitted: `snapshot` with `authority_changed`,
  in the same turn as the commit, before any later update. The client replaces its
  state and drops the private data it held.
- **Projection classes.** A topic declares each class it serves, for example public
  and permission-scoped. The queue builds each subscriber's projection from that
  subscriber's current authority. It never sends a superset for clients to filter,
  and shares one serialized message only between subscriptions whose projections are
  identical by construction.
- **No disclosure in failures.** `ended` and `error` carry only the codes of §6.
  `not_authorized` does not tell denied, nonexistent or revoked apart (wire l.263,
  effective-permissions l.284). Permission explanations are never sent on ws.v1.

Messages handed to IO before a revocation turn may still reach the wire; they hold
only state ordered before it. Nothing committed after it reaches that principal.

## 6. Failures

| Scope | Condition | Result |
| --- | --- | --- |
| Subscription | Topic unknown, not enabled, or disabled at runtime | `ended` unsupported_capability |
| Subscription | Read permission denied or unknown | `ended` not_authorized |
| Subscription | `params` invalid for the topic | `ended` invalid_primitive |
| Subscription | SubscriptionId already active; more than 16 active | `ended` invalid_primitive; `ended` resource_limit |
| Subscription | Snapshot over the topic or message bound | `ended` resource_limit |
| Subscription | Committed state not established; writer unavailable; permission facts invalid or result inability (http-api l.137–138) | `ended` unavailable |
| Subscription | `unsubscribe` or `resync` for an id that is not active | Ignored, no reply |
| Connection | Any other client-message failure | Close per §7 |

An `ended` before any snapshot has `seq` `1`. Nothing follows `ended`.

## 7. Close, slow subscribers and shutdown

The client closes with 1000. The server uses these codes, all in the native accepted
set (native profile l.102–107). The reason is the code word shown, or empty.

| Code | Reason | When |
| --- | --- | --- |
| 1000 | empty | Reply to a client Close (native profile §3) |
| 1001 | empty | Host stop (§7 below) |
| 1002, 1007 | per native | Framing or UTF-8 failure (native profile) |
| 1003 | empty | Binary message |
| 1009 | empty | Client message over 4096 bytes, or native resource refusal |
| 4400 | `invalid_json` or `invalid_primitive` | Bad JSON, envelope, message order or duplicate hello |
| 4401 | `not_authorized` | Session not current (§5) |
| 4408 | empty | No `hello` within 5000 ms |
| 4409 | `incompatible_version` | No mutual version |
| 4413 | `resource_limit` | Slow subscriber, or connection association budget full |
| 4422 | `unsupported_capability` | Required capability not enabled |
| 4503 | `unavailable` | Session supplier unavailable, or ingress-policy revision changed |

For 4401, 4409, 4422 and 4503 `error` precedes Close when output admits it.

**Slow subscribers.** Commits never wait for a subscriber. Each message reserves
bridge response capacity (host §4) and then native output admission (`try_send`,
pending output 1048590 bytes per connection, native profile l.149). If either
refuses, the server drops that message, sends no later message on the connection
and closes 4413. It never blocks the queue, grows a list or skips a message while
continuing the stream. The client reconnects and gets snapshots (Q4).

**Client close and races.** After a peer Close, the native profile sends no data
(native profile l.63, l.80–81). Messages the queue built before it learned of the
close are refused by `try_send` and dropped. IO reports the close to the queue as a
bounded command; the queue removes the connection's subscriptions and cancels its
waiting sync-control commands (host §4). An update is never retried on another
connection. Delivery to IO or the kernel is never proof of receipt.

**Server close.** After any server Close starts, no message is admitted (boundary
l.385–395); admitted output goes first, so a client may see a last update or not.

**Shutdown.** At the host stop fence (host §5) the queue builds no new ws.v1
message and admits no sync-control command. Messages already handed to IO may drain
within the stop network deadline (5000 ms); IO starts Close 1001 behind them under
the native 1000 ms Close deadline, and remaining peers are force-closed at the stop
deadline. A client treats 1001, loss without Close and 4503 as reconnectable with its
own bounded backoff, and 4401, 4409 and 4422 as needing user action.

## 8. Examples (acceptance oracles)

Hand-authored, not executed; `example.*` names are synthetic (wire l.219–220).
Topic `example.timer.v1` has `data` `{"remaining_ms":"<Unsigned64>"}` in both
shapes (full replacement) and read permission `example.read`. `C→` client, `S→` server.
JSON is abbreviated by omitting `"type":` keys; each row's messages are in order.

| ID | Condition and trace | Required result |
| --- | --- | --- |
| S01 | Desktop Upgrade with valid Bearer, no Origin → 101. C→ hello `versions:["ws.v1"]`, `required_capabilities:[]`. S→ welcome `ws.v1`, caps `["example.timer.v1"]`. C→ subscribe `"0a"`, `example.timer.v1`, `{}`. Commits A (remaining 60000) observed before the subscribe turn, then B (59000), then C (58000) | S→ snapshot `0a` seq `1` subscribed `{"remaining_ms":"60000"}`; update seq `2` `59000`; update seq `3` `58000`. A is in the snapshot only; B and C each in one update |
| S02 | As S01; commit D is observed in the same queue turn that is ordered just before the subscribe turn | D is in the snapshot and produces no update for `0a` |
| S03 | Client has seq `2`; it receives seq `4` (seq `3` lost by a client fault) | Client discards `0a` state, ignores updates, sends resync `0a`. Server sends snapshot seq `n` resync, where `n` is the next seq after all messages already queued; client applies it and resumes at `n+1` |
| S04 | Connection lost after seq `3` = `58000`. New connection, hello, subscribe `0a` | New subscription: snapshot seq `1` subscribed with the current value. The old `58000` and seq `3` are stale and never sent to the server |
| S05 | C→ subscribe with an extra member `"after":"3"` | Close 4400 `invalid_primitive`; no snapshot |
| S06 | Subscribed as S01 at seq `2`. Commit R revokes the session; then commit E (57000) | In R's turn: error not_authorized, Close 4401. No message carries E. An update built before R and already handed to IO may still arrive before Close |
| S07 | Two subscribers of a synthetic topic with a private `note` field; commit P removes subscriber X's permission to see `note` but keeps `example.read`; commit F changes `note` and the public value | X: snapshot `authority_changed` without `note` in P's turn, then an update with the public value only. Y (still permitted): one update with both fields for F. X never receives F's `note` |
| S08 | Commit removes `example.read` from X | X: `ended` `not_authorized` at the next seq; connection stays; other subscriptions continue |
| S09 | Queue hands update seq `5` to IO; the client's Close 1000 is received first | Native replies Close 1000, `try_send` refuses seq `5` as closed, it is dropped; queue removes `0a` on IO's report. Later commits build nothing for this connection |
| S10 | Host stop while update seq `6` is admitted to native output and seq `7` is being built | Seq `7` is never built after the fence. Client receives seq `6` then Close 1001, or Close 1001 only if transport fails first. Neither proves receipt |
| S11 | Native output holds 1048000 pending bytes; the next update needs 700 bytes | Update dropped, Close 4413 `resource_limit`; the commit is unaffected; no later message on this connection |
| S12 | C→ hello `versions:["ws.v2"]` | S→ error `incompatible_version`; Close 4409. No session resolution, no welcome |
| S13 | C→ hello `versions:["ws.v1"]`, `required_capabilities:["example.future.v1"]` (not enabled) | S→ error `unsupported_capability`; Close 4422. Version selection succeeded first; no session resolution |
| S14 | After welcome, C→ subscribe `"0b"` to `example.future.v1` (not enabled) | S→ ended `0b` seq `1` `unsupported_capability`; connection and other subscriptions stay |
| S15 | Browser Upgrade with valid cookie and no Origin; same with Origin `https://evil.invalid` | Both 403/not_authorized before 101, before token crypto or account lookup |
| S16 | Upgrade with Bearer and an account cookie | 401/not_authorized, `WWW-Authenticate: Bearer realm="subathon"`; no fallback |
| S17 | Upgrade with no credential | 401; v1 has no anonymous or link principal |
| S18 | 101, then subscribe before hello; separately, nothing for 5000 ms | Close 4400 `invalid_primitive`; Close 4408 |
| S19 | Binary message `82 81 …`; Text message of 4097 bytes | Close 1003; Close 1009 |
| S20 | Session `expires` passes while the connection is idle | Queue deadline in the host elapsed domain fires: error not_authorized, Close 4401 |
| S21 | Ingress-policy revision changes after 101; next queue execution for the connection | error unavailable, Close 4503; the client reconnects with a fresh Upgrade |

## 9. Open questions

| ID | Question | Options | Recommendation |
| --- | --- | --- | --- |
| Q1 | Browser handshake CSRF defense | (a) exact Origin instead of the marker (§2); (b) a single-use ticket from a new HTTP route, sent in the first message; (c) both | (a): no new route or secret; Origin is mandatory on browser handshakes (RFC 6455 §4.1). Tier A review must confirm |
| Q2 | Overlay and viewer link principals | (a) wait for gap C1 (#982, #984) and add a `link` principal in revision 2; (b) define link credentials here | (a). RENDER-003 (#451, mvp) needs overlay access, so C1 must be decided before RENDER-003 starts |
| Q3 | Replay after reconnect | (a) always a fresh snapshot; (b) bounded replay log with cursor | (a): simpler, no retention; projections fit 1 MiB |
| Q4 | Slow subscriber | (a) close 4413 and reconnect; (b) pause the subscription and send a fresh snapshot after drain | (a): needs no drain signal from IO to the queue |
| Q5 | Per-connection FIFO from queue to wire | Required here; host §4 promises no reply order | API-003 provides one FIFO per ws connection |
| Q6 | Topic projection over 1048576 bytes | (a) the family keeps it within the bound; (b) a paging scheme here | (a), until a family shows a need |
| Q7 | Initial topics for the MVP | Register here; or in each family's revision | Each family (timer #988, milestones #980, overlay #982) in its own revision |
| Q8 | Keeping the prepared digest for the connection lifetime | (a) as §2, with re-resolution on every queue execution; (b) re-authenticate periodically in-band | (a); the connection is the request. Tier A review must confirm against session-transport l.426–427 |

## 10. Follow-ups and limits of this revision

`schemas/websocket/` holds only a planning README; the JSON Schema package
(`schemas/websocket/v1/`) is follow-up work before clients or generated code.
Authenticated Upgrade on the native listener, Caddy routing, queue/IO ordering,
privacy enforcement and performance remain API-001, API-003 and API-016 test-first
gates. Nothing here is implemented, run or verified. Full release scope remains.
