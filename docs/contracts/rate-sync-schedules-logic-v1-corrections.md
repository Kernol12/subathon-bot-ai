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
