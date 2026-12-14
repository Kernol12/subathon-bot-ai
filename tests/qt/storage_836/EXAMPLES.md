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
