# Bounded host authentication continuations v1: rebase onto boundary revision 2

#600 (API-013), advisor rulings 600.1, 600.2 option (a) and 600.4; contract-rebase
revision r3 with corrections RC1–RC20 folded. Base main `03ec357594eed1e12090948f8711b389adf9dfc7`. Continues
[host-auth-continuations-v1.md](host-auth-continuations-v1.md) (cited `C:<line>` at
that base) and imports the shipped
[consumer boundary revision 2](api-host-lifecycle-boundary-v1.md) (cited `B:<line>`).
C:17 says the v1 rules "still target the historical boundary and require rebase in
API-013; they do not restore removed host scopes/finalization/generation/clock
facades". This file is that rebase. Where a sentence of v1 is listed below, this text
governs; every other v1 rule, and every imported contract, stays binding unchanged.
Source citations are files at the base commit. DOCUMENT ONLY: no test or runtime.

**Folded corrections (#1129, advisor 1129.1 Q1).** Corrections RC1–RC20 of #600 (rulings
600.5–600.10, 600.14 and owner item F, 3 Dec 2026) are folded into the sections they
corrected; each is tagged `(RCn)` where it now stands, and withdrawn ones (RC2, RC6, RC3's
first fix, RC9's second) no longer bind. No obligation changed in the fold. `R:<line>` in
this text, in source comments and in other contracts cites revision r3 at
`b656829839a95e30a48823d2ab212e932faba5bc`; `H:<line>` cites `server/src/api_host_auth.hpp`
at `a2639aaf837740ef87009a391eda86de9aa0dffe`.

**Superseded v1 clauses (by line):** C:30–31 (audit rows), C:52–53 ("installation
generation"), C:144–145 (stage-kind list, RC20), C:146–153 (execute/complete binding),
C:196 ("policy/generation, installation/readiness"; the phase part under RC20),
C:202–203 (`clock()`), C:211 and C:275–293 (admission owner
and order; see §R4 for the open part), C:234–241 (execution binding and transaction
ownership), C:258–264 (generation form only), C:309–313 (comparison mechanism only),
C:348–354 ("host-owned transaction"; C:349 "alongside existing guarded installation
operations" is removed, §R3), C:359 (bound read result, RC18), C:380–382 (finalization
and pre-COMMIT read), C:388–395 (host installation-truth table), C:416–417 ("schema8
startup"), C:444–448 (publication scope), C:605 (HC15 oracle), C:631 (HC41 oracle, RC20).
C:32 and C:383–386 are kept (R0). C:137–138 are kept (§R6).
Rule rows below map each one.

**Fail-closed rule.** Each guarantee a removed facade carried survives through a shipped
mechanism named here, or the operation refuses. No removed host facade is restored and no
merged import changes; §R4 names the one point not possible today (S1, open limitation
under advisor 600.2, follow-up #1129).

## R0. Rule map

| v1 rule (quoted) | Boundary rev 2 as shipped | Guarantee kept by / refusal |
| --- | --- | --- |
| C:30 "`CommandDispatcher::execute/complete`, `Execution`, `Transaction`, `Publication` are explicit unimplemented host stubs. `AccountSessions` exposes ONLY read_installation/replace_installation_epoch" | B:63–65 "these replace the historical Execution/Transaction/AccountSessions/Publication/complete surface"; `api_host.hpp:214–278` `CommandHandle` input/forward/finish, implemented in `api_host.cpp` | Audit row obsolete. Auth builds on the shipped forward wrapper (§R1). |
| C:31 "Factory and converter remain explicit stubs" | `api_host_elapsed_linux.cpp:23` calls `clock_gettime(CLOCK_MONOTONIC)`; B:170 "Host owns ONE read-only Linux CLOCK_MONOTONIC source" | `AuthElapsed` (C:422–431) forwards that one source; unchanged otherwise. |
| C:32 "Do not bypass host elapsed ownership by constructing another source" | B:170 as above | Kept unchanged: `AuthElapsed` uses the host's one source, never a new one. |
| C:146–153 `execute(AuthExecution&, StageView)` "in the fresh stage binding"; `settle`; `complete(AuthCompletion&, …)` "after fresh completion checks" | B:100–104 "`CommandHandle` declares input(), forward(existing Work,WorkCompletion) and finish … Units own BEGIN/COMMIT/rollback"; `api_host.cpp:676–720` forward wrapper | §R1: each stage is one host-internal Engine record with exactly one unit through the same wrapper. |
| C:202–203 "`AuthExecution::clock()` exposes the SAME revocable CurrentSessionClock binding as ordinary Execution" | B:56 "no host session clock/sampler/facade. SESSION-009 (#582) owns revocation…"; `session_clock.hpp:80` `HostClock::bind(const SqliteWorkContext &)` | §R2: `clock()` returns `HostClock::bind(ctx)` of the stage's body context. Completion has no clock. |
| C:234–241 "Each admitted wrapper makes a NEW nonreentrant owner execution binding … at most one begin/transaction" | B:104 "Units own BEGIN/COMMIT/rollback"; B:147 rule (i) | §R1: the auth stage unit body (API-013 code) owns its one BEGIN/COMMIT; the consumer gets only named facades. |
| C:380–382 "one real BEGIN, actual bounded unit access, and a final selected installation read INSIDE the same transaction AFTER all mutations and immediately BEFORE actual COMMIT" | B:48 "no host generation/mutation facade/precommit reread" | §R3: dropped; replaced by STORAGE-020's in-statement fence, same-transaction facts and the single-mutation rule. |
| C:383–386 "Budget that read in cumulative SQL limits; block further facade calls during finalization/after terminal calls. No alternate commit escape exists. Stage the candidate in a private host record … No state event can interleave final checks and matched completion." | B:104; B:147 rule (i) | Kept, except that "Budget that read" lapses with the dropped read (C:380–382): facades revoke before COMMIT (§R1 Body), the stage body owns its one COMMIT, candidates stay in the private stage record, and rule (i) forbids any entry between a stage's body and its completion. |
| C:388–395 "The host completion owns current installation truth … Bind the staged selected installation facts … advances nonwrapping generation" | B:48, B:234 "No host generation fence"; B:263 "Host has no source-rebind/publication facade" | §R3: host facades compare against the original facts; `finish_auth` only from a comparing stage's completion (§R1). Unknown outcome uses the shipped storage deactivation. |
| C:52–53 AuthRequest owns "installation generation" | as above | §R3: replaced by the original's installation facts plus its SESSION-010 Pin. |
| C:196 host checks "policy/generation, installation/readiness" | B:36–37 activation; `Inspection::storage_active` | Policy: §R4. Installation: §R3. Readiness: storage active, else refuse `unavailable`. |
| C:258–264 generation "`g`+canonical U64 decimal<=21 bytes … Same generation requires the SAME live producer/immutable snapshot" | `session_policy.cpp:102–104` `"g" + std::to_string(generation)`; `:278–284` | §R4: identical form; no change. |
| C:309–313 "compare original snapshot/producer against the actual current producer" | `session_policy.cpp:303–305` `is_current`; precedent `session_host.cpp:76–81` | §R4. |
| C:211, C:275–293 `try_begin_auth(scope, borrowed_input)` on IO "while the SAME scope is live" | `session_ingress.cpp:246–257` release retires raw bytes and revokes the scope before the handoff leaves IO; `session_policy.hpp:86–87` Qt-only policy | §R4–R5: admission on Qt with the carried Pin. Plaintext transfer: S1 (open limitation, #1129). |
| C:348–354 facades "in its actual host-owned transaction, alongside existing guarded installation operations" | B:104 | §R1: the transaction belongs to the auth stage unit. §R3: no installation operation is exposed. |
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
continuation service" is unchanged). Auth runs only on unordered peers (§R5), so the
ordered-peer stamps, latches and close-notice order of corrections §1.3 never apply to
an auth stage.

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
- **Refused admission** runs no body, completion or settle (B:142 rule (d); C:243–248).

**Comparing stage (R600C-1, R600C-11, R600C-15; RC1, RC17).** A stage is a **comparing
stage** only if its body made, inside that stage's own transaction, at least one of these
host-facade calls, and made no failed comparison:

1. the **storing read**: the value-bearing `read_bound_local_credential` that establishes
   Q's original `StoredInstallationFacts` under RC17 (§R3). A value-bearing read after
   facts were already established by item 4 is not a storing read; it is item 2 if its
   facts match, and a failed comparison otherwise. Its facts are current in that
   transaction, so it counts as a successful comparison (R600C-15);
2. a later `read_bound_local_credential` whose freshly read installation facts equal the
   stored ones (the matching read; kept by ruling 600.6: without it a login with no
   upgrade could finish only in its storing stage, before verification);
3. a `replace_bound_password_upgrade` that passed the host check (§R3) and whose storage
   call returned a staged mutation, not `stale`;

and only if that stage then ended **committed, `WorkError::none`, value present**.

**Installation-comparing stage (R600C-17; RC7).** A stage is installation-comparing if it
ended committed, `WorkError::none`, value present and, inside its own transaction, the host
facade compared the installation facts with no failed comparison. That covers items 1–3,
and also:

4. a `read_bound_local_credential` whose storage answer is `missing`
   (`sqlite_account_sessions.hpp:21–22`). The facade reads the selected installation
   facts internally in that same transaction (`SqliteAccountSessionUnit::read_installation`,
   never exposed to the consumer, so R600C-10 is unchanged). If Q has no stored facts yet,
   this read stores them; otherwise they must equal the stored facts. The read needs no
   account facts and returns only `missing` to the consumer;
5. a `stale` save with unchanged installation facts (RC8 below).

**Failed comparison (RC1, RC7, RC8, RC12, RC16).** A failed comparison is any of: a
`stale` result from `replace_bound_password_upgrade` whose installation facts changed; a
refused bound read or bound save (§R3); a storage answer other than a value or `missing`
from a bound read (`invalid_data`, `unavailable`, `resource_limit`); a `missing` answer
whose internally read installation facts differ from the stored ones; any non-value
outcome of the facade's internal `read_installation` (items 4 and 5), returned (`missing`,
`invalid_data`, `unavailable`, `resource_limit`) or thrown (`AccountSessionInputFailure`,
`sqlite_account_sessions.hpp:60`; `SqliteWorkFailure`, `sqlite_writer.hpp:96`), recorded
in Q's private record before any exception propagates, so a consumer that catches it and
commits cannot make the stage installation-comparing; and a stage that made a comparison
call but whose actual result is `not_started`, `rolled_back` or outcome_unknown. A
`missing` answer with equal facts is not a failed comparison (item 4). The facade records
a failed comparison in Q's private record when it sees it: in the body for `stale` and the
refusals, in the supplied completion for the stage outcomes. A failed comparison ends Q
`unavailable` without reply. `finish_auth` refuses `invalid_completion` for the rest of Q,
including inside that stage's own completion. A recorded failed comparison is never
cleared by a later call. A stage with a failed comparison never reaches `complete`: the
stage result carries the failure and Q ends `unavailable` (R:79–80, "fresh checks"
includes this record). A `stale` result with unchanged installation facts does reach
`complete`, with a stage result that carries `stale` and Q's success bar, so that
`finish_auth(refusal)` can run there (item 5) (RC11).

**Stale save (R600C-19, R600C-23; RC8, RC12).** Every `stale` result from
`replace_bound_password_upgrade` marks Q's record success-barred, whatever the internal
read shows and before it is classified: no `success` finish is accepted for the rest of Q,
from this or any later stage. A later matching read (item 2) can then publish only a
nonsecret refusal. On every `stale` result the facade reads the selected installation
facts internally in the same transaction and compares them with the stored ones:

- **changed** (epoch or revision): a failed comparison; Q ends `unavailable`. HC15(a)
  (§R3) is this case;
- **unchanged** (a reset race, or a changed verifier, credential revision, account or
  access, `sqlite_account_sessions.cpp:1248–1254`): the stage counts as
  installation-comparing for a **nonsecret refusal only** (item 5). The consumer maps this
  to stale authentication (LA06, LA16; `local-login-authority-v1.md:466–471`), not to
  `unavailable`.

Required row: Q's save stage returns `stale` with unchanged installation facts (the
credential revision was changed by another committed unit). Inside that stage's
completion, `finish_auth(success)` refuses `invalid_completion` and no lease is handed
off; separately, `finish_auth(refusal)` is accepted and one lease is handed off.

- **Final response (R600C-1, R600C-14, R600C-18; RC4, RC7).** `finish_auth` declares its
  reply kind: `success` or nonsecret `refusal`. A **nonsecret refusal** may finish only
  inside the supplied completion of an installation-comparing stage (items 1–5); a
  **success** only inside the supplied completion of a comparing stage (items 1–3). Either
  is called by the consumer's `complete(AuthCompletion&, StageResultView)` (C:150; C:214
  'Once-only final publication decision on Qt'), inside that call, through
  `AuthCompletion`, in the stage's supplied completion and before the owner turn returns.
  `finish_auth` records the once-only decision and reserves the reply. The host makes that
  reply transport-owned after `complete` and the supplied completion return normally, in
  the same wrapper completion call, as `after_callback` does for commands
  (`api_host.cpp:476–493`, 'A chosen reply becomes transport-owned only after normal
  callback return'). The `ResponseLease` handoff therefore happens before that owner turn
  returns. It mirrors `api_host.hpp:243` "The last unit's supplied completion may finish"
  (RC9). Called anywhere else, including after a stage that made no comparison, it
  refuses `invalid_completion` and Q ends without reply. It then reserves and hands off
  one nonsecret reply through the shipped `ResponseLease`/`Transport::handoff` path, at
  most once (C:454–458 deadlines unchanged). No new publication scope exists.
- **Refusal replies (RC7, RC13).** A refusal-kind reply installs no acceptance, advances
  no lineage and carries no secret; which fixed refusal it is, and its public bytes,
  belong to ACCESS-008 (#585). Absent account, absent credential, disabled access and an
  unsuccessful password therefore all pass the same gate. A refusal decided off the writer
  has no finish point until the consumer runs such a stage. The host cannot inspect reply
  bytes, so the declared kind is a consumer obligation: a `refusal` reply's bytes come
  only from the consumer's fixed refusal set, never convey a successful login, acceptance
  or secret, and no success reply in any form is produced after Q's success bar.
  ACCESS-008 (#585) defines and proves that set; the host's gate is only as strong as
  this obligation.
- **Auth origin (R600C-25; RC14, RC19).** Q's auth origin, with its effective handoff
  deadline min(original deadline, completion + 5000 ms, transport deadline − 2000 ms
  margin, stop/peer deadline) (C:457–458), lives on the shared `Response` record that
  every `ResponseLease` of Q's reply references, not on one lease. Every `try_copy` copy
  shares it (`api_host.cpp:1387–1390`), so each copy's `take()` applies the same auth
  gates. The auth gate at `take()` is that deadline (RC10).
- **Ordering argument (RC5, RC7, RC19).** Accepted work "runs FIFO, one complete batch
  per queued dispatch, on the owner thread" (`sqlite-writer-v1.md:53–54`), and a
  completion "runs on the owner after the item leaves the pending count"
  (`writer-transactions-v1.md:83–85`). These premises are read from the shipped code:
  - **One dispatch runs body and completion.** `SqliteWriter::Impl::dispatch()`
    (`sqlite_writer.cpp:1473–1520`) pops one item, runs its body through `execute_work`,
    sets `active_ = false`, calls `schedule()` and then calls
    `complete(pending.work_completion, std::move(result))`, all in that one call.
  - **The next item is only queued.** `schedule()` posts the next dispatch with
    `QMetaObject::invokeMethod(writer_, [this] { dispatch(); }, Qt::QueuedConnection)`
    (`sqlite_writer.cpp:1369`), so no other writer body, from any writer client, runs
    until control returns to the event loop.
  - **Completion and reply are synchronous.** The host wrapper's completion
    (`api_host.cpp:698–727`) calls the supplied completion directly, then
    `after_callback`, which calls `deliver(r)` in the same call (`api_host.cpp:476–493`).
    Q's publication decision and its `ResponseLease` handoff both fall inside the
    comparing stage's dispatch call.

  With rule (i) no other command enters between the comparing stage's entry and its
  completion, so no other unit body runs between the comparison and `finish_auth`. An
  E→F unit is either (a) run before that stage's body, so that stage's in-transaction
  read or fence sees F and the comparison refuses (a failed comparison, which ends Q), or
  (b) run after that completion returns,
  so its body, commit, completion and any revocation it causes run in a later dispatch
  turn, after Q's publication decision and handoff. The publication therefore linearises
  before the change, exactly as under v1 C:394, where the generation advanced at that
  later completion and "before any new admission/publication" only. Because every finish
  point, refusal or success, is a stage that compared the installation facts in its own
  transaction, the argument covers refusals as well, and C:394 holds by construction.

## R2. Clock

`AuthExecution::clock()` returns `HostClock::bind(ctx)` (`session_clock.hpp:80`) for the
running stage's `SqliteWorkContext`. The stage body runs inside the shipped wrapper, whose
`HostBindingAccess::enter_body` (`api_host.cpp:682`) opened the scope for this record and
unit: the SAME SESSION-009 binding ordinary units get (`session_clock.hpp:61–64` "bind
accepts ONLY the context currently entering this Host's actual prepared unit"). It
expires at body exit and cannot cross a worker wait (C:236–239 kept). `AuthCompletion` has no clock: `bind_completion` takes a
`CommandHandle`, which a stage does not have, and no completion rule in v1 needs UTC
(C:447–450 leaves publication UTC to lifecycle). A completion that needs UTC refuses.

## R3. Installation truth without a host generation

- **Single mutation (R600C-10, normative).** `AuthExecution` exposes no installation
  operation. `replace_password_upgrade`, reached only through
  `replace_bound_password_upgrade`, is the only mutation an auth stage can make. C:349's
  "alongside existing guarded installation operations" is removed.
- **Pre-COMMIT read dropped.** `replace_password_upgrade` compares the full expected
  facts against the facts it reads in the same transaction
  (`sqlite_account_sessions.cpp:1250` `!same(old->installation, expected.installation)`
  → `stale`) and its UPDATE carries the fence (`:1256`; `:784–792`
  `i.session_epoch_ref=f.installation_epoch AND i.revision_ref=f.installation_revision`).
  One writer and one transaction, plus the single-mutation rule, leave no statement that
  could change the facts between that UPDATE and COMMIT. The guarantee of C:380–382 (no
  auth mutation commits against changed installation facts) is kept. Read stages return
  facts read in their own transaction (`read_local_credential`, `:955–964`).
- **The host facade owns the comparison (R600C-2; RC17).** `AuthRequest` stores the
  complete `StoredInstallationFacts` (reference, epoch, revision) exactly once, plus its
  SESSION-010 Pin, by whichever of these two paths establishes them first in a committed
  stage: the first `read_bound_local_credential` that returns a value, or the internal
  `read_installation` after a `missing` answer (§R1 item 4). They are never replaced.
  Every later bound read, value-bearing or `missing`, compares against them under this
  section and §R1. On every later call
  `read_bound_local_credential` compares the freshly read installation facts with the
  stored ones and, on any difference (including revision only), returns `unavailable`
  without giving the consumer any read result; Q ends `unavailable`.
  `replace_bound_password_upgrade` refuses `unavailable` without calling storage unless
  `expected.installation` equals the stored facts. This is stricter than C:394's
  revision-only refresh, which needed the removed binding, so it becomes a refusal.
- **Bound read (V600C-2; RC18).** C:359 now reads: "Call actual
  `read_local_credential(installation,account)` unchanged: same arguments, bounds and
  storage semantics (metadata-before-payload, the 256-byte account and revision caps, the
  127 verifier cap, full closure and source variant bounds). The host-facing result
  follows §R3 and §R1: the host comparison passes: a value is returned as the complete
  local/account/install facts and snapshot; a `missing` answer is returned as `missing`.
  These distinctions stay real. The comparison fails (any failed comparison under §R1,
  including a storage answer of `invalid_data`, `unavailable` or `resource_limit`): the
  host-facing result is `unavailable` and nothing of the storage answer is exposed." The
  rest of C:359 (bounds, "No attempt reference is invented by storage") is unchanged.
- **Unknown outcome.** The wrapper sets `storage_active = false` (`api_host.cpp:705`) and
  the writer fail-closes; later stage entries refuse, keeping C:395 (no rebind, B:263).
- **Revised HC15.** Q's original facts are E. An ordinary forwarded unit commits E→F.
  Then, one case each:
  - (a) Q's next stage calls `replace_bound_password_upgrade` with `expected` from its E
    read. The host check passes (E equals stored); storage returns `stale`; no mutation.
    The facade records a failed comparison: Q ends `unavailable`; `finish_auth` refuses
    (RC1).
  - (b) Q's next stage calls `read_bound_local_credential`. It reads F, the host refuses
    `unavailable` before any mutation or reply; Q ends `unavailable`.
  - (c) The consumer supplies `expected.installation` = F. The host refuses `unavailable`
    without calling storage.
  Cases (b) and (c) are failed comparisons too. In every case no host generation advances
  and nothing clears clock or restore holds.
  The difference from v1 (the stage enters and reads before refusing) is recorded.
- **Facts set once, example (V600C-1; RC17).** Q's first bound read answers `missing`;
  its internal read stores E (§R1 item 4) and the stage commits. An ordinary forwarded
  unit then commits E→F. Q's next stage calls `read_bound_local_credential`, which
  returns a value read with installation facts F. Required: F is compared with the stored
  E, the comparison fails, nothing of the read is exposed, Q ends `unavailable`, the
  stored facts stay E, and no `finish_auth` of either kind is accepted for the rest of Q.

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

**Pin release (R600C-8).** Q releases its Pin (`session_policy::release`) at its
terminal state (finish, cancellation, refusal or expiry) and at the first failed
`is_current`, whichever comes first. Effect on availability: a superseded snapshot that
Q still holds counts against `Budgets::retained_snapshots` (`session_policy.cpp:249–257`);
when a differing publish finds that budget full, the policy latches (`:274–276`) and
account ingress is unavailable until a later successful publish by the same `Policy`
clears the latch (`:284–294`, `latched_ = false`) (RC19). Q holds a superseded Pin at
most until its next check or its lease end (12000 ms), with at most 32 such requests;
composition must size `retained_snapshots` for that.

**Same scope live versus release.** Begin-before-release is not possible without
changing SESSION-010: the only live-scope code is `Binding::visit` inside the exclusive
capture callback (`account_capture.hpp` "an existing foreign hook is a conflict"), and
`is_current` is Qt-only (`session_policy.hpp:86–87`). Carrying the Pin through the
handoff works for the nonsecret admission facts: policy identity and peer provenance.
The purpose comes from the trusted compiled route table (§R5). API-013 adopts this.
C:12's import of account-ingress v1 R2 is unchanged.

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

**Simulated producer (R600C-3).** The simulated producer in the `testing` namespace is
the ONLY path to a successful `try_begin_auth`, for every admitted-path row, and it is
the only way the job is filled (E28, E30). It is defined in a translation unit linked
only into test targets. Production targets contain no registration entry point and no
symbol for it; their producer slot is always empty. The test review checks this on the
built production library by a symbol and link check. The PR body and the proof list
every row that uses it with evidence level "simulated", never "integrated". #1129 owns
converting those rows to real-producer rows.

**Follow-up.** #1129 [API-013-PWD] "Password producer for host auth continuation" (Planned,
tier A) decides between an additive SESSION-010 hook and the #1127 adapter; it blocks #585.

## R5. Admission owner thread and header text (G3)

Admission is two steps; neither waits for the other thread.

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
// registered dispatcher, simulated producer present (§R4), transport budget
// registered (G4), auth request <= AuthLimits::requests within host
// associations/per_peer, permit free (busy), request + first-stage records,
// initial payload/response/control reserves. Any refusal reserves nothing.
AuthResult<AuthRequestHandle> AuthHost::try_begin_auth(AuthPeer, const session_ingress::Handoff &,
                                                       AuthPurpose);
// Additive sink (R600C-7); session_host::HandoffSink stays unchanged.
using AuthHandoffSink = std::function<void(AuthPeer, session_ingress::Handoff, AuthPurpose)>;
```

**Purpose (R600C-7).** `AuthPurpose` comes only from the trusted compiled route table of
host composition (C:50–51 "trusted compiled purpose") (RC3): the transport maps the
request's bound route index to its compiled auth purpose on IO. No client field, handoff
value or SESSION-010 purpose supplies it. Stock composition has no auth route, consistent
with S1.

The transport calls `auth_peer` and SESSION-010 `release` on IO in the same request
callback and posts the token, the handoff and the purpose to Qt through the additive
`AuthHandoffSink`. **Ordered peers (R600C-4).** Login is HTTP; ordered peers are the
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

Header (additive), in `AuthStageDispatcher` (H:148–156):

```cpp
// RC20: the compiled stage kinds of this purpose, read once at binding.
virtual std::span<const StageKind> stage_kinds() const noexcept = 0;
```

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
(§R4), ordered peer → `ordered_peer` (§R5). Every admitted-path row is simulated (§R4);
HC32, HC34 and HC33's job part use the `testing::` producer. Other rows keep v1 oracles.
