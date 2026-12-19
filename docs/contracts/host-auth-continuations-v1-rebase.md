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
at `a2639aaf837740ef87009a391eda86de9aa0dffe`. The rebase is three files under the 300-line
limit: this one (§R0–§R1), [part 2](host-auth-continuations-v1-rebase-part-2.md)
(§R2–§R4) and [part 3](host-auth-continuations-v1-rebase-part-3.md) (§R5–§R9).

**Superseded v1 clauses (by line):** C:30–31 (audit rows), C:52–53 ("installation
generation"), C:144–145 (stage-kind list, RC20), C:146–153 (execute/complete binding),
C:196 ("policy/generation, installation/readiness"; the phase part under RC20),
C:202–203 (`clock()`), C:211 and C:275–293 (admission owner
and order; §R4–§R5, route 1-A), C:234–241 (execution binding and transaction
ownership), C:258–264 (generation form only), C:309–313 (comparison mechanism only),
C:348–354 ("host-owned transaction"; C:349 "alongside existing guarded installation
operations" is removed, §R3), C:359 (bound read result, RC18), C:380–382 (finalization
and pre-COMMIT read), C:388–395 (host installation-truth table), C:416–417 ("schema8
startup"), C:444–448 (publication scope), C:605 (HC15 oracle), C:631 (HC41 oracle, RC20).
C:32 and C:383–386 are kept (R0). C:137–138 are kept (§R6).
Rule rows below map each one.

**Fail-closed rule.** Each guarantee a removed facade carried survives through a shipped
mechanism named here, or the operation refuses. No removed host facade is restored and no
merged import changes. §R4 names the one point that needed an additive SESSION-010 hook
(S1, advisor 600.2); #1129 adds it under route 1-A (advisor 1129.1), and production stays
`unavailable` until #1280 registers the AUTH route.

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
| C:211, C:275–293 `try_begin_auth(scope, borrowed_input)` on IO "while the SAME scope is live" | `session_ingress.cpp:246–257` release retires raw bytes and revokes the scope before the handoff leaves IO; `session_policy.hpp:86–87` Qt-only policy | §R4–R5 (route 1-A, #1129): the additive SESSION-010 AUTH hook reserves on IO and decodes in two passes inside the live scope; the Qt step admits with the carried Pin. S1 is resolved; production stays `unavailable` until #1280. |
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
   stored ones (the matching read; RC1 note: Ruling 600.5 names items 1 and 3. Item 2 is
   r3's existing case (R:86, "a matching `read_bound_local_credential`"), which 600.5 does
   not mention. It is equally fail-closed: the host compared fresh facts in the same
   transaction. It is kept, as advisor ruling 600.6 confirms: without it a login with no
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
6. a `resolve_original_username` whose directory answer is `missing`. The facade reads the
   selected installation facts internally in that same transaction, as for item 4; if Q has no
   stored facts yet, this read stores them, otherwise they must equal the stored facts. It
   returns only `missing` to the consumer. Any non-value outcome of that internal read is a
   failed comparison, as for item 4.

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
  belong to ACCESS-008 (#585). Absent directory entry, absent account, absent credential, disabled access and an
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

### SESSION-002 lifecycle dispatch on Q

After password work and all borrows drain, `AuthRequestHandle::try_lifecycle` on Qt
admits only the compiled lifecycle operation for that original handoff. It is
separate from auth stages. RC20, stage mutation rules and `finish_auth` are unchanged.
Use Q's next nonwrapping ordinal and charge its existing attempt, record,
payload, writer and response budgets
before posting or copying. Carry its actual identity, original deadlines, Pin,
installation facts, cancellation, settlement and reply latches through drain.
Apply the same entry, readiness, elapsed, stop, peer and policy gates throughout,
with the queue-entry cutoff applying only at entry.
Refused entry or admission without a writer result unwinds unaccepted resources
without fabricated settlement, completion or retry.

Forward one matched prepared unit through this host's real writer wrapper. In its
one transaction bind a fresh account-session read scope and compare Q's original
directory selection, binding and revision and §R3 installation facts before use.
The lifecycle service rechecks the exact login reservation at mutation.
Failed comparison (including compared rollback) still ends Q unavailable. The
unit may roll back a domain refusal. On success commit synchronously and return
the exact private [lifecycle §7](session-lifecycle-v1.md) typed envelope.
Settle once from the actual matching SqliteWorkResult even under withholding,
before any eligible emission. Preserve writer truth and the original success bar.

Only normal, committed, error-free exact completion with fresh gates in the same
uninterrupted turn may claim Q's once-only reply latch for the synchronous private
emitter. Apply §R2 and lifecycle §8 immediately before emission. Keep the bearer
out of OwnedReply. Suppress and erase on gate failure, erase after use even on
throw, and never retry a lost or uncertain delivery or undo its commit. End or
cancel Q promptly on final decision or abandonment and drain outstanding charges.
Wire encoding remains with #264/#973.
