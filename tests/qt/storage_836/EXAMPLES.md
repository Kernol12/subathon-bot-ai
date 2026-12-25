# #836 live clock store: examples table

Integer ms. UTC values are offsets from 2026-01-01T00:00:00.000Z (1,767,225,600,000). `e` is
the elapsed time since the expected head's anchor. Segments are written as {elapsed, UTC,
paused}.

F0: a disposable v22 store with the W1 seed.
- Head A: Active, Main 10,000, Grace 3,000, debt 0, configuration K.
- Configuration: Grace mode, grace 3,000, Fresh, no hard end unless the row states one.
- Slot S(1,1), cadence 1,000. The slot document has clock lineage K1, UTC 0, elapsed 0 and no
  pause.
- Root (1,0) with envelope (0,0,1,1).

"No write" means the store file bytes are unchanged and the writer reports no COMMIT. Each row
has one test, `storage_836` `store_tests.cpp`.

| ID | Rule | Input | Expected |
| --- | --- | --- | --- |
| S1 | checkpoint, heartbeat (W5) | F0; e 1,000, UTC 1,000 | heartbeat; S(2,1) Main 9,000 Grace 3,000; document UTC 1,000, elapsed 1,000; head A; one evidence row (root 1) |
| S2 | heartbeat again; a generation change does not stale | S1; expected (A, revision 1) at generation 2; e 2,250, UTC 2,250 | accepted; S(3,1) Main 7,750; root (1,0) kept; no state row added |
| S3 | regressed | S2; e 2,249 | `regressed`, no write |
| S4 | stale_head | F0; expected head B | `stale_head`, no write |
| S5 | stale_revision | F0; expected revision 2 | `stale_revision`, no write |
| S7 | stale_configuration | F0; configuration ref C2 | `stale_configuration`, no write |
| S8 | stale_lineage | F0; observation lineage K2 | `stale_lineage`, no write |
| S9 | invalid_input | F0; e −1 | `invalid_input` before any SQL (the work never begins a transaction) |
| S10 | semantic: Main→Grace | S2; e 10,400, UTC 10,400 | MainExpired, GraceStarted; n Active, Grace phase, Main 0, Grace 2,600; SAS1 basis A, segments [{2,250, 2,250, 0}, {8,150, 10,400, 0}]; root (2,0), member_count 1, envelope (3,1,4,2), scope `clock.live.v1`, operation ref = hex SHA-256(K1 \| be64 3 \| be64 1); S(4,2) Main 0 Grace 2,600; document UTC 10,400, elapsed 0 |
| S11 | semantic: Grace expiry | S10; e 2,600, UTC 13,000 | GraceExpired, Finished; Grace 0; S(5,3) |
| S12 | Immediate mode | F0 with end mode Immediate; e 10,000, UTC 10,000 | MainExpired, Finished; Main 0 |
| S13 | hard end, unpaused (D5) | F0 with hard end 5,000; heartbeat at e 4,000 (Main 6,000); then e 5,150, UTC 5,150 | HardEndReached, Finished; Main 6,000, Grace 3,000; segments [{4,000, 4,000, 0}, {1,150, 5,150, 0}] |
| S14 | pause on (D8) | F0; Manual on, e 3,000, UTC 3,000 | semantic; n Main 7,000; slot pause {Manual}; S(2,2) |
| S15 | paused checkpoint | S14; e 5,000, UTC 8,000 | none, paused; no write |
| S16 | resume (D8) | S14; Manual off, e 5,000, UTC 8,000 | semantic; n Main 7,000; pause {}; S(3,3) |
| S17 | unchanged | S14; Manual on | `unchanged`, no write |
| S18 | hard end while paused | S14 with hard end 9,000; e 6,500, UTC 9,500 | HardEndReached, Finished; Main 7,000 |
| S19 | finished (U1F) | S11; checkpoint; Manual on | `finished` twice, no write |
| S20 | review_pending | C1 X3 store (pending (r+1, 1)); checkpoint; Manual on | `review_pending` twice, no write |
| S21 | anchor after heartbeats | S2; restart lineage K2, UTC 60,000, Freeze | semantic; n Active Main 7,750 Grace 3,000; SAS1 clock K2, UTC 60,000, segments [{2,250, 2,250, 0}]; S(4,2); document K2, UTC 60,000, elapsed 0 |
| S22 | anchor, no heartbeat | F0; restart UTC 60,000 | n timer = A's; segments []; S(2,2) |
| S23 | anchor, hard end passed | S2 with hard end 50,000; restart UTC 60,000 | n Finished, Main 7,750, Grace 3,000; HardEndReached, Finished; segments [{2,250, 2,250, 0}, {0, 60,000, 0}] |
| S24 | anchor, Finished (U1F) | S11; restart UTC 60,000 | n Finished unchanged; no transition; new lineage |
| S25 | contradictory (D17) | S2 copy with slot Main 7,751 | checkpoint and Manual on `contradictory`, no write |
| S26 | policy_unavailable | F0; anchor CountElapsed; anchor Review | `policy_unavailable` twice, no write |
| S27 | anchor review_pending (D7) | C1 X3 store | `review_pending`, no write |
| S28 | anchor stale | F0; expected revision 2 | `stale_revision`, no write |
| F1 | follow accepts the heartbeat form | S2; #312 stage of +137 at e 2,500, segments [{2,250, 2,250, 0}, {250, 2,500, 0}] | after Main 7,637; S(4,2) Main 7,637; root (2,0) envelope (3,1,4,2) |
| F2 | follow strict without a heartbeat | F0 copy with slot Main 9,999 | #312 stage refused (sql_failure), no write |
| F3 | follow refuses a raised projection | S2 copy with slot Main 10,001 | #312 stage refused (sql_failure), no write |
| F4 | keyed store refuses (D4) | S2; C1 restore (Review) | refused `a1_cut` before any write |
| F5 | command: first segment must give P (836.1 D3) | S2; #312 stage of +137, segments [{250, 2,500, 0}] (heartbeat step skipped) | #312 stage refused (sql_failure), no write |
| F6 | refund: first segment must give P (836.1 D3) | S2; the #949 H1 follow, after-state segments [{250, 2,500, 0}]; then [{2,250, 2,250, 0}, {250, 2,500, 0}] | the first refused (sql_failure), no write; the second accepted, S(4,2) |
| F7 | anchor: P must be advance(o, first segment) (836.1 D3, D17) | S2 copy with slot Main 7,751; anchor at UTC 60,000 | `contradictory`, no write |
| F8 | Contribution Review refuses the heartbeat form (836.1) | S2; the follow of the Review stage's after-state (the head's own SAS1 with a new timer) | refused (sql_failure), no write |
| U1R | Reopen refused visibly (D14) | S11 (Finished); Manual off; anchor K2 at UTC 60,000; then a checkpoint on K2 at e 1,000 | `finished`, `finished`; the anchor keeps Finished; the head stays Finished |
| L1 | lost COMMIT acknowledgement | F0 + S1 with `lose_next_commit_ack` | `outcome_unknown`; after reopening, exactly S(2,1) Main 9,000 or S(1,1) Main 10,000 |
| L2 | known rollback | S10 with an abort before the readback | rolled_back; head A, S(3,1), no root 2 |
| L3 | readback mismatch | S10 with a changed slot before the readback | refused before COMMIT (sql_failure); old closure |
| R1 | read (#1328 N1) | F0 | cut: head A, S(1,1), cadence 1,000, lineage K1, no heartbeat, pause {} |
| R2 | read (#1328 N1) | S2 | S(3,1), heartbeat {2,250, 2,250, 0}; store bytes unchanged |
| R3 | read (#1328 N1) | empty v22 store | cut absent; no write |

## #1328 live clock runtime

Integer ms; F0, S-rows and the segment notation as in the store table above. `m` is the fake
sampler's monotonic reading, `u` its UTC. The clock samples once at each wake and once at each
arm. Fake entropy yields refs E1, E2, ... in read order; the lineage of an anchor is the first
ref it reads. "Armed d" means the manual scheduler's last call is arm(d); "nothing armed"
means cancel() or no arm since the last wake. "No write" as in the store table. Each row has
one test, `storage_836` `runtime_tests.cpp`.

R0: F0; process P1 with the sampler at (m 0, u 0); enter() commits the anchor (S22: head n0 =
A's timer, segments [], S(2,2), document lineage E1, u 0, elapsed 0); armed 1,000.

| ID | Rule | Input | Expected |
| --- | --- | --- | --- |
| RT1 | late service | R0; wake at (1,150, 1,150); arm sample m 1,170 | one heartbeat, e 1,150: S(3,2) Main 8,850; armed 980 (due 2,150) |
| RT2 | no catch-up | R0; wake at (3,500, 3,500) after a stall | exactly one store work, a heartbeat e 3,500: S(3,2) Main 6,500; armed 1,000 |
| RT3 | paused | R0; set_manual_pause(on) at (3,000, 3,000); then project(n1) at (4,000, 4,000); again with hard end 9,000 | semantic n1 Main 7,000, pause {Manual}, S(3,3); nothing armed; cut segments [{1,000, 4,000, 1}], Main 7,000, paused; with hard end: armed 6,000 |
| RT4 | hard-end wake | R0 with hard end 1,500 (armed 1,000); wake at (1,000, 1,000); wake at (1,500, 1,500) | heartbeat Main 9,000, S(3,2), armed 500; then HardEndReached, Finished, Main 9,000 Grace 3,000, segments [{1,000, 1,000, 0}, {500, 1,500, 0}], S(4,3); nothing armed |
| RT5 | review_pending (836.1 D10) | C1 X3 store (pending (r+1, 1)); enter(); project | `review_pending`; no write; nothing armed |
| RT6 | unqualified | R0; wake at (1,000, 1,000); wake at (900, 2,000) | heartbeat S(3,2); then no store work; `unqualified`; nothing armed; project `unqualified` |
| RT7 | entry after heartbeats | F0 + S1 store (S(2,1), Main 9,000); P1 at (5, 60,000); project before the anchor's ack | `entering`, nothing armed; then n Main 9,000 Grace 3,000, SAS1 lineage E1, u 60,000, segments [{1,000, 1,000, 0}], S(3,2), document E1, u 60,000, elapsed 0; armed 1,000 |
| RT8 | entry, no head | empty v22 store; enter(); project | `not_started`; no write; nothing armed |
| RT9 | journal hit | R0; project(n0) at (400, 400) issues E3; a #312 stage of +137 with E3 and its segments [{400, 400, 0}] commits n1; wake at (1,000, 1,000); wake at (1,400, 1,400) | stage: n1 Main 9,737, S(3,3); first wake: checkpoint `stale_head`, no write, one read, armed 400 (due 1,400); second: heartbeat e 1,000, Main 8,737, S(4,3) |
| RT10 | survive a restart | R0; wake at (1,000, 1,000); kill at m 1,600 (no write); P2 at (0, 60,000), enter() | heartbeat Main 9,000, S(3,2); P2 anchor: n Main 9,000, segments [{1,000, 1,000, 0}], S(4,3); the 600 ms after the heartbeat is returned (spec l.198); armed 1,000 |
| RT11 | Ready head (R836-N3) | W1 seed with a Ready head, Main 10,000; enter(); project | `not_started`; no write; nothing armed |
| RT12 | Finished at entry (U1F) | S11 store (Finished, S(5,3)); P1 at (0, 60,000), enter(); project at (10, 60,010) | anchor: Finished unchanged, new lineage, S(6,4); nothing armed; cut segments [], timer unchanged, no transition |
| RT13 | lost COMMIT acknowledgement | R0 with `lose_next_commit_ack`; wake at (1,000, 1,000); project | `stopped`; nothing armed; after reopening, exactly S(3,2) Main 9,000 or S(2,2) Main 10,000 |
| RT14 | resume | RT3 without hard end; set_manual_pause(off) at (5,000, 8,000) | semantic n Main 7,000, pause {}, S(4,4); armed 1,000 |
| RT15 | RuleCreditClock adapter | R0; wake at (1,000, 1,000); in a work at (1,250, 1,250) advance(n0); then advance(a head not in the journal) | Main 8,750; SAS1 basis n0, lineage E1, u 1,250, segments [{1,000, 1,000, 0}, {250, 1,250, 0}], n0's policy ref; explanation `clock-observation-v1`; no transition; not paused; then nullopt and `reanchor_required` |
| RT16 | hard-end wake before the UTC | R0 with hard end 1,500; wake at (1,000, 1,000); wake at (1,500, 1,499); wake at (1,501, 1,500) | heartbeat, armed 500; no store work, armed 1; HardEndReached, Finished, Main 9,000, segments [{1,000, 1,000, 0}, {501, 1,500, 0}], S(4,3) |
| RT17 | foreign head | R0; a #312 stage of +137 with an observation ref the clock did not issue commits n1; wake at (1,000, 1,000); project(n1) | `stale_head`, no write; one read; `reanchor_required`; nothing armed; project `reanchor_required` |
| RT18 | configuration | F0; the config port answers nullopt for K; enter() | `configuration`; no write; nothing armed |
| RT19 | QtLiveScheduler | event loop; arm(50, a), arm(0, b); arm(0, c), cancel(); 100 ms of events | b ran once; a and c never ran |
| RT20 | Start (N8) | empty v22 store; issue_start() at (0, 0); W1 staged with its ref, lineage and u 0 (F0 values); started(); wake at (1,000, 1,000) | start observation E2, lineage E1, u 0; after the read armed 1,000; heartbeat e 1,000, Main 9,000, S(2,1) |
| RT21 | two pauses, Finished (#1690) | RT12's Finished head; the clock has to read again; two set_manual_pause(on) in one turn; then project at (10, 60,010) | first `finished`, second refused with `writer_unavailable`, each once; nothing armed; cut as in RT12 |
| RT22 | two pauses, hard end next (#1690) | R0 with hard end 1,900; wake at (1,000, 1,000); at (1,800, 1,800) as RT21 with off; wake at (1,900, 1,900) | first `unchanged`, second as RT21; armed 100 (due 2,000, hard end 1,900); HardEndReached, Finished, Main 9,000, segments [{1,000, 1,000, 0}, {900, 1,900, 0}], S(4,3) |
| RT23 | two pauses, already paused (#1690) | R0 with hard end 4,500, and without; set_manual_pause(on) at (3,000, 3,000); at (4,000, 4,000) as RT21 with on | first `unchanged`, second as RT21; armed 500; without a hard end nothing armed |

RT24-RT38 (#1692): "mark" = inside a work the clock is asked to read again and only notes it. Q =
empty works fill the writer's queue, so the read is refused as `queue_full`. B = another connection
holds the write lock, so the read ends `not_started`, `busy`. "Refused" = one `writer_unavailable`.

| ID | Rule | Input | Expected |
| --- | --- | --- | --- |
| RT24 | full queue at a pause | R0; mark; Q, pause on at (1,000, 1,000); wake at 2,000, twice | refused; running, project Main 9,000, armed 1,000, no write; the first wake only reads, armed 0; then S(3,2) Main 8,000; no late pause |
| RT25 | busy at a pause | R0; mark; B, pause on at 1,000; B ends, pause off; wake at 2,000; pause on | refused, as RT24; the second refused at once, no read, the wake unchanged; armed 0; S(3,3) Main 8,000, {Manual} |
| RT26 | unserved pause, Finished | RT12's head; pause on with Q; with B | refused; the store's `busy`; never armed, no write, cut as in RT12; the next pause `finished` |
| RT27 | the bound | R0; mark; wakes at 1 s (Q), 2 s (B), 3-60 s (Q); then a pause | 1 + 1 + 58 = 60; running, armed 1,000 after each up to 59; then `stopped`, one `clock.resync.stopped`, nothing armed, refused without a read, no write |
| RT28 | a success sets the count back | paused at 3,000; twice: mark; Q, pause off at 4 (64) s, wakes at 5-62 (65-122) s; wake at 63 (123) s | 1 + 58 = 59 failures each; refused once; running; after the read paused Main 7,000, nothing armed |
| RT29 | late Grace expiry | R0; heartbeat at 9,000; mark; wakes at 10,000, 11,000, 12,000 with Q; wake at 13,000, twice | no write, then armed 0; MainExpired, GraceStarted, GraceExpired, Finished, Grace 3,000 - (4,000 - 1,000) = 0; segments [{9,000, 9,000, 0}, {4,000, 13,000, 0}], S(4,3) |
| RT30 | late hard end | RT29 with hard end 11,500 | HardEndReached, Finished, Main 1,000 Grace 3,000; segments and S as RT29 |
| RT31 | full queue at a resume | paused at 3,000, with hard end 4,500 and without; mark; Q, pause off at 4,000; wake at 5,000 | refused; project paused Main 7,000; stays paused; without a hard end nothing armed; else armed 0, HardEndReached, Finished, Main 7,000, [{2,000, 5,000, 1}], S(4,4) |
| RT32 | full queue at Start | RT20 with Q right before started(); wake at 1,000, twice | `entering`, armed 1,000; the read adopts E2, armed 0; heartbeat S(2,1) Main 9,000 |
| RT33 | busy after the anchor | RT7; B between the anchor and its read; wake at (1,005, 61,000), twice | `entering`, armed 1,000; armed 0, no second anchor; heartbeat S(4,2) Main 8,000 |
| RT34 | destroyed before the read | R0; mark; pause on; the clock is destroyed | refused once; nothing armed, no write |
| RT35 | lasting failure | R0; mark; the read of a pause loses its rollback acknowledgement | refused once; `stopped` at once, nothing armed; reopened S(2,2) Main 10,000 |
| RT36 | destroyed while retrying | RT24's pause; the clock is destroyed with the retry armed, and with its read queued | one answer, nothing armed, no write |
| RT37 | busy after a stale checkpoint | RT9's stage; wake at 1,000, B between the checkpoint and its read; wake at 2,000, twice | running, armed 1,000, no write; adopts n1, armed 0 (due 1,400); Main 9,737 - 1,600 = 8,137, S(4,3) |
| RT38 | an earlier pause completes late | R0; pause on at 500 waits; mark; wake at 1,000 with Q; the pause commits; wake at 2,000; pause off | armed 1,000 before and after the commit; S(3,3) Main 9,500; the wake only reads, nothing armed; S(4,4) Main 9,500 |

## #318 Start checkpoint stage

Integer ms; UTC offsets, `m`/`u`, refs E1, E2, ..., S(g,r), "armed d" and "no write" as in the
tables above. Each row has one test, `storage_836` `start_tests.cpp`, suite
`storage-836-start`.

Z0: an empty store at a routed head (23-25), made by the #1304 fresh-store path: no application
head, no slot, no root, no retained configuration. Process P1 with the sampler at (m 0, u 0) and
fake entropy; `issue_start()` gives observation E2, clock lineage E1, u 0. Start A0:
installation I, timer T, timer lineage L, operation {S, J}, configuration_ref K, timer Active
Main 10,000, Grace 3,000, not awaiting, observed UTC u 0. Configuration document
{configuration, K} "configuration". Policy ref P. Balances [].

| ID | Rule | Input | Expected |
| --- | --- | --- | --- |
| ST1 | staged (G834-1) | Z0; stage A0 in one work; commit | `staged`; head token "timer-start-" + SHA-256 hex of the operation document of {S, J}; SAS1 = K, no basis, E1, E2, u 0, no segments, P, Active Main 10,000 Grace 3,000, debt 0, no balances; slot S(1,1), base = that token, K, Main 10,000, Grace 3,000, cadence 1,000, ledger 0, document form 0 (I, T, L, P, E2, E1, "timer-start"; UTC 0, elapsed 0, qualified, no pause); root (1,0) envelope (0,0,1,1) with operation {S, J}; retained K |
| ST2 | balance seed (#1121 F3) | ST1 with balances [{score, track R0, 0}] | `staged`; the head's balances are exactly [{score, track R0, 0}]; every other value as ST1 |
| ST3 | the clock adopts the head | ST1; started(); wake at (1,000, 1,000) | one read, then armed 1,000; heartbeat e 1,000: S(2,1), Main 9,000; `unavailable()` empty (not `reanchor_required`) |
| ST4 | survive a restart (spec l.198) | ST3; kill at m 1,600 (no write); P2 at (0, 60,000), enter() | P2 anchor: n Main 9,000 Grace 3,000, segments [{1,000, 1,000, 0}], S(3,2), a new lineage; the 600 ms after the heartbeat is returned; armed 1,000 |
| ST5 | restart before the first heartbeat | ST1; started(); kill at m 400; P2 at (0, 60,000), enter() | P2 anchor: n Main 10,000 Grace 3,000, segments [], S(2,2); armed 1,000 |
| ST6 | observation_mismatch (D3) | Z0; A0 with observed UTC u 0, observation u 1 | `observation_mismatch`; no write |
| ST7 | invalid_input: configuration | Z0; configuration document key {configuration, K2} | `invalid_input`; no write |
| ST8 | invalid_input: Ready head (R836-N3) | Z0; A0 with timer Ready, Main 10,000 | `invalid_input`; no write |
| ST9 | invalid_input: policy ref | Z0; policy ref "" | `invalid_input`; no write |
| ST10 | a second stage on the started store (318.2) | ST1 store; stage A0 again (same observation E2); then A0 with observation E3 at u 0 (A0's UTC; only the observation ref differs) | `store_refused` twice; store bytes unchanged |
| ST11 | store_refused (STOP S1, route (c)) | Z0 plus one retained configuration row R (as `retain_server_file` leaves it) | `store_refused`; no write; store file seal unchanged |
