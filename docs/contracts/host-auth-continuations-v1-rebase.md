# Bounded host authentication continuations v1: rebase onto boundary revision 2

#600 (API-013), advisor rulings 600.1 and 600.2 option (a); contract-rebase revision r2. Base main
`03ec357594eed1e12090948f8711b389adf9dfc7`. Continues
[host-auth-continuations-v1.md](host-auth-continuations-v1.md) (cited `C:<line>` at
that base) and imports the shipped
[consumer boundary revision 2](api-host-lifecycle-boundary-v1.md) (cited `B:<line>`).
C:17 says the v1 rules "still target the historical boundary and require rebase in
API-013; they do not restore removed host scopes/finalization/generation/clock
facades". This file is that rebase. Where a sentence of v1 is listed below, this text
governs; every other v1 rule, and every imported contract, stays binding unchanged.
Source citations are files at the base commit. DOCUMENT ONLY: no test or runtime.

**Superseded v1 clauses (by line):** C:30–32 (audit rows), C:52–53 ("installation
generation"), C:146–153 (execute/complete binding), C:196 ("policy/generation,
installation/readiness"), C:202–203 (`clock()`), C:211 and C:275–293 (admission owner
and order; see §R4 for the open part), C:234–241 (execution binding and transaction
ownership), C:256–264 (generation form only), C:309–313 (comparison mechanism only),
C:348–354 ("host-owned transaction"), C:380–386 (finalization and pre-COMMIT read),
C:388–395 (host installation-truth table), C:416–417 ("schema8 startup"), C:444–448
(publication scope), C:605 (HC15 oracle). Rule rows below map each one.

**Fail-closed rule of this rebase.** Each guarantee a removed facade carried survives
through a shipped mechanism named here, or the affected operation refuses. No removed
host facade is restored and no merged import changes; §R4 lists the single point where
that is not possible today (S1, an open limitation under advisor 600.2, follow-up #1129).

## R0. Rule map

| v1 rule (quoted) | Boundary rev 2 as shipped | Guarantee kept by / refusal |
| --- | --- | --- |
| C:30 "`CommandDispatcher::execute/complete`, `Execution`, `Transaction`, `Publication` are explicit unimplemented host stubs. `AccountSessions` exposes ONLY read_installation/replace_installation_epoch" | B:63–65 "these replace the historical Execution/Transaction/AccountSessions/Publication/complete surface"; `api_host.hpp:214–278` `CommandHandle` input/forward/finish, implemented in `api_host.cpp` | Audit row obsolete. Auth builds on the shipped forward wrapper (§R1). |
| C:31 "Factory and converter remain explicit stubs" | `api_host_elapsed_linux.cpp:23` calls `clock_gettime(CLOCK_MONOTONIC)`; B:170 "Host owns ONE read-only Linux CLOCK_MONOTONIC source" | `AuthElapsed` (C:422–431) forwards that one source; unchanged otherwise. |
| C:146–153 `execute(AuthExecution&, StageView)` "in the fresh stage binding"; `settle`; `complete(AuthCompletion&, …)` "after fresh completion checks" | B:103–104 "`CommandHandle` declares input(), forward(existing Work,WorkCompletion) and finish … Units own BEGIN/COMMIT/rollback"; `api_host.cpp:676–720` forward wrapper | §R1: each stage is one host-internal Engine record with exactly one unit through the same wrapper. |
| C:202–203 "`AuthExecution::clock()` exposes the SAME revocable CurrentSessionClock binding as ordinary Execution" | B:56 "no host session clock/sampler/facade. SESSION-009 (#582) owns revocation…"; `session_clock.hpp:80` `HostClock::bind(const SqliteWorkContext &)` | §R2: `clock()` returns `HostClock::bind(ctx)` of the stage's body context. Completion has no clock. |
| C:234–241 "Each admitted wrapper makes a NEW nonreentrant owner execution binding … at most one begin/transaction" | B:104 "Units own BEGIN/COMMIT/rollback"; B:147 rule (i) | §R1: the auth stage unit body (API-013 code) owns its one BEGIN/COMMIT; the consumer gets only named facades. |
| C:380–382 "one real BEGIN, actual bounded unit access, and a final selected installation read INSIDE the same transaction AFTER all mutations and immediately BEFORE actual COMMIT" | B:48 "no host generation/mutation facade/precommit reread" | §R3: dropped; replaced by STORAGE-020's in-statement fence and same-transaction facts. |
| C:388–395 "The host completion owns current installation truth … Bind the staged selected installation facts … advances nonwrapping generation" | B:48, B:234 "No host generation fence"; B:263 "Host has no source-rebind/publication facade" | §R3: no host installation binding. Unknown outcome uses the shipped storage deactivation. |
| C:52–53 AuthRequest owns "installation generation" | as above | §R3: replaced by the original's installation facts plus its SESSION-010 Pin. |
| C:196 host checks "policy/generation, installation/readiness" | B:36–37 activation; `Inspection::storage_active` | Policy: §R4. Installation: §R3. Readiness: storage active, else refuse `unavailable`. |
| C:258–264 generation "`g`+canonical U64 decimal<=21 bytes … Same generation requires the SAME live producer/immutable snapshot" | `session_policy.cpp:102–104` `"g" + std::to_string(generation)`; `:278–284` | §R4: identical form; no change. |
| C:309–313 "compare original snapshot/producer against the actual current producer" | `session_policy.cpp:303–305` `is_current`; precedent `session_host.cpp:76–81` | §R4. |
| C:211, C:275–293 `try_begin_auth(scope, borrowed_input)` on IO "while the SAME scope is live" | `session_ingress.cpp:246–257` release retires raw bytes and revokes the scope before the handoff leaves IO; `session_policy.hpp:86–87` Qt-only policy | §R4–R5: admission on Qt with the carried Pin. Plaintext transfer: S1 (open limitation, #1129). |
| C:348–354 facades "in its actual host-owned transaction" | B:104 | §R1: the transaction belongs to the auth stage unit, not to a host facade. |
| C:416–417 "Ordinary schema8 startup remains API-001's inspect/read/acknowledgment chain" | B:25–37 catalog inspection then installation read on the current compiled head | Read "schema8" as the current compiled head; the chain is unchanged. |
| C:444–448 "enters a FRESH synchronous publication scope" | B:72–75 response leases; `Transport::handoff(ResponseLease)` | §R1: `finish_auth` hands off a nonsecret reply through the shipped lease path; secret bearers refuse (C:449–450 already excludes them). |
| C:605 HC15 "Host binds F, advances generation, revokes Q/old source before new entry" | B:48, B:234 | §R3 revised HC15. |

## R1. Stage execution on the shipped engine

An auth stage is a host-internal Engine record (the `Record` of `api_host.cpp:65–82`)
that is not a `CommandHandle` command and has no `CommandDispatcher` callback. It enters
the same one-at-a-time order (B:93 "One command is active at a time") and forwards
exactly ONE unit through the same wrapper as `Engine::forward` (`api_host.cpp:676–720`).
Rule (i) (B:147) therefore holds: no command enters between a stage's entry and its
completion, and ordinary commands and diagnostics may enter between stages. The original
`AuthRequest` is not an Engine record; it holds the association, permit, Pin and lease
across worker waits. It never becomes an idle `CommandHandle` (B:144 rule (f) "No idle
continuation service" is unchanged).

- **Entry.** The stage's queue deadline is its admission plus 5000 ms clipped as C:82
  says; it is checked at entry only (C:226). Entry checks also stop, disconnect, Pin
  (§R4), activation and elapsed, as B:94–95 lists for commands.
- **Body.** The unit body is API-013 code. It begins the one transaction itself (B:104),
  constructs `SqliteAccountSessionUnit` on the unit's `SqliteWorkSession`, builds the
  `AuthExecution` facades over it, calls the consumer's `execute(AuthExecution&,
  StageView)`, and commits or rolls back. The consumer never receives the
  `SqliteWorkContext`, session, unit or writer (C:352–353 unchanged). Facades revoke when
  `execute` returns or throws, before COMMIT. A consumer exception rolls back if no COMMIT
  was attempted; the actual result is whatever the writer reports.
- **Completion.** The supplied completion runs on Qt after ticket revocation and the
  `writer_completed` observation (B:148 rule (j)). It calls `settle` once for every
  writer-accepted stage, then `complete` only for committed, `WorkError::none`, value
  present, matched envelope and fresh checks. The reply-eligibility partition B:110–126
  applies per stage: outcome_unknown or abnormal commit withholds; withholding latches for
  the original request.
- **Refused admission.** A refused `enqueue_work` runs no body, no completion, no settle
  (B:142 rule (d); C:243–248 unchanged).
- **Final response.** `finish_auth` reserves and hands off one nonsecret reply through
  the shipped `ResponseLease`/`Transport::handoff` path, at most once (C:454–458
  deadlines unchanged). No new publication scope exists.

## R2. Clock

`AuthExecution::clock()` returns `HostClock::bind(ctx)` (`session_clock.hpp:80`) for the
running stage's `SqliteWorkContext`. Because the stage body runs inside the shipped
wrapper, `HostBindingAccess::enter_body` (`api_host.cpp:682`) has opened the scope for
this record and unit, so the binding is the SAME SESSION-009 binding ordinary units get
(`session_clock.hpp:61–64` "bind accepts ONLY the context currently entering this Host's
actual prepared unit"). The handle expires at body exit, so it cannot cross a worker wait
(C:236–239 kept). `AuthCompletion` has no clock: `bind_completion` takes a
`CommandHandle`, which a stage does not have, and no completion rule in v1 needs UTC
(C:447–450 leaves publication UTC to lifecycle). A completion that needs UTC refuses.

## R3. Installation truth without a host generation

- **Pre-COMMIT read dropped.** The only mutation API-013 forwards is
  `replace_password_upgrade`. It compares the full expected facts against the facts it
  reads in the same transaction (`sqlite_account_sessions.cpp:1250` `!same(old->installation,
  expected.installation)` → `stale`) and its UPDATE carries the fence
  (`:1256`; `:784–792` `i.session_epoch_ref=f.installation_epoch AND
  i.revision_ref=f.installation_revision`). The guarantee of C:380–382 (no auth mutation
  commits against changed installation facts) is kept by that statement-level fence.
  Read stages return facts read in their own transaction (`read_local_credential`,
  `:955–964`); they mutate nothing.
- **Original facts replace the generation.** `AuthRequest` stores the complete
  installation facts (reference, epoch, revision) from its first credential read and its
  SESSION-010 Pin. Every later stage compares its freshly read facts against them; any
  difference, including a revision-only change, refuses the stage with no positive reply
  and ends Q `unavailable`. This is stricter than C:394's revision-only refresh; v1's
  refresh needed the removed binding, so it becomes a refusal.
- **Unknown outcome.** The shipped wrapper sets `storage_active = false` on
  outcome_unknown (`api_host.cpp:705`) and the writer fail-closes; later stage entries
  refuse. This keeps C:395. No host source rebind exists (B:263).
- **Revised HC15.** Stimulus as C:605. Required: the E→F transaction commits through an
  ordinary forwarded unit; Q's next stage may enter and read F, then refuses before any
  positive reply or mutation; a save stage returns `stale` from storage; Q ends
  `unavailable`. No host generation advances. Neither clears clock or restore holds.
  The difference from v1 (the stage enters and reads before refusing) is recorded.

## R4. SESSION-010 mapping (G2)

**RequestIngressScope** means the SESSION-010 `Binding::Scope` of one live
(connection, sequence) (`session_ingress.hpp:87–92`) while it is live, and afterwards the
`Handoff` its release returns: `Provenance{pin, listener, connection, sequence, peer
address, peer port, fields, projection}` (`:32–38`). The generation is
`Snapshot.generation` (u64) with reference `"g" + decimal` (`session_policy.cpp:104`),
exactly C:259's form; exhaustion stops the policy (`:279–281`), as C:260 requires.

**Comparison.** `Policy::is_current(pin)` (`session_policy.cpp:303–305`) returns true
only if the pin's `owner` equals this policy's owner identity, active readiness is
confirmed with the bound producer, the policy is neither stopped nor latched, and
`pin == snapshot_`: the same live immutable snapshot object, which carries the facts,
generation and reference. C:261–262 "Same generation requires the SAME live
producer/immutable snapshot, not string equality across owners/restarts" is that test.
It does not check suspension, so admission (C:285 "A policy suspension … loses") uses
`is_current(pin) && acquire() == pin` (`:297–300`, `acquire` returns null while
suspended). Every later stage entry, port use, completion and `finish_auth` uses
`is_current(pin)`. Precedent: `session_host.cpp:78` `policy.is_current(handoff.provenance.pin)`.

**Same scope live versus release.** Begin-before-release is not possible without
changing SESSION-010: the only live-scope code is `Binding::visit` inside the exclusive
capture callback (`account_capture.hpp` "an existing foreign hook is a conflict"), and
`is_current` is Qt-only (`session_policy.hpp:86–87`). Carrying the Pin through the
handoff works for every nonsecret admission fact: policy identity, peer provenance and
purpose. API-013 adopts it (§R5). C:12's import of account-ingress v1 R2 is unchanged.

**S1: open limitation (advisor 600.2, option (a)).** The password plaintext cannot
follow either option with SESSION-010 as shipped:

- `session_ingress.cpp:246–255`: `Binding::release` first calls
  `const auto disposition = bh::ingress::retire(request);`, then
  `scope->live = false; // revoke before any publication of the result` and
  `scope->pin.reset();`. The raw request is gone before the handoff reaches Qt.
- `session_ingress.hpp:47–50`: `struct Handoff { Outcome outcome; Provenance provenance; };`
  has no password-bearing field. Shipped SESSION-010 also has no AUTH route purpose
  (`session_transport.hpp:12`).
- C:12 imports account ingress v1 R2 "unchanged", and C:19 keeps its "no raw-request
  replay"; the bytes cannot be re-read after release.
- C:289: "Only successful reservation permits the one guarded job allocation/decode".
  The Qt reservation (§R5) therefore cannot precede a decode that has to run on IO before
  release.

**Interim (binding).** Production `try_begin_auth` has no password producer. It answers
`unavailable` and reserves and admits nothing: no association, no permit, no request or
stage record, no job allocation, no lease. T1a must contain a row proving exactly this:
with no producer registered, `try_begin_auth` returns `unavailable`, the permit stays free,
no job exists and `inspect()` shows no new association or lease.

**Simulated producer.** For E28 and E30 (host-owned job erasure) the job is filled only
through a seam in the `testing` namespace, linked only into test targets. It is a
simulated producer and the PR body names it so; it proves no real transfer.

**Follow-up.** #1129 [API-013-PWD] "Password producer for host auth continuation"
(Planned, tier A) decides between an additive SESSION-010 hook and the #1127 adapter
route. It blocks #585 (ACCESS-008). Nothing in this rebase changes a merged import.

## R5. Admission owner thread and header text (G3)

Admission is two steps; neither waits for the other thread.

```cpp
// api_host_auth.hpp (server-private: it names session_policy::Pin). Additive.
// IO owner of the peer only. Inert token naming one live peer association; it
// reserves nothing and grants no authority. wrong_thread/disconnected/stopping.
Result<AuthPeer> Ingress::auth_peer(const PeerLease &);
// Qt owner thread only (the SESSION-010 policy owner). ONE synchronized step under
// the host lock: pin current (is_current && acquire()==pin), peer live, purpose
// compiled and dispatcher registered, transport budget registered (G4), auth
// request <= AuthLimits::requests within host associations/per_peer, permit free,
// request + first-stage records, initial payload/response/control reserves.
// Any refusal reserves nothing. Refusals: wrong_thread, stopping, unavailable,
// resource_limit, busy (permit), expired, disconnected, elapsed_unavailable.
Result<AuthRequestHandle> AuthHost::try_begin_auth(AuthPeer, const session_ingress::Handoff &,
                                                   AuthPurpose);
```

The transport calls `auth_peer` and SESSION-010 `release` on IO in the same request
callback and posts both to Qt through the existing handoff sink
(`session_host.hpp` `HandoffSink`). C:485 stays: the auth body never passes through
`Ingress::try_submit`, `CommandView` or `OwnedReply`. The C:84 capture credits and all
IO-side raw ownership belong to #1127.

## R6. `AuthLimits` (G10)

`AuthLimits` is an interface point in `Options`. Production defaults equal the v1 caps
exactly: requests 32 (C:73), stage records 32 (C:74), stage attempts 16 (C:75), stage
command and reply 65536 each (C:76), retained stage copies 8388608 (C:77), control 256
per record and 16384 total (C:78), pipeline 10000 ms (C:80), lease 12000 ms and margin
2000 ms (C:81), stage entry 5000 ms (C:82), handoff 5000 ms (C:83), job password 1024
bytes (C:486). Permits (one) and waiting jobs (zero) are fixed, not limits (C:79). Start
refuses `invalid_options` for any zero value, any value above its default, or a broken
inequality (requests <= associations; auth plus ordinary wrappers <= writer
`pending_batches`). Tests may only reduce values.

## R7. Stage kinds (G8)

The C:218–220 names (initial_read, accept_verified, upgrade_read,
upgrade_check_before, upgrade_check_after, save_upgrade) are identifiers only. Each
stage carries an opaque bounded payload and returns an opaque bounded result, each at
most the stage command/reply limit. Shapes belong to the registered consumer (ACCESS-008).

## R8. Recorded decisions (advisor 600.1, no further ask)

- **G4.** A test-only budget injector in `testing::`, linked into test targets only,
  stands in for SESSION-012 (#606), as C:124 allows. One row proves `try_begin_auth`
  refuses when no budget is registered.
- **G5.** HC31, the HC33 raw part, HC35, HC37 and HC40 move to #1127. #600 covers
  host-owned job erasure only (E28, E30).
- **G6.** Stage 1 is two tests PRs after this rebase: T1a (~780 lines) and T1b (~610).
- **G7.** Permit exclusion uses two simulated acquirers of the one host permit. Real
  setup/reset/recovery acquirers stay with API-014 (#603). Recorded as a limitation.
- **G9.** No closure line: `api-host-native-debug` builds only in the CI `native` job.

## R9. Examples to re-derive after approval

HC11, HC12 and HC13 use §R4's comparison. HC15 is replaced by §R3. HC17 uses §R2 (no
completion clock). HC41 and HC45 use §R1's single-unit stage record. HC24 uses the
shipped storage deactivation. HC33's job part, HC32 and HC34 depend on S1 and use the
`testing::` job seam only. All other HC rows keep their v1 oracles.
