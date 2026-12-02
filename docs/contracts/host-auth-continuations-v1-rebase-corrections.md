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

**Old** (R:63–65): "Auth runs only on unordered peers (§R5), so the ordered-peer stamps,
latches and close-notice order of corrections §1.3 never apply to an auth stage."

**New:** "Auth runs only while its peer is unordered. Corrections §1.2 ('IO may mark a live
peer ordered once, on its IO owner, before that peer's first `try_submit`') stays
unchanged, and auth admission is not a `try_submit`, so a peer admitted unordered can be
marked ordered while Q is in flight. The peer's ordered state is therefore checked at
`try_begin_auth` (§R5), at every stage entry and at `finish_auth`. Once the peer is
ordered, no auth stage enters and Q never publishes, so the ordered-peer stamps, latches
and close-notice order of corrections §1.3 never meet an auth stage."

**Old** (R:68–69): "Entry checks also stop, disconnect, Pin (§R4), activation and elapsed,
as B:94–95 lists for commands."

**New:** "Entry checks also stop, disconnect, peer not ordered, Pin (§R4), activation and
elapsed, as B:94–95 lists for commands. A stage whose peer is ordered at entry returns
before binding, domain or BEGIN: its actual writer result is `not_started` with
`missing_transaction` (C:248–251), `settle` still runs, and Q ends `ordered_peer` without
reply."

`finish_auth` adds the same check: on a peer that has become ordered it refuses
`ordered_peer`, hands nothing off, and Q ends without reply. The `AuthFailure` value
`ordered_peer` (R:230–232) covers both.

**Required T1a row.** Admit Q on an unordered peer; mark the peer ordered through
`Ingress::mark_ordered`. Then (a) the next stage refuses at entry with `ordered_peer` and
no body runs; (b) separately, with the mark made after a comparing stage's body and before
its completion's `finish_auth`, `finish_auth` refuses `ordered_peer` and no response lease
is handed off. In both, Q ends without reply.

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
stays with ACCESS-008 (#585). RC6–RC9 amend RC1–RC3 by quoted text, as above.

## RC6. Ordered-peer check at the IO admission point (R600C-16, amends RC2)

**Old** (RC2): "The peer's ordered state is therefore checked at `try_begin_auth` (§R5), at
every stage entry and at `finish_auth`. Once the peer is ordered, no auth stage enters and
Q never publishes, …"

**New:** "The peer's ordered state is checked authoritatively at the point where Q's auth
`ResponseLease` is admitted on the peer's IO owner: the transport's `take()` of that lease.
That is the same owner, and so the same serialisation domain, as `Ingress::mark_ordered`
(corrections §1.2, unchanged). Exactly one of two orders holds:

- the mark came first: the auth lease's `take()` refuses with the existing
  `Failure::unavailable` (B:68's values and meanings unchanged; the check applies only to
  auth-originated leases), the lease is released once, no reply byte is sent, and Q has
  already ended at its once-only `finish_auth` decision;
- the take came first: the reply belongs to the unordered peer and precedes the mark, and
  so precedes any ordered `try_submit` of that peer, which §1.2 allows only after the mark.

The Qt-side checks at `try_begin_auth`, at every stage entry and at `finish_auth` stay as
early refusals. Once the peer is ordered, no auth stage enters and no auth reply byte
reaches it, so the ordered-peer stamps, latches and close-notice order of corrections §1.3
never meet an auth stage or an auth reply."

**Old** (RC2 row): "In both, Q ends without reply." **New:** "(c) separately, with the mark
made on IO after `finish_auth` and the handoff to the transport but before the lease's
`take()`, the take refuses and no reply byte is sent on the peer. In all three, Q ends
without reply."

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

**Old** (RC2): "its actual writer result is `not_started` with `missing_transaction`
(C:248–251)". **New:** "its actual writer result is `not_started` with
`missing_transaction`, or `not_started` with `writer_unavailable` if the writer
fail-closed before invoking the body (C:248–251)".
