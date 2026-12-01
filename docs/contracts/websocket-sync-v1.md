# WebSocket synchronization — v1, revision 5

CONTRACT-007 ([#159](https://github.com/Kernol12/subathon-bot-ai/issues/159)), Tier A,
contract stage. Identity `subathon.ws-sync.v1`; selected protocol `ws.v1`. Authority:
specification v0.45 API-01/02/03, §2 (live updates, snapshots, Drogon/Qt bridge),
§10 (execution-time rights, immediate revocation), §11 (read-only overlays). Revision
5 applies 159.11–159.12 to Codex fix round 1 (V159C-1…6, I159C-1…16, 159.1–159.10).
It supplies no schema, implementation, running endpoint, topic or supported capability.

Imports (file:line at main `63b210a0`), unchanged unless marked:
[common wire v1](wire-primitives-v1.md) §1, §3–§6; [HTTP API v1 R3](http-api-v1.md)
§4–§5, §8 l.289 (live state is owned here); [session resolution v1](session-resolution-v1.md)
§3; [session clock v1](session-clock-v1.md) l.206; [effective permissions
v1](effective-permissions-v1.md) §1, §6; [native WebSocket profile v1](native-websocket-profile-v1.md)
and its [boundary](native-websocket-boundary-v1.md), which ws.v1 sits on and changes not.
[Account transport v1 R2](session-transport-v1.md) §2–§3: **deviation D1** (§2)
replaces step 5 at `/ws/v1` only, as l.29–34 delegate this here. **Not unchanged**:
[host lifecycle v1](api-host-lifecycle-v1.md) needs H1–H6 (§8, API-003,
[#1020](https://github.com/Kernol12/subathon-bot-ai/issues/1020)); [bounded HTTP
foundation v1](bounded-http-foundation-v1.md) §6 needs F1–F4 (§8, [#1021](https://github.com/Kernol12/subathon-bot-ai/issues/1021)).

## 1. Scope and roles

ws.v1 carries projections of authoritative state and no domain command; commands
stay on api.v1 HTTP (a later ws command reuses http-api §5). IO checks each client
message's envelope (§3) and submits it as a bounded command to the authoritative Qt
queue (H3), where sessions, permissions, snapshots and updates are resolved. IO never
reads state or SQL; the queue never waits for the network (host l.32). Overlay
and viewer links: not covered; owned by C1 (#982/#984).

## 2. Connection, Upgrade and credentials

The endpoint is `GET /ws/v1` on the native-profile listener, exact path, no query.
The server selects no subprotocol and no extension (native profile §2). Before 101:

1. Foundation §6 checks (l.1018–1028), with its statuses: target, query, Protocol
   field and malformed handshake get the fixed 66-byte 400 then close; Host length
   257 gets 431. These stand until #1021 defines others (F1).
2. session-transport §3 steps 1–4 and 6, purpose protected_access, with step 5
   replaced by D1, giving a prepared digest (F2).
3. **Registration.** IO keeps the Upgrade incomplete (native incomplete-upgrade
   slot and deadline, F4) and submits one bounded registration command (H3) with
   the digest, credential mode and ingress-policy revision. The queue requires the
   same current revision and resolves the current session (session-transport
   l.426–433). Success creates the connection record and IO answers 101; otherwise
   no record exists and IO answers the http-api §4.1 status (401, 403 or 503).

Steps 2–3 use the http-api §4.1 table and CommonFailure body; a missing credential
is 401 (only account principals).

**D1, step 5 at `/ws/v1`.** Checked before token crypto or session lookup:

| Form | Accepted only when | Otherwise |
| --- | --- | --- |
| Browser (account cookie) | Exactly one Origin, byte-equal to a configured public origin (scheme, host, port), and no `X-Subathon-CSRF` field | 403 origin_or_csrf_rejected: Origin missing, repeated, `null`, list or different; or marker present |
| Desktop (Bearer) | Unchanged: no Origin and no marker | 403 origin_or_csrf_rejected |

Browsers cannot send the marker (session-transport l.29–31) but always send an
Origin that scripts cannot set ([RFC 6455 §4.1, §10.2](https://www.rfc-editor.org/rfc/rfc6455.html#section-10.2)); a cookie Upgrade with the
marker is no browser form and is refused (session-transport l.342–343). Public
origins are configuration, never derived from Host or `X-Forwarded-*`; Origin is
used as the admitted edge delivers it (§1.1 there), trusting forwarded fields only
from configured proxies (spec l.530). Desktop Authorization/no-Origin is a desktop gate.

**Connection record.** Owned by the queue: digest, credential mode, ingress-policy
revision and the `installation_ref`, `account_ref` and `session_ref` resolved at
registration. IO wipes its digest once registration returns and keeps only the
handle. Never serialized, logged or sent. The refs only select connections for §5's
revocation step; authority comes from re-resolving the digest. If IO abandons an
Upgrade after submitting (peer gone, deadline, stop), a bounded abandon behind the
registration (H3) destroys any record; a late result is inert. IO's close report or
the stop fence also destroys it. Each turn building a message re-resolves from it
under session-transport l.426–427: "At authoritative execution, require the SAME
current ingress-policy revision; otherwise reject503/unavailable and retry only a
fresh actual client request". A changed revision closes 4503.

## 3. Messages

Each message is one Text WebSocket message holding one closed JSON object (wire §6):
no BOM, duplicate key or JSON number; counters are Unsigned64 strings.

**Client profile.** At most 4096 bytes, depth 4, 64 members and elements in total,
and 1024 bytes per string value; identifiers are at most 64 bytes (wire §5). IO
materializes at most the envelope members; `params` stays the original bounded
bytes, passed to the topic decoder only for an enabled topic. Failure priority:
native frame failures (native profile §2); Binary → 1003; over 4096 bytes → 1009
before scanning; then one left-to-right scan in which the first failure wins, a
bound excess → 1009 and a syntax, encoding or duplicate-key failure → 4400
`invalid_json`; then shape and primitives → 4400 `invalid_primitive`.

| Client `type` | Other members (all required) | Meaning |
| --- | --- | --- |
| `hello` | `versions`: 1–16 unique ProtocolIdentifiers; `required_capabilities`: 0–16 unique CapabilityIdentifiers | First and only once |
| `subscribe` | `subscription`: SubscriptionId; `topic`: CapabilityIdentifier; `params`: object pinned by the topic (`{}` when none) | Open a subscription |
| `unsubscribe` | `subscription` | End it |
| `resync` | `subscription` | Ask for a fresh snapshot |

SubscriptionId: client-chosen OpaqueBytes, 1–16 bytes, unique among active ones.

| Server `type` | Other members (all required) |
| --- | --- |
| `welcome` | `selected_version`: `ws.v1`; `capabilities`: 0–64 unique CapabilityIdentifiers |
| `snapshot` | `subscription`, `seq`, `reason` (§4), `data`: the topic's snapshot projection |
| `update` | `subscription`, `seq`, `data`: the topic's update projection |
| `ended` | `subscription`, `seq`, `reason`: `unsubscribed` or a CommonFailure code from §6 |
| `error` | `failure`: CommonFailure, `correlation_id` null |

**`error` rule.** At most one `error` per connection, only during hello, immediately
before Close 4409, 4422 or 4503, and only if admitted to native output like any
message: the queue queues it ahead of the close request, and IO latches the fence on
reaching that request. Every other Close, including 4401 and a later 4503, has none.

**Server profile.** A server message is at most 1048576 wire bytes. Each topic's
owning feature pins `params`, both `data` shapes with their depth, item and string
bounds, a byte bound within 1048576, its read permission and projection classes
(§5). The queue projects a message's encoded size before allocating it; over the
bound gives `ended` resource_limit, never truncation or paging. The topic registry
is empty; a feature adds a topic only in its own reviewed revision, as http-api §6
registers capabilities. A topic identifier is also its capability identifier,
listed in `welcome` only once implemented and enabled.

`hello`, `error` and §7 codes are version-independent. ws.v1 sends no upgrade
guidance; on 4409 or 4422 the client shows its text as for `/api/v1/negotiate`.

## 4. Hello, snapshot cut and ordered updates

**Hello.** `hello` comes first, within 5000 ms of 101 in the host elapsed domain
(host l.163), else Close 4408; another first message closes 4400. The server picks
the first entry of `[ws.v1]` that the client offers (wire §5). Order: envelope,
version (4409), required capabilities (4422), session resolution (4401 or 4503),
then `welcome`. Client messages run in received order (H3), so a `subscribe` sent
after `hello` runs after `welcome`. A second `hello` closes 4400.

**Sequence.** Each subscription has its own `seq`. On the wire its first message is
`1` and each later one adds exactly 1, with no gap or repeat; §5 fences keep this.
A new subscription, also one with a SubscriptionId reused after `ended`, starts at
`1`. A message that would take `seq` 18446744073709551615 is replaced by `ended`
resource_limit with that `seq`.

**Snapshot cut.** One queue turn, exactly the commits whose normal completion was
observed before it; never provisional or unknown-outcome state (ARCHITECTURE).

**Updates.** In the turn that observes a commit's normal completion, the queue
builds one `update` per subscription whose projection changed, in commit order, so
each visible change is in the snapshot or exactly one later update. Updates `k+1..n`
applied to snapshot `k` equal the projection at update `n`. An invisible commit
produces no message and no `seq` step. A fresh snapshot may repeat earlier values.

All server messages and close requests of one connection go from the queue to IO
as push leases (H1) through one FIFO (H2), and on the wire in that order.

**Snapshot reasons.** `subscribed`, `resync`, `authority_changed` (§5), `stream_reset`
(a discontinuity such as restoration).

**Gaps and reconnects.** On a `seq` other than last plus 1, or an update it cannot
apply, the client discards that subscription's state, ignores updates and sends
`resync`; a `snapshot` always replaces state. No replay or client cursor: a
reconnecting client subscribes again for a new snapshot (spec l.65); an extra
`subscribe` member such as a cursor closes 4400.

## 5. Admission fence, authorization and revocation

**Admission fence (H6).** Each connection has a fence shared by the queue and IO: a
`closed` latch with its cause, and per subscription a `generation` and the last
admitted `seq`. Every lease carries its subscription, generation and `seq`. IO's
admission (check fence, `try_send`, record `seq`) and every queue fence change are
mutually exclusive, short, nonblocking sections that never wait on the network or
SQL. IO admits a lease only if the latch is open, its generation is current and its
`seq` is the last admitted plus 1. A lease that fails only these checks is refused
silently, even if its IO callback was already in flight: no 4413, no wire output.

- **Current at production.** Session and read permission are resolved in the turn
  building each `snapshot`, `update` or `ended`; nothing earlier grants anything.
- **Revocation step.** In the queue turn that observes a commit which revokes a
  session, disables an account, changes a session, account or installation epoch,
  or rotates a token, the queue checks every connection whose record refs match the
  affected installation, account or session. For each one that no longer resolves
  it latches the fence closed with cause 4401, builds nothing more, and queues a
  close request (H2). Wire order: output admitted before the latch, then Close 4401,
  with no `error`. IO starts Close 4401 when it reaches the request, and force-closes
  if it has not started it within the 5000 ms handoff deadline (host l.152).
- **Session expiry.** The queue arms a wake (H5) for the session's expiry, as a
  hint only: the elapsed domain is not session time (host l.168–170). On wake it
  re-resolves with the trusted session clock (session-clock l.206): expired → the
  revocation step's latch and Close 4401; not yet expired → re-arm; clock
  unavailable → latch and Close 4503. No ws.v1 operation requires fresh authentication.
- **Permission reduced.** In the turn that observes a commit narrowing or removing a
  subscriber's read permission, the queue bumps that subscription's generation and
  reads its last admitted `seq` k in one fence section, so its unadmitted leases are
  revoked. It then builds `snapshot` `authority_changed` (still permitted) or
  `ended` not_authorized (denied) at `seq` k+1. Other subscriptions are untouched.
  The client drops the private data it held.
- **Exposure bound (159.8, 159.10, 159.12).** No frame is built or admitted after
  the step. Output admitted before it holds only earlier state (session-resolution
  l.246–247): at most 1048590 bytes per connection (§7) for at most 1000 ms. After a
  revocation it drains before Close 4401 until the 1000 ms Close deadline that
  `start_close` latches (boundary l.385–398), then force-close. After a permission
  reduction it precedes the replacement on the wire; the fence section records the
  output mark, and the queue arms an H5 wake 1000 ms later that sends a check
  through H2. If output before the mark is still pending then, IO latches 4413
  (§7) and the client re-snapshots under its new permissions.
- **Projection classes.** Built per subscriber from current authority, never a
  superset to filter; shared only where projections are identical by construction.
- **No disclosure in failures.** `ended` and `error` carry only the codes of §6.
  `not_authorized` does not tell denied, nonexistent or revoked apart (wire l.263,
  effective-permissions l.284). Permission explanations are never sent.

## 6. Failures

| Scope | Condition | Result |
| --- | --- | --- |
| Subscription | Topic unknown, not enabled, or disabled at runtime | `ended` unsupported_capability |
| Subscription | Read permission denied or unknown | `ended` not_authorized |
| Subscription | `params` invalid for the topic | `ended` invalid_primitive |
| Subscription | More than 16 active; snapshot or update over its bound; `seq` exhausted (§4) | `ended` resource_limit |
| Subscription | Committed state not established; writer unavailable; permission facts invalid or result inability (http-api l.137–138) | `ended` unavailable |
| Subscription | `unsubscribe` or `resync` for an id that is not active | Ignored, no reply |
| Connection | `subscribe` with an already active SubscriptionId | Close 4400 invalid_primitive |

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
| 4413 | `resource_limit` | A current lease missed native admission; association budget full; pre-downgrade output not drained in 1000 ms (§5) |
| 4422 | `unsupported_capability` | Required capability not enabled |
| 4503 | `unavailable` | Session supplier or trusted clock unavailable, or ingress-policy revision changed |

**Terminal cause.** The first cause latched on the fence wins; later causes add no
Close, no 4413 and no `error`. Causes observed in the same fence section rank:
peer Close or transport failure (native rules only, no extra Close); host stop
(1001); a requested close (4401, 4503, 4400, 4408, 4409, 4422); 4413.
Transport failure sends no Close at all.

**Slow subscribers (bound).** Commits never wait for a subscriber. A current lease
(open latch, current generation) must reach native admission within: at most 8
push leases and client commands outstanding per connection, 128 associations and
8388608 lease bytes in total (H4), 1048590 pending output bytes per connection
(native profile l.149), and the 5000 ms handoff deadline (host l.152). If a current
lease misses admission through a refused reservation, a refused `try_send`, handoff
expiry or an elapsed-time failure, IO latches cause 4413, starts Close 4413 and
sends nothing later. The queue is never blocked and no message is skipped while
the stream continues. The client reconnects into snapshots.

**Closes and races.** After a peer Close no data is sent (native profile l.63,
l.80–81); IO latches it, refusing queued leases silently, and reports it. The queue
removes subscriptions, destroys the record and cancels waiting commands (host §4).
No message is retried; handoff never proves receipt.

**Shutdown.** At the host stop fence (host §5) the queue builds no message, runs no
client command, destroys every record and latches every fence with cause 1001, so
only output admitted before it can still be sent. IO starts Close 1001 in its first
turn after that, and at the latest 3500 ms after the fence, so the 1000 ms Close
deadline ends with a 500 ms margin before the 5000 ms stop deadline, when remaining
peers are force-closed.

**Client reaction.** Bounded backoff after 1001, 4408, 4413, 4503 or loss without
Close; 4409 and 4422 need user action. After 4401 a client that sees the Upgrade's
HTTP status (desktop) tries one fresh Upgrade with its current credential: 401 or
403 needs user action, 503 backs off. A browser cannot see that status
([WHATWG](https://websockets.spec.whatwg.org/#feedback-from-the-protocol)); after
4401 or a failed Upgrade it makes one authorized same-origin request to the
current-session route (B1): not authenticated needs sign-in, otherwise backoff.

## 8. Preconditions owned elsewhere (they block only #159's implementation stage)

| ID | Precondition | Owner |
| --- | --- | --- |
| H1 | Server-initiated, uncorrelated push lease for queue-built messages and close requests | #1020 |
| H2 | One FIFO per connection from the queue to IO, kept on the wire | #1020 |
| H3 | Each connection's commands, including registration and abandon, run in received order | #1020 |
| H4 | Push leases charged against the 128 associations, 8 per connection and 8388608 lease bytes | #1020 |
| H5 | A queue wake facility for the expiry hint of §5 | #1020 |
| H6 | The per-connection admission fence of §5, shared by queue and IO | #1020 |
| F1 | Foundation §6 statuses for `/ws/v1`, or its revised ones | #1021 |
| F2 | Projection of Cookie, Authorization, Origin and `X-Subathon-CSRF` at `/ws/v1` through an owned session-transport ingress source with its own budget | #1021 |
| F3 | At `/ws/v1` an extension offer is declined, not refused: the response omits `Sec-WebSocket-Extensions` (RFC 6455 §9.1); today l.1022–1023 refuse it. Whether browsers send one is unverified; ws.v1 depends on neither | #1021 |
| F4 | An incomplete Upgrade waits for the asynchronous registration result within its native deadline, instead of the synchronous handshake | #1021 |
| B1 | A read-only same-origin current-session status route for browser 4401 recovery, adding no authorization semantics. None exists at `63b210a0` (http-api §1, §8) | #976 (159.11) |

## 9. Examples and follow-ups

Examples S01–S27 are in the PR #1019 body (`docs/AGENT_WORKFLOW.md` "Contracts").
Decisions 159.1–159.12 are applied. Follow-ups: `schemas/websocket/v1/`; API-001/003/016
test-first gates. Nothing is implemented, run or verified. Full release scope remains.
