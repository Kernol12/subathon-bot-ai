## Corrections (402.12)

[rate-sync-schedules-logic-v1.md](rate-sync-schedules-logic-v1.md) is the frozen r6 text, byte-identical
(whole-file sha256 822e8a30640d50eb8a33934d2791dc1160a442c0e27361dcd0a5be6f76ed8abe).

1. **Correction 01 (R402C1-6, l.141 and S3).** "Checked" in l.141 includes this check: an interval
   below the 12 h default is accepted only when a qualified provider limit for the route admits it
   (`provider_min_interval` or a documented plan cadence). Otherwise the edit is refused and the
   current interval stays (402.11 Q5). A longer interval needs no such check. S3 assumes a route
   whose qualified limit admits 4 h.
2. **Correction 02 (R402C1-8, l.1, 3, 5 and 7).** Status: the r6 logical contract was Tier A-closed
   on 26 Nov 2026 (receipt 7181860174) and recovered byte-exact on 6 Dec (402.11). Reference b1c02b0d
   and "after #609 v23" are historical. The storage binding follows in C2, on #402's migration turn
   after #882 (402.11).
