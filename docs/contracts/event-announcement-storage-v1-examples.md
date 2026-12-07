# #832 event announcement management storage, examples v1

Examples of [event-announcement-storage-v1.md](event-announcement-storage-v1.md) (C1).

## Examples

"Both grants" means command grant and `management.read`, current in the turn.
"Basis" means the exact head, Hold and owner-observation reference checks of S3
step 6. Heads H1, H2, Hold reference K1, operation IDs O1, O2, O3. The table has 32 rows.

Unless a row states otherwise: a well-formed command; an admitted owner with current authority; the owner unfenced and recovered; after a process loss, the L2 history from L5 to the last unit, which L4 names, proved complete; the journal lookup completes; retained disclosure is granted; size metadata is valid; fresh checks pass; and the checked completion equals the preview.

| ID | Inputs | Outcome | Storage effect | Audit | Cite |
| --- | --- | --- | --- | --- | --- |
| E01 | O1 Cancel H1 hold applied and committed. Exact retry of O1, both grants | Retained result replayed; no producer call | None | None added | S4; trace l.126 |
| E02 | O1 committed as Cancel H1 hold, its bound intent proved. Retry O1 as Cancel H1 continue_queue | Conflict before owner effect | None | None | S2, S3.5; l.216 |
| E03 | O2 Cancel H1 hold; O2 unused, journal read complete, both grants, basis holds (H1 the stuck head, its start fact supplied), no Hold, reference issuance succeeds; unit outcome acknowledged `committed` | Applied; producer Hold equals the preview's `hold_after` | L1, L2 (H1 removed, new Hold `hold_after`), L4 | One L3 | S3, S5; l.217 |
| E04 | O1 has L1, its intent proved, but its retained result cannot be proved; exact retry of O1, both grants, reaches result proof | Unavailable | None; no second effect | None | S3.5; l.218 |
| E05 | E03 inputs, unit rolls back with a known outcome | Unavailable; not applied; no producer call | None; queue and Hold as before | None | S5; l.128 |
| E05b | E03 inputs, unit `committed` with `work_exception`; the checked completion matches the preview | Unavailable; no success payload, no "not applied" claim; producer applied; O2 used | L1, L2, L4 | One L3 | S5 |
| E06 | E03 inputs, unit ends `outcome_unknown` | Command replies Unavailable, no success or "not applied" claim; management Unavailable; progression blocked | Unknown until readback | Unknown until readback | S6; l.129 |
| E07 | E06, process restart, S7 recovery complete, journal has O2 applied; exact retry of O2 | Retained result replayed | Adopt L2/L4; nothing new | None added | S6, S7, S4; l.215 |
| E07b | E06, process restart, S7 recovery complete, journal has no O2; exact retry of O2; basis holds; the echoed owner reference equals the one #294 issues after the restart | Runs fresh; Applied, as E03 | As E03 | One L3 | S6, S7 |
| E07c | E06, no restart, or recovery read unavailable; exact retry of O2 | Unavailable (admission rejected while the writer is terminal; otherwise S3 step 4); nothing published | None | None | S3, S6 |
| E07d | E07b, but #294 issues a different owner reference after the restart, so the echoed reference is the pre-loss one; head and Hold checks as E07b | Stale before queue inspection; read-only commit; no producer call; O2 stays unused | None; nothing written | None | S3.6, S7; l.286–289 |
| E08 | Resume K1 with empty queue expected, both grants, no elapsed sample; operation ID unused; unit acknowledged `committed` | Applied; no start until a qualified turn | L1, L2 (K1 cleared), L4 no Hold | One L3 | S5; l.127 |
| E09 | E03 inputs, L3 cannot be staged; the unit rolls back | Unavailable; no credited effect | Rollback; none | None | S5; l.219 |
| E10 | Command grant allowed, `management.read` denied, O1 used | Denied before lookup; no retained detail | None | None | S3.2; l.259 |
| E11 | Both grants, O1 used, exact or changed intent, retained custody not qualified by current disclosure; only disclosure is denied | Denied with no detail; no replay, no Conflict, no integrity Unavailable | None | None | S2, S3.5, S4 |
| E12 | Process loss; no authenticated read of L2/L4/L5, or no arrivals supplied | Authorized read Unavailable; Cancel/Resume Unavailable at S3 step 4, after authority and shape | None | None | S7; l.282 |
| E13 | First start or new installation, proved by L5 | No Hold, empty queue; no recovery Hold | None | None | S7; l.283 |
| E13b | Process loss; L5, L4 holds K1, L2 removed H1; port supplies H1, H2 | Hold K1; queue H2; H1 stays removed | None | None | S7 |
| E13c | Process loss; L5, no L4 Hold, no L2; port supplies H2 | No Hold; queue H2; not a fresh start | None | None | S7 |
| E14 | Component `applied`, no writer unit | No durable replay credit; O-ID stays unused | None | None | S0; l.220 |
| E15 | Journal read for O2 cannot complete | Unavailable; not treated as unused | None | None | S3.5; l.183 |
| E16 | Both grants, malformed choice | InvalidInput (refused) | None | None | S3.3; l.277–279 |
| E17 | Cancel by an actor with a valid but older session, both grants | Not refused for freshness; normal S3 | As S3 | As S3 | S8 |
| E18 | E03 inputs; on `committed`, the checked call's outcome or Hold differs from the preview; a later exact retry of O2 is admitted with current authority | Unavailable; producer in the S7 unrecovered state until a process restart; a later exact retry of O2 is Unavailable at S3 step 4 | L1, L2, L4 | One L3 | S3.4, S5 |
| E19 | O2 unused, journal read complete, both grants, basis fails | Stale; read-only commit; no producer call | None; nothing written | None | S3.6, S5 |
| E20 | Process loss; L5, L4 and arrivals readable; an L2 for H1 without its L1 entry | As E12: recovery unauthenticated; authorized read Unavailable; no Hold claimed; Cancel/Resume Unavailable at S3 step 4; progression blocked | None | None | S1, S7; l.270–273 |
| E20b | Process loss; L5, L4 and arrivals readable; an L1 for O2 without its L2 | As E20 | None | None | S1, S7; l.270–273 |
| E20c | Process loss; L5, L2 and arrivals readable, every L1 with its L2; L4 holds K1 but the last committed L2 cleared K1 | As E20 | None | None | S7; l.270–273 |
| E20d | Journal has an L3 for O3 and no L1 (no L2 for O3); exact retry of O3, both grants | Unavailable for O3 only (a partial unit), at S3 step 5; no producer call; recovery and progression unaffected | None; nothing written | None | S3.5, S7; l.181–183 |
| E20e | Process loss; L5, L4 and arrivals readable; an L2 for O2 bound to its L1, whose removed head differs from O2's expected head | As E20 | None | None | S2, S7; l.270–273 |
| E20f | Process loss; L5, L4 and arrivals readable; a cancel L1 for O2 with `continue_queue` whose L2 records a new Hold | As E20 | None | None | S7; l.270–273 |
| E20g | Process loss; L5, L4 (no Hold; it names O1's unit as the last) and arrivals H1, H2 readable, every remaining record agreeing; O1's committed Cancel H1 `continue_queue` unit, the only one since L5, is missing from the L2 history | As E20; no head restored | None | None | S7; l.270–273 |
