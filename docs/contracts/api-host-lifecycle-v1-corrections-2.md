# Authoritative API host lifecycle v1: corrections, part 2

Continues Correction 1 of [`api-host-lifecycle-v1-corrections.md`](api-host-lifecycle-v1-corrections.md)
(API-040, #1020), whose file is at the 300-line limit. Sections §1.11–§1.18 are
contract r6 to r8 (Codex fix rounds 1 to 3); §1.19 and §1.20 are tests-stage
clarifications (advisors 1020.12 and 1020.16). Where a part-1 sentence points
here, this text governs. All other rules of Correction 1 and the base contract stay binding.

### 1.11 Shared pools (V040C-7)

Push leases of ordered peers occupy the shared global pools: `associations` (128),
`response_capacity` (8388608) and `response_slots` (128). An unordered request can
therefore meet the existing `resource_limit` earlier because pushes hold capacity.
The refusal rules and numbers are unchanged; only this new source of occupancy is
added. `per_peer` still bounds each peer alone.

### 1.12 Ordered result rules (V040C-6)

Each operation checks in this order and returns the first refusal that applies;
a refusal changes nothing unless its row says otherwise.

| Operation | Order |
| --- | --- |
| mark | `wrong_thread`; `disconnected` (peer closed); `stopping`; `invalid_completion` (already marked, or a submission happened); `unavailable` (no startup ordered Close); `resource_limit` (no reserve, §1.15) |
| `push` | `wrong_thread`; `stopping` (at or after the stop fence); `disconnected` (latched, notified or cleaned up); `invalid_completion` (running writer body); `resource_limit`; `elapsed_unavailable` |
| `fence` | `wrong_thread`; `disconnected` (after owner cleanup, §1.16); `invalid_options`; `resource_limit` (diagnostic over 2048 bytes); `elapsed_unavailable`; then the effect rows of §1.6 |
| `arm_wake` | `wrong_thread`; `disconnected` (latched, notified or cleaned up); `elapsed_unavailable` |

- **Mark.** A refused repeat mark keeps the existing mark; the peer stays ordered and
  served. Any refusal of a first mark leaves the peer unordered, and IO closes it.
- **`push` latch effects** (§1.4 table) apply only to the last three refusals.
- **`fence` input.** Invalid input refuses `invalid_options` before any latch or D
  check, also on a latched peer: nothing is latched, no D is set and no reserve is
  taken. An oversized diagnostic likewise refuses `resource_limit` first.
- **Server Close predicate.** A `fence` Close is valid only if it is a native local
  server Close (native profile §3 l.100–107): either no status, or a code in
  1000–1003, 1007–1014 or 3000–4999 other than 1010, with a complete valid UTF-8
  reason of at most 123 bytes. The startup ordered Close (§1.8) uses the same
  predicate.
- **Wake replacement.** `arm_wake` replaces a wake that is armed, or past its
  deadline and pending for an association. Once the host has stamped the wake
  command into the peer's sequence it is a command: a new `arm_wake` arms a new
  wake and the stamped command still runs in order (unless a latch cancels it).

### 1.13 Peer Close and the ordered disconnect (V040C-2)

IO latches `transport` exactly once, in a fence section, at the first of:
native receipt of a valid peer Close, a transport failure, or the base
`disconnected` call. Qt's entry decision reads the latch in its own section
(§1.6), so a command not yet entered when the latch is set never enters. The latch
posts a Qt wake; the close notice follows under §1.3. Before D the native Close
echo is unaffected: it is native output, not a lease, and drains or times out under
the native profile (§3). At or after D, §1.17 governs it. Retirement has two later, separate steps. First, fd removal:
`boundedRemove` → `closeNativeProfile` → native `closed()`; the reset of §1.17
reaches the peer here. Then the foundation `removed` hook, which runs only after
`socket_gone`, `sdk_gone`, pending deletes and native retirement
(`bounded_http_sdk_adapter.cpp` l.1164), calls the base `disconnected` once
(`api_host_drogon.cpp` l.256) with its base effects; with `transport` already
latched it latches nothing new.

### 1.14 Admission-only native step (V040C-3)

Inside the fence section IO makes one bounded admission-only native step: it
validates and copies the head lease into native output, or refuses, and never
writes to the socket or enters the write path. The step's result and the latch
check are one atomic decision: a lease admitted in the section stays admitted, a
refusal latches `missed` in the same section (or discards per §1.13). Both the
success and the refusal path satisfy the §1.6 wait bound and cause no transport side
effect inside the section; `want_write`, a `guard()` → `forceClose` and any other
side effect run only after release. Shipped hazards: the shared profile mutex in
owner lookup and region acquisition, and `guard()` → `forceClose` on refusal.
IO requests the write only after releasing the section. The write path reads D in
its own fence section and never runs inside an admission section.

### 1.15 Diagnostic reserve lifetime (V040C-4)

- **Pool.** At most `peers` (128) reserves exist, counted over live and retiring
  ordered peers until each one's owner cleanup. A mark that finds none free
  refuses `resource_limit`. The base peer slot can be free while a retiring
  peer's reserve is still counted.
- **Slot transitions.** One per-peer slot state, changed only in fence sections:
  free → held (`fence` with a diagnostic) → free. IO's one attempt is a single
  section: if held, it runs the admission-only step (§1.14) on the diagnostic,
  copying it into native output or refusing, and frees the slot. Stop's section
  frees a held slot (discard). Owner cleanup frees a held slot. Whichever section
  runs first decides; the slot is freed exactly once.
- **Backing store.** The reserve returns to the pool only at owner cleanup, after
  the barrier that native retirement is complete: `closed()` has run for the peer,
  the `removed` hook's `disconnected` has run (§1.13), and no IO section for it can
  start.

### 1.16 Cutoff updates through native retirement (V040C-1)

The close notice does not end cutoff updates. Until the peer's owner cleanup,
which runs only after the barrier of §1.15, `fence` keeps setting
D = min(D, new); an existing latch is kept. So a peer whose notice ran while its
native output still drains can still be cut off at D. After owner cleanup
`fence` refuses `disconnected`. Keeping the reference and mapping a later
authority change to that draining peer is consumer bookkeeping, owned by #159.

### 1.17 Close at D and the deployed close path (V040C-5)

These rules restate #1023's native rules and take precedence over §1.9's bullets.

- **Cutoff point.** IO's first check or wake at or after D. If any frame
  (application or Close, including a peer echo) is then partly handed to the
  kernel, §1.9 bullet 3 aborts. Otherwise IO is on a frame boundary and discards
  unsent application output. Exactly one outcome follows (ws.v1 CX: exactly one
  Close frame at or after D, on a frame boundary, if native Close state permits):
  - **Eligible Close.** A Close is eligible when native Close state permits it and
    it is either requested and not yet handed off at all (ours or the native echo)
    or carried by the latched cause (`requested`, `stop`, `missed`). IO hands that
    one Close, also on its first turn after the latch.
  - **(i) No eligible Close** (for example D set alone with the latch open, or a
    transport failure): nothing is handed to the kernel at or after D, and IO
    aborts per §1.9 bullet 3 (1020.4).
  - **(ii) Close already fully handed off** before the cutoff point: no second
    Close. Teardown follows the native profile (§3), under #1023's N1 precondition:
    once Close is exchanged and output drained, or at its Close deadline. (ii) takes
    precedence over (i): (i) applies only when no Close has been fully handed off
    and none is eligible.
- **After the cutoff point,** the exception's Close is the only frame. A zero-byte
  refusal (would block) keeps it for the next write readiness. A partial write of
  it continues that same frame only; it is not a §1.9 abort. Once it is fully
  handed off, teardown follows the native profile as above. No second Close is
  started. Where native profile §3 or boundary l.396–398 conflict with these
  outcomes at D, the precondition is #1023's (N1, 1020.6).
- **Deployed close path.** Under the bounded SDK, the abort (#1023 precondition) sets
  `SO_LINGER {l_onoff=1, l_linger=0}` on the retained fd on the loop thread, then
  calls `forceClose`, which runs `shutdown` → `close`: the connection is marked
  closing and its IO disabled. The single `::close()` happens later, in
  `boundedRemove` → `closeNativeProfile` from the IO scan. The reset reaches the
  peer at that removal.

### 1.18 Shipped-code gaps, continued

Gap 2 of §1.10, corrected: the mailbox has `per_peer` slots, so normal correlated
traffic cannot overflow it, though it can occupy every slot; `handoff_peer` has no
defined handling for a full mailbox and drops silently; implementation must define
it. Gap 6, corrected:
global ID selection is not an ordering violation (IDs are assigned under the
admission lock and `turn` picks the lowest); the missing behaviour is the
ordered-peer refusal latch, since the bridge keeps the connection open after
`resource_limit` (`api_host_drogon.cpp` l.348) and the next same-peer command can
enter. Further gaps:

8. native `try_send` calls `want_write`, which can synchronously enter
   `writeCallback` and `Owner::write`; §1.14 needs an admission-only step;
9. no fence latches `transport` at native peer-Close receipt (§1.13);
10. no reserve pool counted across retiring peers (§1.15).

**#1023 preconditions (advisor 1020.6, 1020.9).** #1023 owns gaps 7 and 8 and the
seams C040C-1 and C040C-2; API-040's implementation does not implement them and
relies on them:

- N-a (gap 7): the abort of §1.9 bullet 3 and §1.17: `SO_LINGER {1,0}` on the
  retained fd on the loop thread, then the single close path.
- N-b (gap 8): the admission-only native step of §1.14, with bounded success and
  refusal paths and every transport side effect after the section.
- N-c (C040C-1): a native notification to the profile owner at receipt of a valid
  peer Close, so that IO can latch `transport` at receipt (§1.13).
- N-d (C040C-2): native pending output bounded by bytes, as native profile §4 l.149
  already states (1048590), not by one pending application message.

API-040 owns gaps 9 and 10.

### 1.19 Push charge clarification (advisor 1020.12, C040P1-3)

Clarifies §1.5's "its bytes plus declared overhead against `response_bytes` (1048576)
and `response_capacity` (8388608)" without changing its meaning. The declared
overhead is the one 128-byte metadata slot per copy that the boundary declares
([boundary](api-host-lifecycle-boundary-v1.md) l.200–201). It is charged as copy
metadata with the copy's `response_slots` entry, not to `response_capacity`, which
is charged the copy's allocated usable capacity C (payload length ≤ C), as the
boundary states. `response_bytes` compares the payload length only.

### 1.20 Wake sampling clarification (advisor 1020.16, T040P2B-1)

Clarifies §1.7 and base l.188–190 for an armed or pending wake. While a wake is armed
or pending, the owner's existing 10 ms tick samples the elapsed source and runs the
same deadline/continuation check used by IO and timer callbacks. An idle tick with no
armed or pending wake still does no lifecycle work. A tick never extends a deadline
and supplies no caller time.
