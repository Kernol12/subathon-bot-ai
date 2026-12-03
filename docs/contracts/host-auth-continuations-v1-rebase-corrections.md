# Bounded host authentication continuations v1 rebase: corrections

#600 (API-013), advisor ruling 600.5 (fix round 2 of the tier A contract review),
after the re-check receipt `initial-recheck-b6568298-cbc3597a.md`. Corrects
[host-auth-continuations-v1-rebase.md](host-auth-continuations-v1-rebase.md) revision r3
at `b656829839a95e30a48823d2ab212e932faba5bc` (cited `R:<line>`), which is at the
300-line limit and is not edited further. Together the two files are one contract
revision (r4). A correction governs the rebase sentences it quotes; every other rebase
rule, [v1](host-auth-continuations-v1.md) (cited `C:<line>`) as the rebase leaves it,
and every imported contract stay binding unchanged. Source citations are files at base
main `03ec357594eed1e12090948f8711b389adf9dfc7`, unchanged at r3. DOCUMENT ONLY.

## RC1. Comparing stage and failed comparison (R600C-11, R600C-15)

**Old** (R:84–87): "`finish_auth` may run ONLY inside the supplied completion of a stage
whose body made a successful host comparison of the installation facts (§R3: a matching
`read_bound_local_credential` or a forwarded `replace_bound_password_upgrade`), committed
normally, …"

**New.** A stage is a **comparing stage** only if its body made, inside that stage's own
transaction, at least one of these host-facade calls, and made no failed comparison:

1. the **storing read**: Q's first successful `read_bound_local_credential`, which stores
   the original `StoredInstallationFacts` (R:130–132). Its facts are current in that
   transaction, so it counts as a successful comparison (R600C-15);
2. a later `read_bound_local_credential` whose freshly read installation facts equal the
   stored ones (the matching read of R:86, kept; see the note below);
3. a `replace_bound_password_upgrade` that passed the host check (R:136–137) and whose
   storage call returned a staged mutation, not `stale`.

and only if that stage then ended **committed, `WorkError::none`, value present**.

A **failed comparison** is any of: a `stale` result from `replace_bound_password_upgrade`;
a refused bound read or bound save (R:133–137); and a stage that made a comparison call but
whose actual result is `not_started`, `rolled_back` or outcome_unknown. The facade records
a failed comparison in Q's private record when it sees it: in the body for `stale` and the
refusals, in the supplied completion for the stage outcomes. A failed comparison ends Q
`unavailable` without reply. `finish_auth` refuses `invalid_completion` for the rest of Q,
including inside that stage's own completion. A recorded failed comparison is never
cleared by a later call. The consumer cannot see a `stale` stage as a success: the stage
result it gets carries the failure, and its `complete` does not run (R:79–80, "fresh
checks" includes this record).

**Note on the matching read.** Ruling 600.5 names items 1 and 3. Item 2 is r3's existing
case (R:86, "a matching `read_bound_local_credential`"), which 600.5 does not mention.
It is equally fail-closed: the host compared fresh facts in the same transaction. It is
kept, as advisor ruling 600.6 confirms: without it a login with no upgrade could finish
only in its storing stage, before verification.

**Old** (R:143–144): "(a) Q's next stage calls `replace_bound_password_upgrade` with
`expected` from its E read. The host check passes (E equals stored); storage returns
`stale`; no mutation."

**New:** "(a) Q's next stage calls `replace_bound_password_upgrade` with `expected` from its
E read. The host check passes (E equals stored); storage returns `stale`; no mutation.
The facade records a failed comparison: Q ends `unavailable`; `finish_auth` refuses."

Cases (b) and (c) (R:145–148) are unchanged: both are failed comparisons under this
correction, and both already end Q `unavailable`.

## RC2. Peer mode after admission (R600C-12)

Withdrawn by RC10 (ruling 600.8); R:63–65 and R:68–69 read as in r3.

## RC3. Citations (R600C-13)

**Old** (R:88): `It mirrors api_host.hpp:243 "The last unit's supplied completion may finish"`.
**New:** `It mirrors api_host.hpp:242 "The last unit's supplied completion may finish"`.

**Old** (R:251): `(C:51 "trusted compiled purpose")`.
**New:** `(C:50–51 "trusted compiled purpose")`.

## RC4. Caller of `finish_auth` and the handoff turn (R600C-14)

**Old** (R:87–88): "committed normally, in that same owner turn, after `complete`
returns."

**New:** "committed normally. The caller is the consumer's `complete(AuthCompletion&,
StageResultView)` (C:150; C:214 'Once-only final publication decision on Qt'), inside
that call, through `AuthCompletion`, in the stage's supplied completion and before the
owner turn returns. `finish_auth` records the once-only decision and reserves the reply.
The host makes that reply transport-owned after `complete` and the supplied completion
return normally, in the same wrapper completion call, as `after_callback` does for
commands (`api_host.cpp:476–493`, 'A chosen reply becomes transport-owned only after
normal callback return'). The `ResponseLease` handoff therefore happens before that
owner turn returns."

## RC5. Decisive premises of the ordering argument (R600C-14)

**Old** (R:93–95):

> Accepted work "runs FIFO, one complete batch per queued dispatch, on the owner thread"
> (`sqlite-writer-v1.md:53–54`), and a completion "runs on the owner after the item leaves
> the pending count" (`writer-transactions-v1.md:83–84`).

**New:** that sentence, followed by these premises, read from the shipped code:

- **One dispatch runs body and completion.** `SqliteWriter::Impl::dispatch()`
  (`sqlite_writer.cpp:1473–1520`) pops one item, runs its body through `execute_work`,
  sets `active_ = false`, calls `schedule()` and then calls
  `complete(pending.work_completion, std::move(result))`, all in that one call.
- **The next item is only queued.** `schedule()` posts the next dispatch with
  `QMetaObject::invokeMethod(writer_, [this] { dispatch(); }, Qt::QueuedConnection)`
  (`sqlite_writer.cpp:1369`), so no other writer body, from any writer client, runs until
  control returns to the event loop.
- **Completion and reply are synchronous.** The host wrapper's completion
  (`api_host.cpp:698–726`) calls the supplied completion directly, then `after_callback`,
  which calls `deliver(r)` in the same call (`api_host.cpp:476–493`). With RC4, Q's
  publication decision and its `ResponseLease` handoff both fall inside the comparing
  stage's dispatch call.

The rest of the argument (R:96–102) is unchanged. An E→F unit dispatched before the
comparing stage is seen by that stage's in-transaction read or fence (and, under RC1,
ends Q). An E→F unit dispatched later runs its body, commit, completion and any
revocation in a later dispatch turn, after Q's decision and handoff.

## Round 3 (advisor ruling 600.7)

Ruling 600.7, after the re-check receipt `initial-recheck2-087136ca-bee3b2dc.md`, frames
this round: #600 owns the publication gates; the exact public mapping of each refusal
stays with ACCESS-008 (#585). RC7–RC9 amend RC1–RC3 by quoted text, as above.

## RC6. Ordered-peer check at the IO admission point (R600C-16)

Withdrawn by RC10 (ruling 600.8), with its row part (c).

## RC7. One publication gate for refusals and successes (R600C-17, R600C-18)

**Installation-comparing stage.** A stage is installation-comparing if it ended
committed, `WorkError::none`, value present and, inside its own transaction, the host
facade compared the installation facts with no failed comparison. That covers RC1's
items 1–3, and also:

4. a `read_bound_local_credential` whose storage answer is `missing`
   (`sqlite_account_sessions.hpp:21–22`). The facade reads the selected installation
   facts internally in that same transaction (`SqliteAccountSessionUnit::read_installation`,
   never exposed to the consumer, so R600C-10 is unchanged). If Q has no stored facts yet,
   this read stores them; otherwise they must equal the stored facts. The read needs no
   account facts and returns only `missing` to the consumer;
5. a `stale` save with unchanged installation facts (RC8).

**Gate.** `finish_auth` declares its reply kind: `success` or nonsecret `refusal`.

- A **nonsecret refusal** may finish only inside the supplied completion of an
  installation-comparing stage (items 1–5), through `complete` as RC4 says.
- A **success** may finish only inside the supplied completion of a comparing stage under
  RC1 (items 1–3), as before.
- Any other call refuses `invalid_completion`, and Q ends without reply.

A refusal-kind reply installs no acceptance, advances no lineage and carries no secret;
which fixed refusal it is, and its public bytes, belong to ACCESS-008 (#585). Absent
account, absent credential, disabled access and an unsuccessful password therefore all
pass the same gate. A refusal decided off the writer has no finish point until the
consumer runs such a stage. Because every finish point is a stage that compared the
installation facts in its own transaction, the RC5 ordering argument covers refusals as
well, and C:394 holds by construction.

**Old** (RC1): "a refused bound read or bound save (R:133–137)". **New:** "a refused bound
read or bound save (R:133–137); a storage answer other than a value or `missing` from a
bound read (`invalid_data`, `unavailable`, `resource_limit`); and a `missing` answer
whose internally read installation facts differ from the stored ones". A `missing` answer
with equal facts is not a failed comparison (item 4).

## RC8. Stale save split by installation facts (R600C-19, amends RC1)

**Old** (RC1): "A **failed comparison** is any of: a `stale` result from
`replace_bound_password_upgrade`; …"

**New:** "A **failed comparison** is any of: a `stale` result from
`replace_bound_password_upgrade` whose installation facts changed; …". On every `stale`
result the facade reads the selected installation facts internally in the same
transaction and compares them with the stored ones:

- **changed** (epoch or revision): a failed comparison; Q ends `unavailable`. HC15(a)
  (RC1) is this case and is unchanged;
- **unchanged** (a reset race, or a changed verifier, credential revision, account or
  access, `sqlite_account_sessions.cpp:1248–1254`): the stage counts as
  installation-comparing for a **nonsecret refusal only** (RC7 item 5). Q's record is
  marked success-barred: no `success` finish is accepted for the rest of Q, from this or
  any later stage. The consumer maps this to stale authentication (LA06, LA16;
  `local-login-authority-v1.md:466–471`), not to `unavailable`.

**Required row.** Q's save stage returns `stale` with unchanged installation facts (the
credential revision was changed by another committed unit). Inside that stage's
completion, `finish_auth(success)` refuses `invalid_completion` and no lease is handed
off; separately, `finish_auth(refusal)` is accepted and one lease is handed off.

## RC9. Citations and entry outcome (R600C-20)

**RC3's first correction is withdrawn.** R:88 "`api_host.hpp:243`" was correct at the base
and stays; 600.4 and R600C-13 were off by one. RC3's second correction (C:50–51) stands.

RC9's second correction (adding `not_started` with `writer_unavailable`, C:251, to RC2's
ordered-entry outcome) lapses with RC2 (RC10).

## Round 4 (advisor ruling 600.8)

After the re-check receipt `initial-recheck3-d96843e0-abb8680d.md`. RC10–RC14 amend the
corrections above by quoted text; a withdrawn passage no longer binds.

## RC10. Auth admission counts as a submission for §1.2 (R600C-21)

**Reading of corrections §1.2 (unchanged text):** "IO may mark a live peer ordered once, on
its IO owner, before that peer's first `try_submit`." An auth admission (a successful
`try_begin_auth` on a peer) counts as a submission for this rule. After it, `mark_ordered`
on that peer refuses `invalid_completion`, permanently, exactly as after a `try_submit`
(§1.2 "`invalid_completion` after a submission"). No `Failure` value is added (B:68), there
is no in-flight registration or clearing, and §1.2's text and the §1.12 refusal order are
unchanged. A peer therefore never becomes ordered after an auth admission, and an auth
stage or auth reply never meets the ordered-peer stamps, latches, fence or close-notice
order of corrections §1.3.

**Shared state.** #600's implementation sets the peer's submitted latch at auth
admission; it is the same latch `mark_ordered` checks under #1020 (API-040). Production
`mark_ordered` does not exist yet (API-040 test stub only), so whichever of #600 and #1020
merges second wires the two together.

**Kept (R600C-4).** `try_begin_auth` refuses `ordered_peer` on a peer that is already
ordered, reserving nothing, with its T1a row (R:237–238, R:257–259).

**Withdrawn.** RC2 and RC6 are removed (their stubs remain), and with them the Qt-side
ordered checks at stage entry and at `finish_auth`, the check at the auth lease's
`take()`, the three-part ordered-after-admission row and the transport-reaction question.
RC9's second correction lapses. R:63–65 ("Auth runs only on unordered peers (§R5), so the
ordered-peer stamps, latches and close-notice order of corrections §1.3 never apply to an
auth stage") is true again under this reading and stands as in r3.

**Pointer instead of the row.** That `mark_ordered` refuses after an auth admission is an
obligation of #1020 (API-040), tested there once production `mark_ordered` exists.

## RC11. Which stale stages skip `complete` (R600C-22, amends RC1)

**Old** (RC1): "The consumer cannot see a `stale` stage as a success: the stage result it
gets carries the failure, and its `complete` does not run (R:79–80, "fresh checks"
includes this record)."

**New:** "A stage with a failed comparison (including a `stale` result with changed
installation facts or a failed internal read, RC12) never reaches `complete`: the stage
result carries the failure and Q ends `unavailable` (R:79–80, "fresh checks" includes this
record). A `stale` result with unchanged installation facts does reach `complete`, with a
stage result that carries `stale` and Q's success bar (RC12), so that `finish_auth(refusal)`
can run there (RC7 item 5, RC8 row)."

## RC12. Internal installation read failures and the success bar (R600C-23, amends RC7, RC8)

- **Internal read failures.** Any answer other than a value from the facade's internal
  `read_installation` (RC7 item 4, RC8: `missing`, `invalid_data`, `unavailable`,
  `resource_limit`) is a failed comparison: Q ends `unavailable`, and the stage is not
  installation-comparing.
- **Success bar on every `stale`.** **Old** (RC8): "Q's record is marked success-barred: no
  `success` finish is accepted for the rest of Q, from this or any later stage."
  **New:** "Every `stale` result from `replace_bound_password_upgrade` marks Q's record
  success-barred, whatever the internal read shows and before it is classified: no
  `success` finish is accepted for the rest of Q, from this or any later stage. A later
  matching read (RC1 item 2) can then publish only a nonsecret refusal."

## RC13. Consumer obligation on the reply kind (R600C-24, amends RC7)

The host cannot inspect reply bytes, so the declared kind is a consumer obligation: a
`refusal` reply's bytes come only from the consumer's fixed refusal set, never convey a
successful login, acceptance or secret, and no success reply in any form is produced after
Q's success bar. ACCESS-008 (#585) defines and proves that set; the host's gate (RC7) is
only as strong as this obligation.

## RC14. Auth origin on the shared `Response` (R600C-25)

Q's auth origin, with its effective handoff deadline min(original deadline, completion +
5000 ms, transport deadline − 2000 ms margin, stop/peer deadline) (C:457–458), lives on the
shared `Response` record that every `ResponseLease` of Q's reply references, not on one
lease. Every `try_copy` copy shares it (`api_host.cpp:1388–1390`), so each copy's `take()`
applies the same auth gates. The ordered-peer check at `take()` is withdrawn (RC10); the
remaining auth gate there is that deadline.

## Round 5 (advisor ruling 600.9; receipt `initial-recheck4-5c1f73a9-6c9b85cc.md`)

R600C-28 is applied in place: "RC9's second correction" (RC9), "RC7–RC9" (Round 3).
## RC15. One critical section for the latch and the mark (R600C-26, amends RC10)

**Added** to RC10's Shared state: "`mark_ordered`'s check of the submitted latch and its
setting of the ordered mark are ONE critical section under the host lock (`Engine::mutex`)
that `try_begin_auth` holds for its one synchronized step (R:237–238), in which it reads the
ordered mark (R600C-4) and sets the latch. Exactly one order holds: mark first, and
`try_begin_auth` refuses `ordered_peer` with nothing reserved; or admission first, and
`mark_ordered` refuses `invalid_completion`. §1.8 'Ordered mark | Peer's IO owner' still
names the only caller. No `Failure` value and no §1.2 text change."
**Added** to RC10's Pointer: "The #1020 obligation includes a row running `try_begin_auth`
on Qt and `mark_ordered` on IO concurrently (synthetic stress or interleaving), asserting
exactly one succeeds: `ordered_peer` with no auth reservation, or `invalid_completion` with
the peer unordered. The second-merging PR's review checks the shared lock."
## RC16. Thrown internal read failures (R600C-27, amends RC12)

**Old** (RC12): "Any answer other than a value from the facade's internal
`read_installation` (RC7 item 4, RC8: `missing`, `invalid_data`, `unavailable`,
`resource_limit`) is a failed comparison". **New:** "Any non-value outcome of the
facade's internal `read_installation` (RC7 item 4, RC8), returned (`missing`,
`invalid_data`, `unavailable`, `resource_limit`) or thrown (`AccountSessionInputFailure`,
`sqlite_account_sessions.hpp:60`; `SqliteWorkFailure`, `sqlite_writer.hpp:96`), is a
failed comparison, recorded in Q's private record before any exception propagates, so a
consumer that catches it and commits cannot make the stage installation-comparing". The
rest of RC12's sentence stands: Q ends `unavailable`. Continued in [corrections, part 2](host-auth-continuations-v1-rebase-corrections-2.md).
