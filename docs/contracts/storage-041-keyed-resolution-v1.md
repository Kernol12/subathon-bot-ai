# STORAGE-041 keyed durable recovery storage v1, part C1b (resolution and restore)

Task #835, contract C1, part C1b (835.5 Q1). Sources, markers, section numbering and the
layout (L, A, F, B, R, S, V, W6) are those of C1a,
`docs/contracts/storage-041-keyed-recovery-v1.md`, cited here and not restated.
"access.cpp": `server/src/sqlite_application_bundle_access.cpp`. Nothing here is
implemented or tested.

## 9. Resolution row (kind 2)

- **K1.** Resolution (r3 l.99-108) is one keyed-recovery work with the reload increment; no
  refusal writes. (1) An access refusal returns AccessDenied or AccessUnknown before §8
  (keyed.hpp:293-294). The store checks access before any caller-input validation of its own;
  core's order (keyed.hpp:177-178) applies inside step (4). (2) No pending pair returns NoReviewPending (keyed.hpp:280) before §8.
  (3) A §8 failure returns a typed refusal naming the V-step; then a K5 failure refuses, no
  write. (4) Core refusals of `resolve_keyed_recovery_review` are returned. (5) Writes, route B
  (L2), from the checked cut S(g, s) (s = r+2 after an admission at r): a resolution whose
  `resolved` timer or debt differs from o's typed columns (R0, the typed base) first moves
  the head as K4; then root (s+1, 0) as A2, kind 2 at (s+1, 1) linked to the episode, root
  (s+2, 0) as A4, and the slot CAS to S(g+2, s+2) with the pending pair NULL, RecoveryReview
  cleared and, after a head move, the new head's base, configuration, Main and Grace; then the
  readback as L7, with H3 for a head move. (6) Route B covers the kind-2 member (835.5 item
  (a)): under the slot root it would leave a member_count 2 root, which the follow refuses
  (follow:315). Generation and revision step by 2 per keyed write: each root envelope
  advances its counters by exactly 1 (follow:541; A2, A4), the slot CHECK
  keeps revision ≤ generation (v22:459), and the next work's follow needs revision ≤
  generation, root member_count 1 and root counters[3] = slot revision (follow:309, :315,
  :319). g, s < max − 1, else `resource_limit` before any write (the follow refuses at max,
  follow:325-326). Roots, kind 2 and CAS are ordinary parts (C1a S3); the resolve increment
  98 / 1,568 / 98 / 27,329,306 stays within the #1252 caps 196 / 27,459,668 / 98 / 27,459,668
  (`keyed_recovery_writer_access.hpp:41-42`).
- **K2 (NEW).** Body = form byte `01`, then `RecoveryKeyedReviewResolution` per B2 without
  `resolution.basis` and `resolution.selected_at_restart`. Core sets them to the input basis and
  the record's Freeze or Count proposal (`downtime_recovery.cpp:705-707`, `:742-744`); the reader
  rebuilds them from the episode. Before writing, the store refuses (no write) unless the
  resolution's basis equals the input basis and selected_at_restart equals the record's chosen
  proposal. Maximum body 69,883 bytes, so always inline.
- **K3.** One resolution per episode: `subathon_clock_episode_once` (installation, episode_ref,
  kind). A kind-2 row whose episode_ref or link differs from its kind 1 is contradictory.
- **K4 (NEW, 835.5 Q2; 835.6, option A of re-check 1).** Head move. A resolution carries no
  balance: it holds timer values, pause and an optional correction (`downtime_recovery.hpp:212-222`;
  `timer_editorial_commands.hpp:21-25`, :100-107). With o the joined select's head token, R0
  (A1) here also returns o's document; then, before any write:
  - **N1.** Three distinct refusals, each before any write, as main keeps them apart (r3
    l.38-39; C1a §8): an o format_ref other than the SAS1 state format
    (`reference_state_internal.hpp:7`) refuses as unsupported (UnknownVersion class; main's
    `unsupported_retained_format`, `application_service.cpp:238-239`, :1758); an o document
    that does not decode by main's SAS1 grammar (`application_state_codec_internal.hpp:7-57`)
    refuses as invalid (main's `invalid_known_document`, `application_service.cpp:240`, :245);
    a decoded document that disagrees with R0's typed columns and balance_count as
    `check_state` compares them (`application_service.cpp:544-562`) refuses as contradictory
    data (`contradictory_document`, :562).
  - **N2.** New state: n = `generated_ref(work key, "keyed-recovery-state")`, the form of
    `sqlite_financial_refunds.cpp:157-162` (#949: "financial-state", :1355); format_ref,
    configuration_ref and balance_count = o's; timer and debt = `resolution.resolved`
    (`downtime_recovery.cpp:714`, :738), which core builds from the review snapshot (:687) that
    K5 binds; balances = o's decoded vector. A resolution carries no retained configuration
    (v22:453 FK), so n keeps o's configuration_ref.
  - **N3.** n's document = SAS1 of N2 with basis o, as main's head moves
    (`application_service.cpp:835`; #949 `financial_refund_application.cpp:175-183`), and o's
    decoded clock observation and policy unchanged: the resolution observes no application
    clock (`downtime_recovery.hpp:233-234`); its decision observation is in kind 2 (K2).
    Stated limit: a document above value_bytes 262,144 (`sqlite-application-bundle-v1.md:370`;
    #949's bound, `financial_refund_application.cpp:177`, `sqlite_financial_values.hpp:15`)
    gives `result_limit` before any write, and the Review hold stays (X45). That is main's code
    for an over-cap state document (`application_service.cpp:241-243`;
    `reference_state_internal.hpp:136`), and the writer's `WorkError` holds it
    (`sqlite_writer.hpp:71`, :77); no enumerator is added.

  Writes; no balance row or per-balance value is bound or returned: the vector travels only
  inside the documents that R0 returns and H1 and H3 bind, counted in S3.
  - **H1.** `INSERT INTO main.subathon_app_states VALUES(?,…)` binds N2-N3 as `prepare_state`'s
    state row (access.cpp:588-592).
  - **H2.** `INSERT INTO main.subathon_app_balances SELECT ?,balance_kind,target_ref,units FROM
    main.subathon_app_balances WHERE token=?` binds n, then o; INSERT … SELECT as on main
    (`rule_chain_store_access.cpp:104`). The rows equal those `prepare_state` writes
    (access.cpp:594-597; v22:431).
  - **H3.** One SELECT, LIMIT 2, binding n's document, n and o, returns n's format_ref,
    configuration_ref, timer and debt columns and balance_count, `document = ?`, o's
    balance_count, the balance-row counts of o and of n, and the count of o's rows joined to n's
    on (balance_kind, target_ref, units). It must return one row with every value H1 bound,
    the flag 1 and five equal counts; under the key (token, balance_kind, target_ref)
    (v22:431) that proves n's rows are o's. Otherwise the store refuses before COMMIT, with
    known rollback. H3 binds each of the three values once, through one CTE
    (`WITH p(d, n, o) AS (VALUES(?, ?, ?))`; the writer admits WITH, `sqlite_writer.cpp:151`) or
    numbered parameters, and S3 counts one binding each. Binding n and o three times each
    instead adds 16,416 bytes, 840,956 in total, still within open().
  - **H4.** `UPDATE main.subathon_app_head SET token=? WHERE singleton=1 AND token=?` (n, o), as
    #949 does (`sqlite_financial_refunds.cpp:1673`); `changes()` = 1.

  After H4, n and its configuration_ref are "the head's" in A2, A4 and the kind-2 row, and
  each root envelope's before token is o (NEW): the next follow checks root base_token and
  envelope after against the head (follow:316, :318).

  `check_state` agreement: n's document holds o's decoded balances and H3 proves n's rows are
  o's, so n agrees exactly when o's document agrees with o's rows, the head invariant that the
  application service checks before it applies to a head (`application_service.cpp:1458`;
  contracted at `application-service-api-v1.md:522`: "contradictory known copies are
  contradictory_document"); N1 checks its counts and typed values. ASSUMPTION: o's per-balance
  agreement is not re-proved; binding o's vector again needs ≥ 252,860 bound bytes at a full
  document, above the 224,036 left. A contradictory o gives a contradictory n, which that check
  refuses (fail-closed).

  Cost: at most 19 / 824,540 / 12 / 939,562 for every state within the bundle limits (C1a S3).
  Main's per-balance form (access.cpp:587-597) would need 1 + b statements. The merged bundle
  contract does not promise that a BundleLimits value fits the writer defaults, and exhaustion
  rolls back honestly (`sqlite-application-bundle-v1.md:389-394`).
- **K5 (NEW, 835.7-835.8: option (b) of re-check 2).** The review snapshot
  (`RecoveryKeyedReviewSnapshot`, keyed.hpp:234-237) is a caller input; the store checks it
  against R0, the slot and the episode after §8 and before core. Main's precedent: core takes
  the snapshot and binds it to the record (keyed.hpp:292-302), and bundle storage refuses a
  caller state that differs from its head (`Access::initial`, access.cpp:600-603; `same_state`,
  `sqlite_application_bundle_values.hpp:34-44`). The store refuses with StaleReview, no write
  (NEW: core's refusal for a snapshot not bound to the review, keyed.hpp:279,
  `downtime_recovery.cpp:688`), unless:
  - `review.current.values.timer` (its five fields) and `time_debt_ms` equal o's typed columns
    (R0);
  - `review.pause` equals the slot document's decoded pause (M1), every `PauseState` field;
  - `review.episode_ref` equals the pending episode's episode_ref (V1);
  - `review.current.revision` is the checked cut S(g, s): i64 g then i64 s, 16 bytes, as R3's
    checkpoint_ref (NEW); core binds the command's and authority's revision to it
    (`downtime_recovery.cpp:633`, :636);
  - while o's configuration_ref equals the input basis's `configuration_revision` (R3, V5),
    `review.current.values.config` equals the decoded episode input's `config` (B2 bytes;
    `downtime_recovery.hpp:87`). Reachable through main's core: core copies the snapshot's
    config into `resolved` (`downtime_recovery.cpp:687`) and compares it with no stored value,
    so a differing config reaches this check.

  Core binds `timer_lineage` and `facts_bundle_ref` to the input basis
  (`downtime_recovery.cpp:638-639`) and `record` to the stored record (RecordMismatch,
  `downtime_recovery_keyed.cpp:703`). Neither bound nor refused, as main takes them from the
  caller (§14; `application_service.hpp:197-198`, which `same_state` does not compare): the cap
  `maximum_remaining_ms`, `observed_at`, and the config after a configuration_ref change, on
  which the resolution is accepted (835.8). Kind 2 records all three (K2; r3 l.106). K5
  compares values that R0, the joined select and §8 already read, so it adds no statement,
  bound byte or result row (C1a S3 unchanged).
- **K6 (NEW, 835.9-835.10: option (b) of re-check 3).** Hard-end head move. Core accepts a
  snapshot timer other than the hold's only when it is Finished (`consistent_hold`,
  `downtime_recovery.cpp:642-650`, checked at :688) and refuses an Active one whose deadline is
  reached (WaitObservationRequired, :691-694). K5 binds the snapshot timer to o, so the stored
  head carries the hard end before a resolution. Exactly two writes move the head for it, and
  nothing else at admission moves the head (C1a A1):
  - **E1.** Admission (C1a L1), when the record's preview `review_hold` timer
    (`downtime_recovery.hpp:128`; keyed.hpp:165-169) is Finished and differs from o's typed
    timer: the hard end at restart (`make_preview` applies `observe_hard_end`, :603, :488-490;
    the keyed preview, `downtime_recovery_keyed.cpp:280`, :301). n's timer = the hold's timer.
  - **E2.** The resumed-wait write (C1a §8), when the wait observation (`observe_validated_wait`,
    :655-663, via `downtime_recovery_keyed.cpp:637`) returns a Finished timer while o's is
    Active: the hard end passed during the wait (:660-661). n's timer = that Finished timer.

  Form check (NEW, 835.12: option (ii) of re-check 4), on values already read, with no new
  binding: E1 and E2 move the head only when n's timer is o's typed timer (R0) in hard-end form
  (lifecycle Finished, awaiting_confirmation 0, o's phase, Main and Grace) and core's deadline
  is Reached (E1: the preview's `deadline_at_restart`, `downtime_recovery.hpp:129`; E2: the
  `RecoveryReviewWait` deadline, `downtime_recovery.hpp:163`, set at :660-663). A Finished hold
  (E1) or wait timer (E2) that differs from o's typed timer and fails either condition refuses
  before any write, as main's `same_state` refuses a caller state that differs from the head
  (`sqlite_application_bundle_values.hpp:34-44`): restore is blocked (W6.6, the refusal naming
  K6), E1 admitting no episode (old closure kept) and E2 keeping the Review hold as stored. The
  check compares values that R0 and core already returned: no statement, bound byte or row.

  The hard end sets lifecycle Finished and awaiting_confirmation 0 and keeps Main and Grace
  (`timer_lifecycle.cpp:44-48`). Each move runs in its work's existing transaction, after A1's
  checks and before the work's first root, as K4 with n's debt = o's: R0 also returns o's
  document (or a second R0 does, when the work decides after the typed R0); N1-N3, H1-H4 and
  "After H4" apply, so the roots' base and before token, the slot CAS's base, configuration,
  Main and Grace and, in E1, the episode and page rows (C1a L5-L6) take n; L7 adds H3. N3's
  limit refuses the work with `result_limit` before any write, known rollback (E1: no episode is
  admitted; E2: the Review hold stays as stored). W6.3's exact new closure includes head n and
  its rows. Ordinary parts, upper bounds counting both R0 reads (`sizes-fix4.py`): admission
  18 / 733,996 / 12 / 857,298 and reload with its write 15 / 696,830 / 10 / 820,140, within
  open(); H3's triple binding adds 16,416 bound bytes. C1a S3's rows are unchanged.

  Not here (835.12): a hard end reached while the server keeps running a Review, with no
  restart, is committed to the head by #836's live projection (r3 l.96; §14). Until that write,
  K5 binds the snapshot timer to o (Active), so a resolution observed at or after the hard end
  gives core's WaitObservationRequired (:691-694), no write (X48). The two writes stay two.
  Stated limit (NEW, 835.12: option (i) of re-check 4; follow-up issue): N3 adds at most 4,100
  bytes (o's token as the basis, X45), so an o document within that of 262,144 cannot take the
  hard end here. E1 gives `result_limit` before any write, the old closure kept, and a fresh
  attempt (W6.3) meets the same limit (X49); E2 keeps the Review hold as stored, and each
  resolution observed at or after the hard end gives WaitObservationRequired (X50).

## 11. G834-1 restart restore (#318 comments 7284147343, 7284155206)

- **G1.** The #318 Start stage is the only production caller of `stage_clock_checkpoint_initial`
  (`sqlite_clock_checkpoint.hpp:48-52`); installation, timer and lineage come from the admitted
  Start that calls it, then the slot document binds them (follow:90-98). Main admits the initial
  stage on v22 only (`sqlite_application_bundle.cpp:92`). Dependency of #835's implementation
  stage, not owned here (835.3 Q3; #1296, #1297): the initial stage widened to heads 23-25, and
  an admitted Start producer of installation, timer and lineage with the keyed review authority
  echo (keyed.hpp:264-270). The #835 store becomes a production caller only when both land; C1,
  C2 and the tests stages use fixtures.
- **G2.** Restore reads the slot's installation, timer and lineage first. The pending episode
  (V1), the input basis (R3) and every new evidence row must equal them, else restore is blocked.
- **G3.** A store with no slot has no checkpoint to restore (r3 l.248): the #835 restore entry
  refuses and never stages an initial checkpoint. A slotless store's existing paths are unchanged
  (follow:280-282) until its slot is created (#1134 or the G1 dependency).

## 12. `last_proved_frontier` (1133.1)

- **P1 (NEW).** `delivery.last_proved_frontier` = the restored cut's slot frontier (fix2 l.52).
- **P2 (ASSUMPTION).** With both present, a frontier after the cut's checkpoint UTC is
  contradictory and blocks restore.
- **P3.** A slot coverage hold present at the cut sets `declared_unavailable` =
  UnresolvedFrontier (r3 l.145; keyed.hpp:100-102).
- **P4.** After the restore commits, the slot frontier is the restart UTC iff the keyed outcome
  is a closure; otherwise it stays `last_proved_frontier` (r3 l.144-145).

## 13. Slot pause mapping (fix2 l.52; `pause_policy.hpp`)

- **M1.** Pause mask bit i is `PauseReason` index i (Manual … StreamStatusUnknown; RecoveryReview
  is bit 4); pending durations in `PauseState` order (offline, client, unknown); then the notice.
- **M2.** Stream fact status is `StreamStatus` index (Online 0, Offline 1, Unknown 2); an absent
  stream fact and an admitted Unknown stay distinct (r3 l.29). Client fact connected 0 or 1.
  Limit (835.4): a client Unknown (`pause_policy.hpp:66`) leaves the client fact absent, read as
  unavailable and never as a known value; the absent/Unknown distinction applies to the stream
  lane only, as the specification §4 distinguishes Unknown for the stream status only.
- **M3.** Before the first restored live state, resumed wait included, restore applies
  `clear_pause_pending_at_restart` (`pause_policy.hpp:107`; r3 l.19-21); the episode input keeps
  the stored pending values.
- **M4.** Fresh facts after restart go through `observe_stream_signal` and
  `observe_client_signal` (`pause_policy.hpp:84`, `:96`) and compose on one PauseState.

## 14. Dependency capabilities

C1a §14 applies; these rows are added.

| Capability | Source | Status |
| --- | --- | --- |
| Resolution's basis and selected proposal | `downtime_recovery.cpp:705-707, :742-744` | observed |
| Admitted Start producer of installation/timer/lineage and the keyed review authority echo | none on main | unknown: dependency of the implementation stage (835.3 Q3) |
| Work operation key (NEW, 835.5 Q3: a caller input, A4); restart observation, gap qualification | #1297, #294, #836 | unknown: tests supply them; never read as a known value |
| App state, balance and head rows and their writer encoding (K4) | v22:431, :441, :453; access.cpp:587-597; `sqlite-application-bundle-v1.md` | contracted |
| New head state producer (K4 N1-N3): SAS1 grammar, `check_state`, `generated_ref` form, basis convention | `application_state_codec_internal.hpp:7-57`; `application_service.cpp:544-562`, :835; `sqlite_financial_refunds.cpp:157-162`; `financial_refund_application.cpp:175-183` | observed (merged internal code); n's clock and policy copy is NEW |
| INSERT … SELECT through the writer (K4 H2) | `sqlite_writer.cpp:151` admits INSERT; `rule_chain_store_access.cpp:104`, `sqlite_account_sessions.cpp:1109` | observed |
| H3's correlated counts in a guarded SELECT | C1a §14 row "Correlated `count(*)`/`max()`" | unknown: T2 checks it |
| Review snapshot fields K5 binds: timer, debt, pause, episode_ref, revision; config while configuration_ref is unchanged | R0, slot document (M1), V1, the checked cut, V5 | contracted (K5 checks each) |
| Snapshot cap `review.current.values.maximum_remaining_ms` (K5) | caller, as main's `maximum_main_ms` (`application_service.hpp:197`) | unknown: unbound caller input (835.8); no stored source holds a cap (v22:453, SAS1, slot document); kind 2 records it |
| Snapshot decision observation `review.observed_at` (K5) | caller, a fresh observation at the decision | unknown: unbound caller input (835.8); the slot holds only the restart observation; kind 2 records it |
| Snapshot config after a configuration_ref change since admission (K5) | caller, as main's `timer_config` (`application_service.hpp:198`) | unknown: unbound caller input, accepted and not refused (835.8); the episode input holds the old config, and main decodes no retained configuration to TimerConfig; kind 2 records it |
| Hard end reached while the server keeps running a Review (K6 "Not here") | #836's live projection (835.12; r3 l.96) | unknown: a hard end reached while the server keeps running a Review is committed by #836's live projection; until that write a resolution observed at or after the hard end gives WaitObservationRequired (X48); never read as committed |

## 15. Examples

Conventions as C1a §15.

| ID | Rule | Input | Expected |
| --- | --- | --- | --- |
| X25 | V1, G2 | slot lineage differs from episode lineage | blocked |
| X26 | R3, G2 | valid store, reload | input basis = slot lineage, cut generation/revision, config ref |
| X30 | W6.5 | record with gap Unknown, Count configured | restore proceeds with the Review hold |
| X31 | K1-K2 | resolve Freeze on X3 | kind 2 inline at (s+1, 1), linked to (r+1, 1); slot root member_count 1; pending pair and RecoveryReview cleared; rebuilt selected = freeze |
| X32 | K1 | second resolve of X31's episode | NoReviewPending; no write |
| X33 | K1 | resolve with denied access | AccessDenied; no write; nothing from the record disclosed |
| X34 | P1 | slot frontier absent; then 5,000 | input frontier absent; 5,000 |
| X35 | P2 | frontier 9,000, checkpoint UTC 8,000 | blocked |
| X36 | P3 | slot coverage hold present | declared UnresolvedFrontier |
| X37 | P4 | closure at restart 12,000; then unavailable | slot frontier 12,000; unchanged |
| X38 | M3 | pending 900/400/200 stored; restart | live pending all absent; episode input keeps 900/400/200 |
| X39 | M2 | stream fact absent vs admitted Unknown | different slot bytes; Unknown sets notice |
| X40 | G3 | v22 store with head and no slot | restore refuses; no slot staged |
| X41 | K3 | fixture inserts a second kind 2 for X31's episode | SQL error, known rollback |
| X42 | K1 | resolve with denied access on an X19 store | AccessDenied; no write; no V4 result disclosed |
| X43 | M2 | client connected 1, then an admitted client Unknown | client fact absent; never read as connected |
| X44 | K4, S5 | head move caused by Count: X3 with an Active timer and a record that admits CountElapsed over a positive qualified gap, resolved with choice Count and a snapshot K5 binds, so `resolved` Main is below o's; o has 1,024 balances, every other ref max (basis 4,096, no clock segments), targets of 223 bytes (956) and 222 bytes (68): SAS1 fixed part 20,548 + 13 × 1,024 + 228,284 = 262,144 | commits within open() plus the reload increment; n's document is 262,144 bytes and decodes to o's balances; n's 1,024 rows equal o's; head, slot base and root after = n |
| X45 | K4 N3 | as X44 (the same Count head move), but o has no basis and targets sized so that o's document is 262,144 | n's document would be 266,244: `result_limit` before any write; Review hold kept |
| X46 | K6 E1, K5 | hold Finished at restart: X3 under policy Review with o Active, the restart input's timer o's and the hard end at or before the restart UTC; then resolve Freeze with a snapshot K5 binds | admission moves the head to n: Finished, awaiting 0, o's Main, Grace and debt (:603, :488-490; `timer_lifecycle.cpp:45-48`); slot base n. The resolution is accepted through the store: `consistent_hold` passes on Finished (:645), the deadline check skips a timer that is not Active (:691), the timer is kept (:708-715), so `resolved` equals n and moves no head (K1(5)); kind 2 written; pending pair and RecoveryReview cleared |
| X47 | K6 E2, K5 | hard end passed during the wait: X3 under policy Review with o Active, the restart input's timer o's and the hard end after the restart UTC, so the hold is o's Active timer; a reload whose wait observation is at or after the hard end; then resolve Freeze with a snapshot K5 binds | a resolution before that wait write, observed at or after the hard end: core's WaitObservationRequired (:691-694), no write; the wait write moves the head to n (Finished, awaiting 0, o's Main, Grace and debt; :655-663, :488-490) before A4-A5, keeping pair and mask; then the resolution is accepted as in X46 |
| X48 | K6 "Not here", K5 | hard end while the server keeps running: X3 under policy Review with o Active, the restart input's timer o's and the hard end after the restart UTC, so the hold is o's Active timer; no restart, reload write or #836 write after the hard end; resolve Freeze with a snapshot K5 binds (timer o's, Active), observed at or after the hard end | core's WaitObservationRequired (:691-694), no write; head o, pending pair and RecoveryReview kept; a snapshot with a Finished timer instead differs from o's lifecycle: StaleReview (K5), no write |
| X49 | K6 stated limit, E1, N3 | as X46 (hold in o's hard-end form, deadline Reached), but o as in X45 (no basis, document 262,144) | n's document would be 266,244: `result_limit` before any write, known rollback; no episode admitted; old closure kept; a fresh admission attempt (W6.3) gives the same |
| X50 | K6 stated limit, E2, N3 | as X47, but o as in X45 | the wait write gives `result_limit` before any write, known rollback; head o, pending pair and Review hold kept as stored; a resolution observed at or after the hard end with a snapshot K5 binds gives WaitObservationRequired (:691-694), no write |

## 16. Tests-stage obligations (835.4 on R835C1-10; 835.5, re-check 1 for K2 and K4; 835.7-835.8 for K5)

The tests stage's case table adds rows for M1 (mask bits); M4 (lane composition); K1
(AccessUnknown; a §8 failure under allowed access names the V-step; g or s = max − 1 gives
`resource_limit` before any write); K2 (basis or selected_at_restart differs: refused, no
write); K4 (H3 refuses before COMMIT, known rollback, when one copied balance differs or
the head state row is missing; N1 refuses an o whose document disagrees with its typed
columns; N1 with an unknown format_ref: unsupported, distinct from contradictory; N1 with an
o document that does not decode: invalid, distinct from both); and K5, one row per refusal,
each StaleReview with no write: a snapshot timer differing from o's in one field (five rows:
lifecycle, phase, Main, Grace, awaiting_confirmation); debt; pause; episode_ref; revision
(another cut); and, with configuration_ref unchanged since admission, a config other than the
episode input's (bound). In each refusal row every other input matches, so core alone would
accept it; in a timer row the snapshot timer equals the record's review hold
(`downtime_recovery.cpp:688`) and the fixture's o differs from it in that field. One K5 row
accepts: head and slot on a configuration_ref changed since admission and a caller config other
than the episode input's; the resolution commits on the caller's config, and kind 2 records it.

K6's form check (NEW, 835.12) adds one row each, the deadline Reached in both, so only the
form differs; o Active with Main 600,000:
- **E1:** X46's store, but the restart input's timer has Main 300,000, so the review hold is
  Finished with Main 300,000. Restore is blocked before any write (W6.6, naming K6): no episode,
  head o, old closure kept.
- **E2:** X47's store, but the wait snapshot's timer has Main 300,000, so the wait timer is
  Finished with Main 300,000. Restore is blocked before any write (W6.6, naming K6): head o,
  Review hold kept as stored.
