# Rate-sync schedules logic v1: corrections

Corrects [`rate-sync-schedules-logic-v1.md`](rate-sync-schedules-logic-v1.md) (#402, frozen r6).
That file stays byte-identical, so every numbered correction goes here, in order. A correction
governs the sentences it quotes; all other frozen text stays binding.

## Corrections (402.12–402.15)

[rate-sync-schedules-logic-v1.md](rate-sync-schedules-logic-v1.md) is the frozen r6 text, byte-identical
(whole-file sha256 822e8a30640d50eb8a33934d2791dc1160a442c0e27361dcd0a5be6f76ed8abe).

1. **Correction 01 (R402C1-6, l.141 and S3).** "Checked" in l.141 includes this check: an interval
   below the 12 h default is accepted only when a qualified provider limit for the route admits it
   (`provider_min_interval` or a documented plan cadence). Otherwise the edit is refused and the
   current interval stays (402.11 Q5). A longer interval needs no such check. S3 assumes a route
   whose qualified limit admits 4 h.
2. **Correction 02 (R402C1-8, l.1, 3, 5 and 7).** Status: the r6 logical contract was Tier A-closed
   on 26 Nov 2026 (receipt 7181860174) and recovered byte-exact on 6 Dec (402.11). Reference
   b1c02b0d and "after #609 v23" are historical. The storage binding follows in C2, which may be
   authored and reviewed before #402's migration turn; T2 and T3 run only on that turn, after #882
   (402.11).
3. **Correction 03 (V402C1-1, 402.11 Q7).** 402.11 Q7 means the central latest-lane ladder
   (l.164–170): while a latest-lane retry is pending, a due slot or a manual press on that route
   joins it (402.2) and dispatches only when the ladder and every other check in l.169–176 allow.
   Historical and quota/usage operations (l.182) keep their own adapter refusal and retry semantics
   (l.168). The ladder never holds them; they wait only on a provider-wide gate that qualifies on
   its own (credentials, provider cadence, route/access, quota or a qualified provider wait,
   l.169–176).
4. **Correction 04 (R402C1C-3; l.140, 164–167, 194, 236).** The transient latest ladder belongs to
   the anchored generation (402.1). A tuple change that starts a new generation (l.140) starts it
   with an empty ladder, and the old generation's failures do not delay its immediate intent
   (l.194). Gates of the same scope survive the change: a qualified provider wait, a credential wait
   and a quota hold still apply (402.8, l.14, l.169–176). Same-route credential recovery (402.7)
   keeps the generation, and with it the ladder.
5. **Correction 05 (L:164–176,214–229).** Frankfurter 429/503 without Retry-After adds no provider
   wait. Honor readable relative and UTC waits together in full for every request. After lost
   elapsed proof rearm the full duration at the first qualified tick. Missing clocks alone never
   make a wait unreadable. Valid unrepresentable waits bar all attempts across restart and edits.
   Present unreadable waits permit at most one attempt per elapsed hour across both lanes from
   receipt, consumed at reservation under all other gates. Save a full 3,600,000 ms with its start,
   never a remainder. Failure keeps this limit. Success with this provider in either lane ends only
   this limit. Later waits never shorten earlier ones. If a second unresolved date with another text
   arrives, the first stays and the second is saved as the wait without an end, and the same text
   again adds nothing. If the weekday does not match after the century is chosen, the text counts as
   unreadable, so it is removed and the limit of one attempt per hour starts in full at that moment.
   A leap second ends at the next second. Without valid receipt UTC retain the unresolved short-year
   date and block until first valid server UTC. Apply the 50-year rule once then, persist the result
   and clear resolved text. No UTC grid without UTC. Show distinct reasons. Restart never shortens
   waits.
6. **Correction 06 (L:102–110,237,248–259,C1 and J:24–31).** Retain the last committed Work and last
   configure or manual intent per installation. After current authorization and closure checks
   replay exact retained identities and commands, conflict on changed bytes and expire older
   revision-bound keys without effect. Resolve unknown commits before further mutation, handoff or
   publication. A settings change requires a retained audit entry in that writer transaction. No
   settings route before this exists.
7. **Correction 07 (L:183–201,237,X1,X4).** Count an open reservation once as uncertain. Only its
   open settlement can reclassify it. Recovery closes it as uncertain without resending. Late proof
   changes no count, including uncertainty in X1 and X4. It may only tighten a qualified
   still-matching provider wait. It cannot publish or change schedule, retry or latest status.
8. **Correction 08 (L:39–45,65,140–146,164–182,227–229 and K:22–28).** First choice expects no
   binding. Production uses the full versioned ECB selector and has one request to this provider
   open at a time. Only different proofs of the same fact contradict. Count each failed latest fetch
   once, including invalid replies after send. Preflight and followers do not advance retry. A
   matching press or slot waits for pending retry and joins only in flight. History failures need
   fresh demand. Arm takes optional clocks. Absence disarms and an engaged empty sample wakes
   immediately.
9. **Correction 09 (L:105-106,140-142,154-158,177-194,227-229, C1, X1, Correction 05).** The newest
   rates are asked for only where the caller supplies the publishing step. That step runs in the
   writer change of the settlement. If it fails, nothing of that change is kept and the reservation
   stays open. If it refuses the proposal, the fetch counts as failed. A real edit of the settings
   while a request for the newest rates is open is refused `busy`, with nothing written; an exact
   replay and an unchanged choice are answered as before. A due slot that meets equal open work is
   consumed by the wake. A request for the newest rates that is open at restore counts as one failed
   fetch, `interrupted`: its slot stays consumed and the next step waits its full time from the
   first tick after the restore. When the newest rates and a past day both wait, the newest rates go
   first. An edit that keeps the interval keeps the next slot as well and needs no UTC time. Before
   the first anchor a new interval changes the length of the unanchored wait and not its start. A
   request that is stopped before it leaves gives back all that its reservation took, in both lanes,
   also the one attempt of the hour of Correction 05. Before the first anchor an interval is refused
   `limit` when the first slot after a valid UTC time could not be stored. If the giving back is not
   saved, the next restore in the same process repeats it, and only the loss of the process leaves
   the request uncertain.
10. **Correction 10 (L:105-106,177-182, R1, C1).** A joined press saves nothing. A press while an
    activation, a due slot or a retry waits adds no second request. A press that is held because
    equal work waits already saves nothing either.
