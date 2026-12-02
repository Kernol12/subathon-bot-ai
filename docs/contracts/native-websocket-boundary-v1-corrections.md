# Native WebSocket boundary v1: corrections for the host cutoff D

#1023 (N1 and seams N-a…N-d), contract revision r7 (Codex re-verification fix, 1023.9), base main
`004e76aaf105f96ffd9681dee9595034fd434d50`. Continues the
[native profile](native-websocket-profile-v1.md) and the
[native boundary](native-websocket-boundary-v1.md); where a sentence there points
here, this text governs. Every other rule of both files stays binding, and nothing
here changes behaviour before a cutoff D or for a connection with no observer (§C0),
except §C5, which applies to every connection and restores profile §4 l.149.

**Normative source for D.** The host contract restates the deadline:
[corrections](api-host-lifecycle-v1-corrections.md) §1.9 and
[corrections part 2](api-host-lifecycle-v1-corrections-2.md) §1.13, §1.14 and §1.17.
D is a host value; this file never samples, stores or extends it. The persistent
WebSocket contract (#159, PR #1019, not merged) is background only.

**Ownership.** The host owns D, its latch and the decision (`Ingress::write_gate`,
#1020 H7). The native profile owns the state it reports and the actions it takes:
discard, Close first, abort, teardown. The two meet only through §C0.

## C0. Header additions (all additive)

Appended to the boundary header inside `subathon::server::native_ws`. Existing
declarations, enumerators and member order are unchanged; the new `Snapshot` member
is appended after `close_deadline`.

```cpp
// Native state at one write check (§C6).
struct WriteState {
    bool frame_partial;    // some frame has 0 < handed bytes < frame size
    bool close_handed_off; // the one Close (ours or the echo) is fully handed off
    bool close_requested;  // a Close is latched and none of its bytes is handed off
    bool close_permitted;  // native Close state still lets a Close be handed off
};
enum class WriteAction { write, close_only, abort, teardown };
struct WriteDecision {
    WriteAction action;
    std::optional<LocalClose> close; // close_only with no requested Close
};
// Supplied by the host for one connection. Both calls run on the connection's IO
// loop, are noexcept and bounded, and must not call Profile. Their only permitted
// wait is the host's short fence section (host corrections §1.6).
class ConnectionObserver {
public:
    virtual ~ConnectionObserver() = default;
    virtual WriteDecision before_handoff(const WriteState&) noexcept = 0;
    virtual void peer_close_received() noexcept = 0;
};
struct Attached {};
struct WriteRequested {};
// struct Snapshot gains, after close_deadline:
//     std::uint64_t ws_bytes_handed; // §C7
// class Profile gains:
Result<Attached> attach_observer(const Connection&,
                                 std::shared_ptr<ConnectionObserver>) noexcept;
Result<Admitted> try_admit(const Connection&, MessageKind,
                           std::span<const std::byte>) noexcept;
Result<WriteRequested> request_write(const Connection&) noexcept;
```

`attach_observer` runs on the connection's IO loop. It succeeds once per live
established connection. Refusals in order: the usual owner refusals; a closed
connection `Unavailable{closed}`; a null observer or a second attach
`Unavailable{invalid_input}`. The profile keeps the observer until native teardown
releases it once; after `closed()` no observer call runs. Without an observer every
write check behaves as if `before_handoff` returned `write`, and no notification is
made: that is today's behaviour. A Profile call made from inside an observer call is
refused `Unavailable{wrong_owner}` with no effect.

## C1. Cutoff at D (N1; revises profile §3 l.79–81 and l.127–131, boundary l.396–398 and l.403–408)

A **write check** is the point immediately before each handoff of bytes to the
kernel, and every `request_write`, including one with nothing queued. At each write
check of a connection with an observer, the profile builds its `WriteState` (§C6)
from one elapsed sample, calls `before_handoff` once, and carries out the decision
before any handoff or expiry teardown of that check. The host returns `write`
before D. The **cutoff point** is the first write check at which the host returns
something other than `write`; native behaviour changes only from that point on.
A forced close that `try_admit` recorded never bypasses a write check (§C3).

**Native forced closes.** With an observer, every native forced close (read-path
protocol failure, read-side frame or message deadline expiry, abrupt peer end or
half-close, transport failure, Close-deadline expiry) first runs one write check,
whose decision governs as in §C3: before the cutoff point `write`, and the forced
close proceeds as today; on `teardown` (Close fully handed off) native teardown
under item 6, never an abort; otherwise `abort` → §C2. Such a check can be the
cutoff point; a partial frame then aborts under item 5. After any forced close or
abort the profile makes no further write check and hands off nothing.

At the cutoff point and after it:

1. **Discard.** All unsent application output (admitted or queued, including a
   frame not yet started) is discarded. Its reservations are released once and
   `current.application_output` returns to 0. Discarding never touches bytes already
   handed to the kernel. The pending Pong and any coalesced next Pong are discarded too.
2. **Close first (`close_only`).** Only one frame may be handed off: the one Close.
   It is the latched Close if `close_requested` (ours or the peer echo), otherwise
   the decision's `close` body, which must pass the local Close rules (profile §3
   l.100–107). Starting that Close latches `close_sent` and anchors the Close
   deadline if it is absent, as any first local Close does. It comes from the control
   reserve, never behind application output. Without a requested Close and without
   a valid body the profile aborts (§C2) instead; it never invents a body.
3. **One Close, nothing else.** No second Close is ever started. After the cutoff
   point no application frame and no Pong is handed off: a peer Ping is parsed and
   gets no Pong, overriding profile §2 l.59 for this connection. This is a
   deliberate, scoped deviation from RFC 6455 §5.5.2 (a Pong is owed until a Close
   is received), based on host corrections-2 §1.17 ("the exception's Close is the
   only frame"). A legal peer frame is still parsed and its data discarded
   (boundary l.400–402).
4. **Continuing the Close.** A zero-byte refusal (would block) keeps the Close for
   the next writability. A partial write of it continues that same frame only; this
   is not the partial frame of item 5. Expiry and failure win over continuing:
   while the Close is latched but not yet fully handed off, at any write check
   after the cutoff point where `close_permitted` is false (§C6), no further Close
   byte is handed off and the profile aborts (§C2), whatever the decision, as
   profile §4 l.162 requires. In that state a deadline wake (timer tick or
   `recheck_deadlines`) also makes a write check, so expiry there aborts too. After
   full handoff, item 6 governs.
5. **Partial frame at the cutoff point.** If any frame (application, Pong or Close,
   including the echo) is partly handed off at the cutoff point, the decision is
   `abort` and the profile closes abortively (§C2). This is the only abort for a
   partial frame; item 4 governs a partial Close after the cutoff point.
6. **After the Close is fully handed off,** the decision is `teardown` (§C6), and
   teardown follows profile §3 l.127–131: TCP teardown once Close has been both sent
   and received and the output is drained, or force-close at the original Close
   deadline. D never extends the Close deadline and the Close deadline never extends D.

`start_close` after the cutoff point returns `already_closing` and emits nothing, or
`Unavailable{closed}` once the native context is closed (boundary l.258–259). A
`try_send` or `try_admit` refuses `Unavailable{closed}` before any reservation.

## C2. Abortive close (N-a)

The abort is the only RST the profile causes. On the connection's IO loop the
profile sets `SO_LINGER {l_onoff = 1, l_linger = 0}` on the descriptor retained from
its last native read or write of that connection, then calls the connection's
`forceClose`. Under the deployed bounded SDK (host corrections-2 §1.17, §1.13),
`forceClose` runs `shutdown` → `close`: the connection is marked closing and its IO
disabled; the single `::close()` happens later, in `boundedRemove` →
`closeNativeProfile` → native `closed()` from the IO scan, and the reset reaches the
peer there. In the native-only SDK path, retirement and `closed()` may instead run
inside the profile's own `forceClose` call. On either path, after calling
`forceClose` the profile uses no descriptor, observer or connection state. The
profile never calls `::close()` itself. The kernel then discards its unsent send
queue and the peer observes a reset; bytes the peer had already received stay
received. A failing `setsockopt`, or no retained
descriptor yet, still leads to `forceClose`, and is recorded as an incomplete
close, never as success.

An abort always comes from a write check, so it runs even when the socket is not
writable: `request_write` runs the write check at once on the IO loop and does not
wait for writability (§C3).

## C3. Admission-only step and write request (N-b)

`try_admit` is the admission half of `try_send`. It runs on the connection's IO loop
and has the same validation, the same refusals in the same order, and the same
reservation and copy into native output. It differs in four ways:

- it never hands bytes to the kernel, never requests a write and never enters the
  write path;
- it never calls `forceClose` or arms a timer or callback; a refusal that
  `try_send` would follow with a forced close is recorded instead, and is handled
  by the next `request_write` or native IO turn of that connection as below;
- every lock it takes is held only for bounded work with no system call, callback
  or wait on another connection's IO;
- `ws_bytes_handed` is unchanged by it (§C7).

`request_write` runs on the IO loop after the caller's section is released. It, and
any native IO turn that would carry out a recorded forced close, first runs one
write check (§C1) at once, whether or not the socket is writable. On `write`, a
recorded forced close is then carried out, or, with none recorded, the write is
requested (as today; with no observer the decision is always `write`, §C0).
Any other decision governs instead and the recorded close is not carried out
separately: `abort` → §C2; `close_only` → §C1 items 1–4; `teardown` → §C1 item 6.
When the recorded close's cause makes `close_permitted` false (Close deadline
reached, elapsed source unavailable or regressing, transport failed), `close_only`
aborts (§C1 item 4, §C6). Any native forced close runs this check first (§C1). The
write path makes its own check and never runs inside an admission step. `request_write`
keeps the boundary's refusal order (l.245–259); from a started forced close or
abort until `closed()` it refuses `Unavailable{closed}` without a write check.

`try_send` is unchanged: it behaves as `try_admit` followed by `request_write`.

## C4. Peer-Close notification (N-c)

At native receipt of the first VALID peer Close, the profile calls
`peer_close_received` exactly once, on the IO loop, after the body is validated and
latched as `first_peer_close` and before any echo is queued. It is never called for:

- an invalid Close (one-byte body, a code outside profile §3 l.103–106, an invalid
  UTF-8 reason), which stays a protocol failure under profile §2 l.67–70;
- a later Close of the same connection, valid or not (profile §3 l.92–96);
- an abrupt TCP end (`no_close_frame`) or a transport failure.

The notification carries no body; the host reads it with `inspect`. Before D the
echo is unchanged (host §1.13); at or after D, §C1 governs it.

## C5. Pending output bounded by bytes (N-d)

Pending application output is bounded by encoded wire bytes, as profile §4 l.149
already states: an application message is admitted while the pending wire bytes plus
its encoded size are at most `application_output_bytes` (1048590), and refused
`resource_limit` otherwise. More than one message may be pending; frames are handed
off in admission order, one frame per message, each started only after the previous
one is fully handed off. The control reserve stays separate and unavailable to
application output. The limit on one frame (1048576) is unchanged.

## C6. Write state and decisions

The profile derives `WriteState` at each write check:

| Field | True when |
| --- | --- |
| `frame_partial` | an application, Pong or Close frame has `0 < handed < size` |
| `close_handed_off` | `close_sent` is latched and every byte of that Close is handed off |
| `close_requested` | `close_sent` is latched and none of that Close's bytes is handed off |
| `close_permitted` | none of: Close deadline reached, elapsed source unavailable or regressing, transport failed or terminal, control reserve unavailable, a native forced close is pending |

Decisions the host returns (corrections-2 §1.17) and what the profile does:

- **`write`:** the existing behaviour, including the profile's own expiry
  teardown. Before D this is unchanged.
- **`close_only`:** §C1 items 1–4. If `close_permitted` is false while the Close is
  not yet fully handed off (including a Close partly handed off after the cutoff
  point), the profile aborts instead (§C1 item 4), as it does for a missing body.
- **`abort`:** §C2. At or after D this is also the decision when `close_requested`
  holds but `close_permitted` does not: no Close is handed off, the connection
  resets. The same applies when no Close is requested, none is handed off and none
  is permitted.
- **`teardown`:** after the one Close is fully handed off (§C1 item 6). It is native
  teardown, never an abort: `SO_LINGER {1,0}` would discard the kernel send queue,
  which may still hold that Close, so the one frame ws.v1's exception allows would
  never reach the peer.

A decision that this section does not allow for the current `WriteState` is carried
out as `abort` (e.g. `close_only` with `frame_partial` at the cutoff point, `teardown`
before full Close handoff, `write` after a non-`write` decision).

**Sticky decisions.** After the host returns `abort`, every later call of its gate
for that connection returns `abort`; after `teardown`, it returns `teardown`; it
never returns to `write` or `close_only`. Natively, see §C1 for `abort` and forced
closes; after `teardown` or `close_only` nothing beyond §C1 is handed off.

## C7. Handed-bytes observation

`Snapshot::ws_bytes_handed` counts the bytes of every frame (application and
control) the profile has handed to the kernel on this connection, from native
WebSocket ownership after Upgrade. It is checked, never wrapped, and is read in the
same coherent observation as the other fields (boundary l.410–416). It makes
"admitted, nothing handed" observable for §C3, and the handoff of exactly one Close
observable for §C1. It is not proof of peer receipt.

## C8. Compatibility

Callers on base main, and the effect of this file:

| Caller | Effect |
| --- | --- |
| `server/src/api_host_drogon.cpp` l.219 (`try_send`) | unchanged; attaches no observer. §C5 admits a second message that today is refused and closes the peer |
| `server/src/api_host_drogon.cpp` l.383 (`start_close` at stop) | unchanged; no observer, so no cutoff |
| `tests/native_websocket_profile/native_ws_probe.cpp` l.946 (`try_send`), l.1031 (`start_close`) | unchanged |
| same file l.281–322 (serialises `Snapshot` fields by name) | unaffected by an appended member |
| `test_native_ws_profile.py` l.1161–1162 (a second 1048576-byte send refused) | still refused: 1048586 + 1048586 > 1048590 |
| `server/src/native_websocket_profile.cpp` l.1131 (`Snapshot s{}`) | value initialisation, unaffected by an appended member |

No stored data changes. Before D the wire is unchanged except under §C5, which on
every connection admits output that today is refused with the peer closed. No
`Failure` or `CloseDisposition` enumerator is added.

## C9. Examples

Independent of any implementation. "Wire" is what the peer receives after the cutoff
point; frames are server frames (unmasked). 4401 is `0x1131`.

| # | Situation | Decision | Expected |
| --- | --- | --- | --- |
| E1 | D passed; `82 03 01 02 03` admitted, none handed; no Close requested; cause Close 4401 | `close_only`, body 4401 | wire `88 02 11 31` only; `application_output` 0; `ws_bytes_handed` +4 |
| E2 | as E1, but our Close (no status) requested before D, unsent | `close_only` | wire `88 00` only; no second Close |
| E3 | D passed; live transport; setting `SO_LINGER` on the retained descriptor succeeds; a 10-byte application frame, 4 bytes handed | `abort` | peer observes a reset (`ECONNRESET`); never the complete frame, no Close; any bytes it reads are at most a prefix of those 4 |
| E4 | D passed; live transport; setting `SO_LINGER` on the retained descriptor succeeds; peer echo `88 02 03 e8` latched, 2 bytes handed | `abort` | peer observes a reset; never the complete echo; any bytes it reads are at most a prefix of `88 02` |
| E5 | after E1, peer sends a valid Ping | none | no Pong; Close deadline unchanged |
| E6 | after E1, the Close fully handed off; check at a later `request_write` | `teardown` | no further frame; TCP closes after peer Close and drain, or at the Close deadline; never a reset |
| E7 | Close requested, none of it handed; at one write check both D and the Close deadline are reached | `abort` | no Close handed; reset |
| E8 | D passed; no Close requested or handed; transport failed | `abort` | nothing handed |
| E9 | gate already returned `abort` (or `teardown`) | same again | sticky |
| E10 | `try_admit` of a 100-byte binary message | — | `Admitted`; `ws_bytes_handed` unchanged; `application_output` > 0; after `request_write` and drain, +102 |
| E11 | 1048576-byte binary pending (1048586 wire bytes), then 2-byte, then 3-byte binary | — | 2-byte admitted (total 1048590); 3-byte refused `resource_limit` |
| E12 | first valid peer Close, then a second Close | — | one `peer_close_received`; `first_peer_close` keeps the first |
| E13 | peer Close with a one-byte body, or code 1005, or invalid UTF-8 reason | — | no notification; profile §2 protocol failure (1002 or 1007) |
| E14 | no observer attached; D concept absent | — | every check behaves as `write`; today's wire, except §C5 admission |
| E15 | after E1's cutoff, 1 of the 4 Close bytes handed; the Close deadline is reached (or the source fails), observed at the next write check or deadline wake (timer tick or `recheck_deadlines`) | `close_only` from the host | no further Close byte; abort (§C2); reset |
| E16 | D passed; live transport; setting `SO_LINGER` on the retained descriptor succeeds; a 10-byte application frame, 4 bytes handed; a `try_admit` refusal has recorded an expiry-driven forced close; the next `request_write` is the first check at or after D | `abort` | the write check selects §C2; the recorded forced close is never carried out separately; `SO_LINGER {1,0}` then `forceClose`; peer observes a reset; never the complete frame, no Close; any bytes it reads are at most a prefix of those 4 |
| E17 | after E1's cutoff, the first attempt is a zero-byte refusal; at the next writability 2 of the 4 Close bytes are handed, at the next the remaining 2; Close permitted throughout | `close_only`, then `teardown` | wire `88 02 11 31` exactly once; `ws_bytes_handed` +4; then teardown (E6); never a reset |
| E18 | live transport; setting `SO_LINGER` on the retained descriptor succeeds; after E1's cutoff, 1 of the 4 Close bytes handed, Close permitted; the peer sends a frame with a reserved opcode; the read path's forced close runs a write check and the host returns `close_only` | `abort` (`close_permitted` false: forced close pending) | peer observes a reset; no 1002 Close; never a FIN after the Close prefix; a `request_write` made after the abort starts and before `closed()` refuses `Unavailable{closed}`; zero further `before_handoff` calls and zero further Close bytes handed (`ws_bytes_handed` unchanged); after retirement the base order applies (`Unavailable{not_owned}`, boundary l.245–252) |
| E19 | live transport; setting `SO_LINGER` on the retained descriptor succeeds; D passed, no write check since; a 10-byte application frame, 4 bytes handed; a read-path protocol failure | `abort` (that forced close's write check is the cutoff point) | peer observes a reset; never the complete frame, no Close; any bytes it reads are at most a prefix of those 4 |

When the `SO_LINGER` setup fails or no descriptor is retained, §C2 records an
incomplete close and no peer reset is guaranteed.

**Reading I1023-R10** (advisor 1023.45, refined by 1023.46/1023.47, #1023). In §C2, "uses no descriptor, observer or connection state" after `forceClose` means the SDK connection object, the connection's descriptor (the one retained for `SO_LINGER`) and the observer. Afterwards the profile may and must still run its own owner-slot bookkeeping (queued-work count, slot retirement) and the SDK retirement acknowledgement `PeerStorage::native_retired()`, which may signal the bounded core's wake `eventfd`: boundary l.354–359 releases the slot only after the native close and the queued work are "destroyed, cancelled-and-removed or owner-acknowledged".
