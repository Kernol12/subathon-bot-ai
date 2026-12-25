# WebSocket synchronization — v1, revision 10

CONTRACT-007 ([#159](https://github.com/Kernol12/subathon-bot-ai/issues/159)), Tier A,
contract stage. Identity `subathon.ws-sync.v1`; selected protocol `ws.v1`. Authority:
specification v0.45 API-01/02/03, §2 (live updates, snapshots, Drogon/Qt bridge),
§10 (execution-time rights, immediate revocation), §11 (read-only overlays).
Rulings: #159 decisions 159.1–159.16, owner "159 round 6", 1020.1–1020.3, 1020.7; history in PR #1019.
It supplies no schema, implementation, running endpoint, topic or capability.

Imports (file:line at main `63b210a0`), unchanged unless marked:
[common wire v1](wire-primitives-v1.md) §1, §3–§6; [HTTP API v1 R3](http-api-v1.md)
§4–§5, §8 l.289 (live state is owned here); [session resolution v1](session-resolution-v1.md)
§3; [session clock v1](session-clock-v1.md) l.206; [effective permissions
v1](effective-permissions-v1.md) §1, §6; [native WebSocket profile v1](native-websocket-profile-v1.md)
and its [boundary](native-websocket-boundary-v1.md), which ws.v1 sits on, except below.
[Account transport v1 R2](session-transport-v1.md) §2–§3: **deviation D1** (§2)
replaces step 5 at `/ws/v1` only, as l.29–34 delegate this here. **Not unchanged**:
[host lifecycle v1](api-host-lifecycle-v1.md) needs H1–H6 (§8, API-003,
[#1020](https://github.com/Kernol12/subathon-bot-ai/issues/1020)); [bounded HTTP
foundation v1](bounded-http-foundation-v1.md) §6 needs F1–F4 (§8, [#1021](https://github.com/Kernol12/subathon-bot-ai/issues/1021)).
Not unchanged: native profile §3 l.79–81 and boundary l.396–398 at D (N1, owner [#1023](https://github.com/Kernol12/subathon-bot-ai/issues/1023)).
H7 is the host promise of Correction 1 (API-040, #1020, at main `eb45a7ec`): §1.3–§1.9 in [part 1](https://github.com/Kernol12/subathon-bot-ai/blob/eb45a7ec3ed9e81a7c56c818d37af46ad525429d/docs/contracts/api-host-lifecycle-v1-corrections.md), §1.17 in [part 2](https://github.com/Kernol12/subathon-bot-ai/blob/eb45a7ec3ed9e81a7c56c818d37af46ad525429d/docs/contracts/api-host-lifecycle-v1-corrections-2.md).

## 1. Scope and roles

ws.v1 carries projections of authoritative state and no domain command; commands
stay on api.v1 HTTP (a later ws command reuses http-api §5). IO checks each client
message's envelope (§3) and submits it as a bounded command to the authoritative Qt
queue (H3), where sessions, permissions, snapshots and updates are resolved. IO never
reads state or SQL; the queue never waits for the network (host l.32). Overlay
and viewer links: not covered; owned by C1 (#982/#984).

**Terms.** A lease is a queue-built message given to IO: *handed off* once IO has
it, *admitted* once native `try_send` accepts it. A *subscription lease* carries a
subscription and `seq`; a *connection lease* (`welcome`) carries neither. A *latch*
is a connection's terminal cause, set once in its fence (§5).

## 2. Connection, Upgrade and credentials

The endpoint is `GET /ws/v1` on the native-profile listener, exact path, no query.
The server selects no subprotocol and no extension (native profile §2). Before 101:

1. Foundation §6 checks (l.1018–1028), with its statuses: target, query, Protocol
   field, an Extensions field until F3, and malformed handshake get the fixed
   66-byte 400 then close; Host length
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
| Browser (account cookie) | Exactly one Origin, byte-equal to session-transport's `configured_origin` (l.363; scheme, host, port), and no `X-Subathon-CSRF` field | 403 origin_or_csrf_rejected: Origin missing, repeated, `null`, list or different; or marker present |
| Desktop (Bearer) | Unchanged: no Origin and no marker | 403 origin_or_csrf_rejected |

Browsers cannot send the marker (session-transport l.29–31) but always send an
Origin that scripts cannot set ([RFC 6455 §4.1, §10.2](https://www.rfc-editor.org/rfc/rfc6455.html#section-10.2)); a cookie Upgrade with the
marker is no browser form and is refused (session-transport l.342–343).
`configured_origin` is configuration, never derived from Host or `X-Forwarded-*`;
Origin is used as the admitted edge delivers it (§1.1 there), trusting forwarded
fields only from configured proxies (spec l.530). Whether a desktop client sends
Authorization and omits Origin is the API-001/003 desktop handshake gate.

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

**`error` rule.** At most one `error` per connection, only as the diagnostic of a
hello failure latched as 4409, 4422 or 4503 (§5). On the latch IO tries once to
admit it ahead of the Close; if that fails it is dropped silently and the latched
Close is still sent, never 4413. Every other Close, including 4401, has none.

**Server profile.** At most 1048576 wire bytes per message. Each topic's feature
pins `params`, both `data` shapes with depth, item and string bounds, a byte bound,
its read permission and projection classes (§5). Encoded size is projected before
allocation; over the bound gives `ended` resource_limit, never truncation or paging.
The registry is empty; a feature adds its topic in its own reviewed revision (as
http-api §6). A topic is also a capability, listed in `welcome` once enabled.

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
`1` and each later one adds exactly 1, with no gap or repeat.
A new subscription, also one with a SubscriptionId reused after `ended`, starts at
`1`. A message that would take `seq` 18446744073709551615 is replaced by `ended`
resource_limit with that `seq`.

**Snapshot cut.** One queue turn, exactly the commits whose normal completion was
observed before it; never provisional or unknown-outcome state (ARCHITECTURE).

**Updates.** In the turn that observes a commit's normal completion, the queue builds, per
subscription whose projection changed and in commit order, exactly one message at the next `seq`:
an `update`, or instead, only when the topic's pinned update shape cannot express the change, a
`snapshot` `stream_reset` with the projection after that commit. So each visible change is in the
snapshot or exactly one later message; messages `k+1..n` applied to snapshot `k`, each snapshot
replacing state, equal the projection at message `n`. An invisible commit produces no message and
no `seq` step. A fresh snapshot may repeat earlier values. **Snapshot reasons:** `subscribed`,
`resync`, `stream_reset`; every snapshot replaces the client's state.

Server messages of one connection go from the queue to IO as push leases (H1)
through one FIFO (H2), and on the wire in that order. Terminal requests are not
leases; they travel by the fence (§5).

**Gaps and reconnects.** On a `seq` other than last plus 1, or an unusable update,
the client discards that subscription's state, sends `resync` and ignores its
updates until the next `snapshot`, which always replaces state. No replay or
cursor: reconnecting means a new snapshot (spec l.65); an extra `subscribe` member
such as a cursor closes 4400.

## 5. Admission fence, authorization and revocation

**Admission fence (H6).** Each connection has a fence shared by queue and IO,
changed only in short, mutually exclusive, nonblocking sections that never wait on
the network or SQL. It holds a terminal latch (cause, optional diagnostic) and a
cutoff D, absent until an authority fence sets it. IO admits a lease (`try_send`)
only while the latch is open; a subscription lease must also carry the next `seq`.
A terminal request is a latch set by the queue or IO, which wakes IO (H6), not a
lease. A lease refused by the fence is dropped silently, even with its IO callback
in flight: no 4413, no wire output.

**Authority fence (159.10, 159.13).** In the queue turn that observes a commit that makes a
connection's session not current (revocation, expiry, §5 below) or reduces a read permission or a
projection-class right of one of its subscriptions, one fence section latches the cause if none is
latched, so a Close starts or is kept, and sets D = min(D, step + 1000 ms) in the host elapsed
domain (host l.163). D only moves earlier. The Close code follows the terminal-cause precedence
(§7), never D. A started Close is never sent twice. Nothing is built for the connection after it.

**Cutoff at D (H7; Correction 1 §1.9, §1.17).** IO checks `now < D` immediately before each
handoff of bytes to the kernel, and wakes at D. At its first check or wake at or after D, a frame
(application or Close, also a peer echo) partly handed to the kernel makes IO abort (reset).
Otherwise IO discards all unsent application output, admitted or not, and exactly one outcome
follows: an eligible Close (native Close state permits it; ours or the echo not yet handed off at
all, or the latched cause's) is handed off once, from the frame boundary, as the **Close exception
(CX)**, the only frame after D, a partial write continuing that frame; a Close already fully handed
off is not sent again and native teardown follows; with neither, IO aborts. **Limitation:** bytes
the kernel accepted before D may drain, also while IO is starved, and the host promises no OS
scheduling (host §5), so a write after a passed check may still reach the kernel after D (1020.1).
The native Close deadline awaits the reply.

- **Current at production.** Session and read permission are resolved in the turn
  building each `snapshot`, `update` or `ended`; nothing earlier grants anything.
- **Revocation step.** In the queue turn that observes a commit which revokes a
  session, disables an account, changes a session, account or installation epoch,
  or rotates a token, the queue checks every connection whose record refs match the
  affected installation, account or session. Each one that no longer resolves gets
  an authority fence with cause 4401, and each one whose resolution is unavailable
  an authority fence with 4503, both with no `error`; IO starts the Close on its
  first turn, behind admitted output.
- **Session expiry.** The queue arms a wake (H5) for the session's expiry, as a
  hint only: the elapsed domain is not session time (host l.168–170). On wake it
  re-resolves with the trusted session clock (session-clock l.206): expired → an
  authority fence with 4401; not yet expired → re-arm; clock unavailable → an
  authority fence with 4503. No ws.v1 operation requires fresh authentication.
- **Permission reduced.** A commit that reduces a read permission or a
  projection-class right of one of its subscriptions gives the connection an
  authority fence with cause 4413 (159.13). The client reconnects and re-snapshots
  under its new permissions (spec l.65).
- **Exposure bound (159.8, 159.10, 159.13).** No application output is built or admitted after an
  authority fence, and none passes IO's handoff check at or after D, at most 1000 ms after the
  earliest fence step; the only later frame is CX. Output admitted before it holds only earlier
  state (session-resolution l.246–247), at most 1048590 bytes (§7); kernel-accepted bytes drain
  under the H7 limitation. The 5000 ms handoff and native Close deadlines never extend D.
- **Projection classes.** Per subscriber from current authority, never a superset.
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
| echo | per native | Reply to a client Close: echo per native profile §3 (l.112–118); at D, per §5 (a partly handed-off echo aborts) |
| 1001 | empty | Host stop |
| 1002, 1007 | per native | Framing or UTF-8 failure |
| 1003 | empty | Binary message |
| 1009 | empty | Client message over its §3 bounds, or native resource refusal |
| 4400 | `invalid_json` or `invalid_primitive` | Bad JSON or envelope, message order, duplicate hello or active SubscriptionId |
| 4401 | `not_authorized` | Session not current (§5) |
| 4408 | empty | No `hello` within 5000 ms |
| 4409 | `incompatible_version` | No mutual version |
| 4413 | `resource_limit` | A current lease missed native admission; a client command refused at submission (association budget full) or cancelled before it runs; read permission reduced (§5, 159.13) |
| 4422 | `unsupported_capability` | Required capability not enabled |
| 4503 | `unavailable` | Session supplier or trusted clock unavailable, or ingress-policy revision changed |

**Terminal cause.** The first latched cause wins; later ones add no Close, 4413 or
`error`. Same-section rank: peer Close or transport failure (native rules, no Close
of ours after transport failure); stop (1001); a requested close; 4413.

**Slow subscribers (bound).** Commits never wait for a subscriber. A current lease (open latch)
must reach native admission within: at most 8 push leases and client commands outstanding per
connection, 128 associations and 8388608 lease bytes in total (H4), 1048590 pending output bytes
per connection (native profile l.149), and the 5000 ms handoff deadline (host l.152). If a current
lease misses admission through a refused reservation, a refused `try_send`, handoff expiry or an
elapsed-time failure, IO latches cause 4413, starts Close 4413 and sends nothing later. The queue
is never blocked and no message is skipped while the stream continues. The client reconnects into
snapshots. Close 4413 is also the ordered Close ws.v1 supplies at host start for cause `missed`
(Correction 1 §1.8, 1020.3).

**Closes and races.** After a peer Close no data is sent (native profile l.63,
l.80–81); IO latches it and reports it, and the queue removes subscriptions, the
record and waiting commands (host §4). Nothing is retried; handoff proves no receipt.

**Shutdown.** At the host stop fence (host §5) the queue builds no message, runs no
client command, destroys every record and latches every fence with 1001. IO starts Close 1001
on its first turn after the wake at the fence (Correction 1 §1.8), which the host does not bound
in time (host §5). Under normal scheduling that is by 3500 ms after the fence, so the 1000 ms Close
deadline ends 500 ms before the 5000 ms stop deadline force-closes remaining peers, Close or not.

**Client reaction.** Backoff after 1001, 4408, 4413, 4503 or loss: first retry after
1000 ms, doubling to at most 60000 ms, reset after a `welcome`. 4409 and 4422 need
the user. After 4401 a desktop client, which sees HTTP status, tries one fresh
Upgrade: 401 or 403 needs the user, 503 backs off. A browser cannot ([WHATWG](https://websockets.spec.whatwg.org/#feedback-from-the-protocol));
after 4401 or a failed Upgrade it asks the B1 route once: unauthenticated → sign-in;
session still current → reconnect with backoff; B1 failed or unavailable → back off
as after 4503. 4400, 1002, 1003, 1007 and 1009 are client defects: the client
reports the defect and does not reconnect automatically.

## 8. Preconditions, examples and follow-ups

Preconditions H1–H7, F1–F4, B1 and N1 are in [websocket-sync-v1-preconditions.md](websocket-sync-v1-preconditions.md);
they block only #159's implementation stage. Examples S01–S31 are in the PR #1019 body
(`docs/AGENT_WORKFLOW.md` "Contracts"). Follow-ups: `schemas/websocket/v1/`; API-001/003/016
test-first gates. Nothing is implemented or verified; full scope remains.
