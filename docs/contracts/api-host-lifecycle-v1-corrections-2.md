# Authoritative API host lifecycle v1: corrections, part 2

Continues Correction 1 of [`api-host-lifecycle-v1-corrections.md`](api-host-lifecycle-v1-corrections.md)
(API-040, #1020), whose file is at the 300-line limit. Sections §1.11–§1.18 are
contract r6 (Codex fix round 1). Where a part-1 sentence points here, this text
governs. All other rules of Correction 1 and the base contract stay binding.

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
posts a Qt wake; the close notice follows under §1.3. The native Close echo is
unaffected: it is native output, not a lease, and drains or times out under the
native profile (§3). Socket retirement is separate: the base `disconnected` runs
once, at actual socket removal, with its base effects; when `transport` is already
latched it latches nothing new.

### 1.14 Admission-only native step (V040C-3)

Inside the fence section IO makes one bounded admission-only native step: it
validates and copies the head lease into native output, or refuses, and never
writes to the socket or enters the write path. The step's result and the latch
check are one atomic decision: a lease admitted in the section stays admitted, a
refusal latches `missed` in the same section (or discards per §1.13). IO requests
the write only after releasing the section. The write path reads D in its own
fence section and never runs inside an admission section.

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
  the barrier that native retirement is complete: `closed()` has run for the peer
  and no IO section for it can start.

### 1.16 Cutoff updates through native retirement (V040C-1)

The close notice does not end cutoff updates. Until the peer's owner cleanup,
which runs only after native retirement (§1.15), `fence` keeps setting
D = min(D, new); an existing latch is kept. So a peer whose notice ran while its
native output still drains can still be cut off at D. After owner cleanup
`fence` refuses `disconnected`. Keeping the reference and mapping a later
authority change to that draining peer is consumer bookkeeping, owned by #159.

### 1.17 Close at D and the deployed close path (V040C-5)

These rules restate #1023's native rules (§1.9).

- **Close exception at D.** If IO's first turn after a latch is already at or after
  D, the latched cause's Close still gets the one-Close exception (ws.v1 CX): from a
  frame boundary, unsent application output is discarded and that Close is the only
  frame handed to the kernel. If a frame is partly handed off, §1.9 bullet 3 applies
  instead.
- **Close write outcomes at or after D.** A complete write ends output; IO awaits the
  native Close deadline. A zero-byte refusal (would block) keeps the same Close for the
  next write readiness, still the only frame. A partial Close write continues that same
  frame only. In every case the native Close deadline ends in force-close, and no
  second Close frame is started.
- **Deployed close path.** Under the bounded SDK, the abort sets
  `SO_LINGER {l_onoff=1, l_linger=0}` on the retained fd on the loop thread, then
  calls `forceClose`, which runs `shutdown` → `close`: the connection is marked
  closing and its IO disabled. The single `::close()` happens later, in
  `boundedRemove` → `closeNativeProfile` from the IO scan. The reset reaches the
  peer at that removal.

### 1.18 Shipped-code gaps, continued

Gap 2 of §1.10, corrected: the mailbox has `per_peer` slots, so normal correlated
traffic does not fill it, but `handoff_peer` has no defined handling for a full
mailbox and drops silently; implementation must define it. Gap 6, corrected:
global ID selection is not an ordering violation (IDs are assigned under the
admission lock and `turn` picks the lowest); the missing behaviour is the
ordered-peer refusal latch, since the bridge keeps the connection open after
`resource_limit` (`api_host_drogon.cpp` l.348) and the next same-peer command can
enter. Further gaps:

8. native `try_send` calls `want_write`, which can synchronously enter
   `writeCallback` and `Owner::write`; §1.14 needs an admission-only step;
9. no fence latches `transport` at native peer-Close receipt (§1.13);
10. no reserve pool counted across retiring peers (§1.15).

Gap 8 is a native transport seam, with #1023 like gap 7. API-040 owns gaps 9 and 10.
