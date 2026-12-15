# Bounded host authentication continuations v1 rebase, part 3: admission, limits, stage kinds

Part 3 of the [rebase](host-auth-continuations-v1-rebase.md) (§R5–§R9); part 2 is
[§R2–§R4](host-auth-continuations-v1-rebase-part-2.md). The rebase's opening paragraphs,
citation conventions (`C:`, `B:`, `R:` at r3, `H:`) and base commit apply here unchanged.

## R5. Admission owner thread and header text (G3)

Admission is the IO reservation inside the live scope (§R4, route 1-A) and one Qt step;
neither waits for the other thread.

```cpp
// api_host_auth.hpp (server-private: it names session_policy::Pin). Additive.
// Separate result type (R600C-5); api_host::Failure and Result stay frozen (B:68).
enum class AuthFailure { wrong_thread, stopping, unavailable, resource_limit, busy,
                         expired, disconnected, elapsed_unavailable, ordered_peer,
                         invalid_completion };
template <class T> using AuthResult = std::variant<T, AuthFailure, NotImplemented>;
// IO owner of the peer only. Inert token naming one live peer association; it
// reserves nothing and grants no authority. wrong_thread/disconnected/stopping.
Result<AuthPeer> Ingress::auth_peer(const PeerLease &);
// Qt owner thread only (the SESSION-010 policy owner). ONE synchronized step under
// the host lock: peer live and NOT ordered (ordered_peer, R600C-4), pin current
// (is_current && acquire()==pin), purpose from the compiled route table with a
// registered dispatcher, a reserved job in the handoff (§R4; the simulated producer
// in tests), transport budget registered (G4), auth request within host
// associations/per_peer, initial payload/response reserves; it adds no control
// charge for the two records (1129.5). The IO reservation (§R4: permit, request +
// first-stage records with their control charge, job) is adopted on
// success; a refusal it recorded is returned in the place of the shipped check it
// replaces. Any refusal wipes and frees the job, releases that reservation and
// reserves nothing else.
AuthResult<AuthRequestHandle> AuthHost::try_begin_auth(AuthPeer, const session_ingress::Handoff &,
                                                       AuthPurpose);
// Additive sink (R600C-7); session_host::HandoffSink stays unchanged.
using AuthHandoffSink = std::function<void(AuthPeer, session_ingress::Handoff, AuthPurpose)>;
```

**Purpose (R600C-7).** `AuthPurpose` comes only from the trusted compiled route table of
host composition (C:50–51 "trusted compiled purpose") (RC3): the transport maps the
request's bound route index to its compiled auth purpose on IO. No client field, handoff
value or SESSION-010 purpose supplies it; the AUTH hook (§R4) takes its AUTH routes from
the same compiled table at its cold install. Stock composition has no auth route until
#1280 (§R4).

The transport calls `auth_peer` and SESSION-010 `release` on IO in the same request
callback and posts the token, the handoff with its inert job handle (§R4) and the purpose
to Qt through the additive `AuthHandoffSink`. **Reserves nothing (advisor 1129.3
reading 2).** For a Qt-step refusal, "reserving nothing" and "nothing reserved" here and
below mean: before `try_begin_auth` returns, the permit is free, the job is wiped and
freed, the request and first-stage records are released, and there is no association or
lease. Counters record what happened and are not reset: relative to `inspect()` before the
IO step, permit acquisitions and permit releases are each one higher, and requests, stage
records, jobs, the control charge, stage copy bytes, associations, the association charge
and response capacity equal their values before (advisor 1129.7). On an admitted path the
permit is acquired once in total, on IO; adoption on Qt counts no second acquisition
(advisor 1129.5). Rows assert this with
`inspect()` right after the return, as the S1 interim row does (advisor 1129.1 Q2, 1129.2
Q-C). Reading 2 covers Qt-step refusals only: off the Qt
owner `try_begin_auth` returns `wrong_thread` (item 1 below), reads and changes no host
state and does not touch the handle (`api_host_internal.hpp:59`), so the job stays in the
handle, which wipes it and releases the reservation when the handoff drops (§R4 step 5,
C:486), and a later call on the Qt owner with the same handoff proceeds normally (advisor
1129.4).

**Refusal precedence (route 1-A; advisor 1129.3 reading 1).** When more than one refusal
applies, the first in this list wins. It is the shipped order of `try_begin_auth`
(`api_host_auth.cpp:867–948` at the base of #1129): the check of a reserved job takes the
place of the shipped producer check, and each refusal the reservation port recorded on IO
(§R4) is returned at the place of the shipped check it replaces, so the precedence is
unchanged.

1. Off the Qt owner: `wrong_thread`.
2. Host gone or an empty token: `unavailable`.
3. No live peer for the token's lease: `disconnected`.
4. Peer marked ordered, closed or not: `ordered_peer`.
5. Peer closed: `disconnected`.
6. Stop requested, or `stopping` recorded by the port: `stopping`.
7. Pin not current or suspended (`is_current(pin) && acquire() == pin` fails): `unavailable`.
8. No registered, unrevoked dispatcher for the purpose: `unavailable`.
9. Neither a reserved job nor a port refusal in the handoff: `unavailable`. This covers a
   route without the hook, every hook refusal before the reservation (pin at IO, malformed
   body, trailing bytes, raw body over 4096 bytes) and, in tests, no simulated producer,
   and a job of the other kind (a login job at `try_begin_guarded`, a guarded job at
   `try_begin_auth`; C1266-2).
10. No transport budget registered (G4): `unavailable`.
11. Password over `AuthLimits::password_bytes`, or a guarded code/token over 256 bytes
    (GE §5 "Job input", C1266-2), recorded by the port: `resource_limit`.
12. Edge budget unknown (C:81): `unavailable`.
13. Elapsed source unavailable, or the margin overflows: `elapsed_unavailable`.
14. Edge deadline within the margin (C:128–129): `expired`.
15. Lease or pipeline deadline overflows: `elapsed_unavailable`.
16. Storage not active: `unavailable`.
17. No association room for the peer, auth requests at `AuthLimits::requests` (recorded by
    the port) or the request counter exhausted: `resource_limit`.
18. Permit held, recorded by the port: `busy`.
19. Stage records full, recorded by the port: `resource_limit`.
20. Job allocation failed, recorded by the port: `resource_limit`.

**Ordered peers (R600C-4).** Login is HTTP; ordered peers are the
push/WebSocket path of corrections §1.1. `try_begin_auth` refuses `ordered_peer` on a
peer marked ordered, reserving nothing; T1a must contain a row proving it. C:485 stays:
the auth body never passes through `Ingress::try_submit`, `CommandView` or `OwnedReply`.
The C:84 capture credits and all IO-side raw ownership belong to #1127.

**Auth admission counts as a submission (R600C-21, R600C-26; RC10, RC15).** Reading of
corrections §1.2 (unchanged text): "IO may mark a live peer ordered once, on its IO owner,
before that peer's first `try_submit`." An auth admission (a successful `try_begin_auth`
on a peer) counts as a submission for this rule. After it, `mark_ordered` on that peer
refuses `invalid_completion`, permanently, exactly as after a `try_submit` (§1.2
"`invalid_completion` after a submission"). No `Failure` value is added (B:68), there is
no in-flight registration or clearing, and §1.2's text and the §1.12 refusal order are
unchanged. A peer therefore never becomes ordered after an auth admission, and an auth
stage or auth reply never meets the ordered-peer stamps, latches, fence or close-notice
order of corrections §1.3.

- **Shared state.** #600's implementation sets the peer's submitted latch at auth
  admission; it is the same latch `mark_ordered` checks under #1020 (API-040). Production
  `mark_ordered` does not exist yet (API-040 test stub only), so whichever of #600 and
  #1020 merges second wires the two together. `mark_ordered`'s check of the submitted
  latch and its setting of the ordered mark are ONE critical section under the host lock
  (`Engine::mutex`) that `try_begin_auth` holds for its one synchronized step
  (R:237–238), in which it reads the ordered mark (R600C-4) and sets the latch. Exactly
  one order holds: mark first, and `try_begin_auth` refuses `ordered_peer` with nothing
  reserved; or admission first, and `mark_ordered` refuses `invalid_completion`. §1.8
  'Ordered mark | Peer's IO owner' still names the only caller. No `Failure` value and no
  §1.2 text change.
- **Pointer.** That `mark_ordered` refuses after an auth admission is an obligation of
  #1020 (API-040), tested there once production `mark_ordered` exists. It includes a row
  running `try_begin_auth` on Qt and `mark_ordered` on IO concurrently (synthetic stress
  or interleaving), asserting exactly one succeeds: `ordered_peer` with no auth
  reservation, or `invalid_completion` with the peer unordered. The second-merging PR's
  review checks the shared lock.

## R6. `AuthLimits` (G10)

`AuthLimits` is an interface point in `Options`. Production defaults equal the v1 caps
exactly: requests 32 (C:73), stage records 32 (C:74), stage attempts 16 (C:75), stage
command and reply 65536 each (C:76), retained stage copies 8388608 (C:77), control 256
per record and 16384 total (C:78), pipeline 10000 ms (C:80), lease 12000 ms and margin
2000 ms (C:81), stage entry 5000 ms (C:82), handoff 5000 ms (C:83), job password 1024
bytes (C:486). Permits (one) and waiting jobs (zero) are fixed, not limits (C:79).
C:137–138 stay binding (R600C-6): production may select an alternative trusted profile
that preserves every inequality and reviewed consumer bound, and invalid options fail
before listening. Start refuses `invalid_options` for any zero value or a broken
inequality (requests <= associations; auth plus ordinary wrappers <= writer
`pending_batches`). Tests may only reduce values below the defaults.

## R7. Stage kinds (G8)

The C:218–220 names (initial_read, accept_verified, upgrade_read, upgrade_check_before,
upgrade_check_after, save_upgrade) are identifiers only. Each stage carries an opaque
payload and returns an opaque result, each within the stage command/reply limit; shapes
belong to the registered consumer (ACCESS-008).

**Compiled stage-kind list (owner item F, advisor 600.14; RC20).** R:14–16 and R:44
supersede C:196 only for "policy/generation, installation/readiness"; the paragraph above
concerns payload and result shapes. The host's phase check of C:196 and C:223–224
therefore stays live. A **phase** below is a `StageKind` value (H:60–67); phase
transitions and stage order stay the consumer's (C:144–145, R:281–282).

C:144–145 now reads: "Composition registers one compiled `AuthStageDispatcher` per allowed
purpose with bounded stage kinds, phase transitions and payload/result shapes. The
dispatcher declares its stage kinds as a compiled list through `stage_kinds()`, which the
host reads once, when `AuthHost` binds that dispatcher (its constructor, from
`AuthPorts`), and keeps for the host's life. Later return values are never read. Only the
six named `StageKind` values (R:279–280) can be members; any other value in the list is
ignored." C:196 now reads: "The host checks request/phase/stage membership (the phase part
under RC20), kind/ordinal, …"; the rest of C:196–197, as R:44 leaves it, is unchanged.

The header declares it as `stage_kinds()` in `AuthStageDispatcher`
(`server/src/api_host_auth.hpp:157–159`).

**Membership refusal.** `try_stage` on `AuthRequestHandle` (H:217) and on `AuthCompletion`
(H:142) refuses **`unavailable`** when its `StageKind` is not in the list registered for
Q's purpose. A foreign kind is a missing registration for that kind (C:154–155 "Missing
registration refuses BEFORE reservation/copy/post"), and v1 answers a missing producer
`unavailable` (C:358 "Missing producer returns unavailable BEFORE a lookup"), as the tests
stage does for HC41's no-dispatcher case. No `AuthFailure` value is added (R600C-5). The
refusal:

- comes after the owner-thread check and before every other `try_stage` check, since it
  needs no request state;
- happens before execute and before reservation, copy or post: no stage record or ordinal,
  no stage copy bytes, no writer unit, no body, settle or completion, and no new job
  ownership, permit acquisition, lease or reply;
- reads no UTC clock, no elapsed source and no SQL, and calls no directory port;
- changes nothing else: Q's state, cause, credits and stored facts stay as they were, and a
  later `try_stage` of a registered kind is judged as if the refused call had not happened.

Because the list is fixed at binding and both `try_stage` paths check it, no stage record
of a foreign kind exists, so entry, facade calls and completion (C:223–224) need no
separate phase check. A host without the check fails HC41's foreign-phase row. C:631
(HC41 oracle) now reads: "No registration refuses before job ownership/post. Host phase
rejects before execute: a `try_stage` of a kind outside the dispatcher's registered list
refuses `unavailable` under RC20." The rest of the HC41 row is unchanged.

HC41 foreign-phase rows. The consumer of `sign_in` registers {`initial_read`,
`accept_verified`}. Q is admitted and live, its password work ended.

| Case | Input | Required |
| --- | --- | --- |
| Foreign kind, handle | One `q.try_stage(k, …)` for each k of `upgrade_read`, `upgrade_check_before`, `upgrade_check_after`, `save_upgrade`, and each value outside the six (6, 255) | `unavailable`. Auth inspection and host `accepted_units` equal their values before the call; no body, settle or directory call; Q live with no cause. |
| Foreign kind, completion | The same kinds, one per row, through `AuthCompletion::try_stage` inside the completion of a committed `initial_read` stage | `unavailable`; inspection inside the completion is unchanged across the call; after a bounded drain only the first stage's body and settle exist. |
| Registered control | `q.try_stage(initial_read, …)`, then `accept_verified` from that stage's completion | Both admitted; each runs one body whose `StageView::kind` is the posted kind. |

Mutant: a host that skips the membership check posts the foreign stage, so its body runs
and the row fails. Evidence level: simulated (R4).

## R8. Recorded decisions (advisor 600.1, no further ask)

**G4:** a test-only budget injector in `testing::`, linked into test targets only, stands
in for SESSION-012 (#606) as C:124 allows; one row proves `try_begin_auth` refuses with no
budget registered. **G5:** HC31, the HC33 raw part, HC35, HC37 and HC40 move to #1127;
#600 covers host-owned job erasure only (E28, E30). **G6:** Stage 1 is two tests PRs, T1a
(~780 lines) and T1b (~610). **G7:** permit exclusion uses two simulated acquirers of the
one host permit, a recorded limitation; real setup/reset/recovery acquirers stay with
API-014 (#603). **G9:** no closure line; `api-host-native-debug` builds only in `native`.

## R9. Examples to re-derive after approval

HC11–HC13 use §R4's comparison; HC15 is §R3's three cases; HC17 uses §R2 (no completion
clock); HC41 and HC45 use §R1's single-unit stage; HC24 the shipped storage deactivation;
HC05 and every final-response row §R1's finish rule. New rows: no producer → `unavailable`
(§R4), ordered peer → `ordered_peer` (§R5). Every admitted-path row of #600 is simulated
(§R4); #1129 converts rows under part 2's conversion rule; HC32, HC34 and HC33's job part
use the `testing::` producer. Other rows keep v1 oracles.
