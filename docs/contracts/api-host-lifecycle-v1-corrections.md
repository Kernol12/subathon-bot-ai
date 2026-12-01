# Authoritative API host lifecycle v1: corrections

Corrects [`api-host-lifecycle-v1.md`](api-host-lifecycle-v1.md) (APICONTRACT-001,
identity `subathon.api-host-lifecycle.v1`, unchanged). That file is at the 300-line
limit, so every numbered correction goes here, in order. A correction governs the
sentences it quotes; all other base text, the [boundary](api-host-lifecycle-boundary-v1.md),
the [listeners](api-host-listeners-v1.md) and the [native profile](native-websocket-profile-v1.md)
and its [boundary](native-websocket-boundary-v1.md) stay binding unchanged; §1.9
depends on #1023 for its native changes.

## Correction 1 (API-040, #1020): ordered connections

Base main `963e48ae`. Filed under advisor 159.5 (I159C-3, I159C-5) for
[ws.v1](https://github.com/Kernol12/subathon-bot-ai/pull/1019) preconditions H1–H7;
revision 2 applies advisor 1020.1–1020.3. Document proposal: no header, test or code.

### 1.1 Compatibility

Correction 1 is opt-in per transport connection. A peer that IO never marks ordered
(§1.2) is an **unordered** peer and keeps every v1 promise unchanged: `connected`,
`try_submit`, `disconnected`, `CommandHandle`, `ResponseLease`, `Transport::handoff`,
`Limits`, the §4 numbers, the §5 stop order and examples HL01–HL17. No v1 caller
observes a new refusal, charge, callback, order or Close. Ordered peers inherit all
base rules except where a quoted sentence below is amended for them. New dispatcher
callbacks have no-op defaults, so existing dispatchers compile and behave unchanged.

Amended sentences (old → new):

- §4 table row, l.145. Old: "Admitted command associations, queued plus active plus
  completing | 128". New: "Admitted command associations, queued plus active plus
  completing, plus push leases of ordered peers (Correction 1) | 128".
- §4, l.227–228. Old: "Correlated results are moved to the owning network loop
  through a once-only bounded lease." New: "Correlated results, and on an ordered
  peer push leases (Correction 1), are moved to the owning network loop through a
  once-only bounded lease."
- §4, l.230–231. Old: "Persistent sockets may carry multiple independent requests,
  with no promise of reply ordering beyond their correlations." New: "Persistent
  sockets may carry multiple independent requests, with no promise of reply ordering
  beyond their correlations, except on an ordered peer (Correction 1), whose commands
  enter in received order and whose leases reach native admission in FIFO order."

No other base sentence changes. One command stays active at a time across all peers;
no order is promised between different peers.

### 1.2 Marking a peer ordered

IO may mark a live peer ordered once, on its IO owner, before that peer's first
`try_submit`. The mark is irreversible for the peer's lifetime. It refuses
`wrong_thread` off the owner, `disconnected` for a closed peer, `invalid_completion`
after a submission or a second mark, `stopping` after the stop fence, and
`unavailable` without the startup ordered Close (§1.8), and `resource_limit` if its
diagnostic reserve cannot be reserved. A refused mark leaves the peer unordered; IO
then closes it rather than serve ordered traffic.

Each ordered peer owns, from the mark until its owner cleanup: one output FIFO
(§1.4), one admission fence (§1.6), at most one armed wake (§1.7), one host-issued
`ConnectionRef` (§1.3) and one diagnostic reserve of 2048 bytes (§1.5).

### 1.3 Ordered execution (H3)

`try_submit` on an ordered peer stamps a per-peer sequence number inside the same
admission section that reserves the association. A command of an ordered peer
enters only when every earlier-stamped command of that peer has ended (finish, end
without reply or cancellation), including its accepted-unit drain and, when it
replies, the move of its reply into the FIFO. The global choice among eligible
commands of different peers is unchanged and promises no order.

An ordered peer never skips a command. If `try_submit` on the peer's IO owner
refuses `resource_limit`, `elapsed_unavailable`, `expired` or another admission
refusal, or an admitted command of an ordered peer is cancelled before entry for
queue deadline or elapsed failure, the fence latches cause `missed` (§1.6). A
`wrong_thread` refusal happens before host access and latches nothing; `stopping`
and `disconnected` find the latch already set. Once the latch is set, every
later-stamped command of that peer is cancelled without entry, and later
submissions refuse `disconnected`. Disconnect and stop cancel as in base §4–§5.
Queue deadlines still run from each command's own admission (base HL03, HL15);
waiting behind an earlier command of the same peer does not extend them.

`CommandHandle` of an ordered peer's command yields that peer's `ConnectionRef`;
on an unordered peer it yields none. A `ConnectionRef` is copyable, opaque,
Qt-owner only and inert once the peer's owner cleanup ran; it carries no account,
session or installation authority (base §4 last sentence).

**Close notice ("abandon").** After disconnect, latch or stop, once the peer's
entered command (if any) has ended, the host calls the dispatcher's
`connection_closed(ConnectionRef)` exactly once on Qt, in that peer's command order.
It cannot forward or push. No command, push or wake of that peer runs after it.

### 1.4 Push leases and the per-peer FIFO (H1, H2)

`ConnectionRef::push(OwnedReply)` builds an uncorrelated push lease for that peer
on Qt. It is callable in any Qt turn outside a running writer body: from `execute`,
a unit completion, a wake command (§1.7) or another peer's command turn. It never waits for IO or the network, never confirms receipt and never blocks
the queue. Success means the lease is in the FIFO, not that IO admitted it.

Each ordered peer has exactly one FIFO from Qt to its IO owner. Qt appends, in its
own call order, both push leases and that peer's correlated reply leases at their
handoff point; nothing else reorders them. IO consumes only the head: it rechecks
expiry and the fence (§1.6), then calls native `try_send` inside one fence section.
The FIFO order is the order of native admission and therefore of wire output under
the native profile.

**No gap.** If the head is refused (handoff deadline reached, elapsed failure,
revoked, native `try_send` refused), IO latches cause `missed`, admits nothing later
and discards the rest. A native refusal caused by a received peer Close or a closed
transport instead discards silently, without `missed`; `disconnected` follows. A lease refused by an already latched fence is discarded
silently, also with its IO callback in flight. Every discard releases its charges
exactly once.

`push` returns:

| Result | When | Fence effect |
| --- | --- | --- |
| `Admitted` | Appended to the FIFO; IO woken | none |
| `wrong_thread` | Called off the Qt owner | none; no host access |
| `invalid_completion` | Called from a running writer body (provisional state) | latches `missed` |
| `stopping` | At or after the stop fence; takes precedence over `disconnected` | none (stop fence passed) |
| `disconnected` | Before the stop fence: peer closed, latched or cleaned up | none (already terminal) |
| `resource_limit` | Any §1.5 budget refuses | latches `missed` |
| `elapsed_unavailable` | Handoff deadline cannot be sampled or represented | latches `missed` |

### 1.5 Budgets (H4)

A push lease charges, from `push` until IO admits or discards it: one association
against `associations` (128) and against the peer's `per_peer` (8), shared with that
peer's commands; its bytes plus declared overhead against `response_bytes` (1048576)
and `response_capacity` (8388608); and one `response_slots` entry (128). Checks
precede the copy; release is exactly once on every terminal path. FIFO capacity is
`per_peer`, so a charged lease always has a FIFO place.

**Diagnostic reserve.** Each ordered peer has its own control/error reserve (base
l.204–206) of 2048 bytes, a contract constant: a ws.v1 `error` is a CommonFailure of
at most 1024 bytes (wire l.255–256) inside a fixed wrapper, and the rest covers the
wrapper and envelope members. It is reserved at the mark and returned once at owner
cleanup; it is never available to push leases. It has one slot: `fence` takes it for
a diagnostic, and IO returns it once on admission, refusal, discard, stop or owner
cleanup. The diagnostic reaches the wire through native `try_send` as an
application message, not through native control capacity. Ordered peers count
against `peers` (128) like unordered ones. Configuration and its validation are
unchanged: no new limit field.

The push handoff deadline is the push instant plus `handoff_ms` (5000), in the base
elapsed domain with the base checked arithmetic and equality-expired rule.

### 1.6 Admission fence (H6)

Each ordered peer has one fence shared by Qt and its IO owner. It holds a latch
(cause, optional Close body, optional diagnostic) and an optional cutoff D in the
base elapsed domain. Every change and every IO admission decision happens in one
short, mutually exclusive section that allocates nothing and never waits on the
network or SQL; IO calls at most one nonblocking native `try_send` inside it. Each
side may wait only for the other side's such section, never for its turn or work.

- **Latch.** The first cause wins; later causes add nothing. Causes, ranked when
  one section presents several: `transport`, `stop`, `requested`, `missed`. IO sets
  `transport` only through the base `disconnected` call, exactly once per peer;
  that call keeps its base effects. IO also sets `missed` (§1.4).
- **Cutoff.** D only moves earlier (min). D alone does not latch.
- **Admission.** IO admits a head lease only if the latch is open and its sampled
  `now < D` (equality refuses). Otherwise it is discarded as in §1.4; with the
  latch still open, a head at or after D is a miss and latches `missed`.
- **Diagnostic.** Before D, on its first turn after a `requested` latch with a
  diagnostic, IO tries once to admit the diagnostic ahead of that cause's Close. A
  refusal drops it silently, latches no `missed`, and the Close is still sent. At or
  after D it is discarded under §1.9. At stop it is discarded untried (§1.8).
- **Wake.** A latch or cutoff set by Qt wakes the peer's IO owner; a latch set by IO
  posts a Qt wake. On IO's first turn after the wake IO discards every unadmitted
  lease and starts the native Close for the cause: `requested` uses its body; `stop`
  uses the base §5 server Close; `missed` uses the ordered Close supplied at host
  start (§1.8); `transport` sends none. The host promises that turn, not a time bound
  for it (base §5). Before D, admitted output stays ahead of that Close (native
  profile §3); at or after D, §1.9 applies.
- **Qt side.** Qt reads the latch inside the same section in which it decides entry
  of a command or wake command of that peer; with the latch set it cancels without
  entry. A latch cancels the peer's not-entered commands and its wake, and leads to
  the close notice (§1.3). After a latch, `push` and `arm_wake` refuse `disconnected`;
  `fence` still moves D earlier until the close notice. After the close notice, all
  three refuse `disconnected`.

`ConnectionRef::fence(close, cutoff_ms, diagnostic)` on Qt, each part optional, is
the one Qt operation that latches `requested` and sets D, both in one section. D is
the sampled elapsed instant plus `cutoff_ms`. A Close is valid when its code is in
the native accepted set and its reason has at most 123 bytes; a diagnostic needs a
Close and at most 2048 bytes, and is copied into the peer's reserve (§1.5).

| Result | When | Effect |
| --- | --- | --- |
| `Admitted` | Latch open | Latch `requested` (if a Close is given) and D = min(D, new), atomically |
| `Admitted` | Latch already set | Latch kept (first cause wins); Close and diagnostic ignored; D = min(D, new) |
| `wrong_thread` | Off the Qt owner | none; no host access |
| `invalid_options` | Invalid Close, diagnostic without Close, or nothing given | none |
| `resource_limit` | Diagnostic over 2048 bytes | none |
| `elapsed_unavailable` | D cannot be sampled or represented; Close given, latch open | Latch `requested` with its body, no diagnostic, no D; IO starts the latched Close on its first turn after the wake; if IO itself cannot obtain time, it force-closes (base §4) |
| `elapsed_unavailable` | D cannot be sampled or represented; no Close, or latch set | Latch `missed` if open (first cause wins); no D; base §4 tear-down |
| `disconnected` | After the close notice or owner cleanup | none (inert) |

The host never judges content: which commit, session or permission change calls
`fence`, with which code, is the consumer's (ws.v1 §5).

### 1.7 Queue wake (H5)

`ConnectionRef::arm_wake(milliseconds)` on Qt arms that peer's single wake at the
sampled elapsed instant plus the duration, with checked arithmetic. Arming again
replaces it; latch, close notice and stop cancel it. There is no disarm. It refuses
`wrong_thread` with no host access, and `disconnected` once latched or closed, with
nothing changed. If the instant cannot be sampled or the deadline represented, it
refuses `elapsed_unavailable`, cancels any previous wake and latches `missed`
(base §4 tears down affected peers). When `now >= deadline` the host admits one
host-originated wake command into that peer's ordered sequence, charged as one
association with its own queue deadline, and delivers it through the dispatcher's
`wake(CommandHandle, ConnectionRef)` (default: end without reply). It may forward
units and push; it has no correlation and no reply. If no association is free at
the deadline, the wake stays pending until one is, with no extra command.

A wake is a hint only. It never fires before its elapsed deadline and may fire late
(capacity, scheduling, base §5). The elapsed domain is not session time (base
l.168–170): the consumer decides expiry from the trusted session clock in that
command (session-clock l.206). An elapsed failure while a wake is armed or pending
latches `missed` for that peer (base §4 tears down affected peers); a wake is never
dropped silently.

### 1.8 Threads, startup and shutdown

| Object | Owner | Others |
| --- | --- | --- |
| Ordered mark | Peer's IO owner | none |
| `ConnectionRef`, `push`, `fence`, `arm_wake`, close notice, wake command | Qt owner | foreign call refuses `wrong_thread` before host access |
| FIFO | Qt appends; peer's IO owner consumes | no third thread |
| Fence | Qt and peer's IO owner, §1.6 sections | none |

The protocol layer supplies, at host start, one ordered Close (code and reason) for
cause `missed`, including a command cancelled before entry (§1.3); the host defines
no code. It is validated like `requested` and is configuration, not client input.
Invalid configuration fails startup. Without it, marking a peer ordered refuses
`unavailable`.

**Stop.** At the stop fence (base §5) the host latches `stop` on every open ordered peer,
cancels their not-entered commands and wakes, refuses `push`, and runs each close
notice after that peer's entered command ends, before the dispatcher's owner cleanup.
IO discards unadmitted leases and any untried diagnostic, and starts the Close of
the latched cause (the base §5 server Close when stop latched it) on its first turn
after the wake at the fence; the host gives no time bound for that turn. Admitted
output drains within the unchanged stop network deadline; the base §5 force-close
and barrier order are unchanged. No deadline is reset by traffic, wakes or pushes.

### 1.9 Output cutoff at D (H7)

On an ordered peer with a cutoff D, IO checks `now < D` immediately before each
handoff of bytes to the kernel (each socket write), and arms a wake at D on its own
loop. At or after D, on that check or that wake, IO:

- discards all unsent native output of the peer, admitted or not;
- hands an already-started Close to the kernel at most once, and only from a frame
  boundary; it starts no second Close;
- tears the connection down abortively if a frame was only partly handed to the
  kernel: on the loop thread, `SO_LINGER {l_onoff=1, l_linger=0}` on the fd the
  native transport retained from its last `read`/`write` (invalid after `closed()`),
  then its single close path, `forceClose` → `closeNativeProfile`, never a second
  `::close()`. This resets the connection and discards unsent bytes in its kernel
  send queue (1020.4). The native transport owns this step.

**Limitation.** Except under that abortive teardown, bytes the kernel accepted
before D may still drain. A user-space
check followed by a write cannot rule out kernel acceptance after D when IO is
starved between the two, because base §5 promises no OS scheduling. The host makes
no numeric bound on that window. This is accepted (1020.1): such bytes passed their
check before D, like ordinary network delay, and nothing is produced after the fence
(§1.6). No mechanism that stops kernel acceptance after D, such as a kernel hook
or BPF, is used or claimed; it is an unknown platform capability. The abortive
close is the documented Linux socket behaviour (1020.4), not such a mechanism.

These bullets restate the native rules that #1023 (N1) owns; they do not define
them. Discard of admitted native output, Close-first and the abortive close at D
change native profile §3 l.79–81 and boundary l.396–398 and take effect only with
#1023.

### 1.10 Remaining gates

Contract review, then the tests stage (one test per PR example row), independent
test review and observed intended red, then implementation and code review, all
Tier A. The public header (`api_host.hpp`) is fixed in the tests stage under review;
names above are contract names, not reviewed signatures. Shipped code at
`963e48ae` misses Correction 1 in seven places, all implementation work:

1. the per-peer mailbox is consumed in slot order, not FIFO (§1.4);
2. `handoff_peer` drops a lease when no slot is free (§1.4, §1.5);
3. `ready` keeps admitting after a refused `try_send` (§1.4 no gap);
4. IO's close path carries no Close body, where §1.6 needs native `start_close`
   with the cause's body;
5. native output is binary with a 1-byte correlation prefix and closes the peer
   otherwise, so an uncorrelated push lease closes it; ingress is binary only;
6. command entry selects by id across all peers, where §1.3 needs per-peer order;
7. no native socket sets `SO_LINGER`; the forced close (`forceClose`) is not abortive.

Item 7 is the native transport's, with #1023. API-040 owns items 1–4 and 6 and
the host side of 5 (a push lease with no correlation). The ordered `/ws/v1` text framing and the call site that marks a peer
ordered belong to #159's implementation stage, the ws.v1 binding.
