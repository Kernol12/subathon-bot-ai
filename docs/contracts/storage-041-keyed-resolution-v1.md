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
  (3) A §8 failure returns a typed refusal naming the V-step. (4) Core refusals of
  `resolve_keyed_recovery_review` are returned. (5) Writes, route B (L2), from the checked cut
  S(g, s) (s = r+2 after an admission at r): a branch that changes the typed base first moves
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
  - **N1.** o's format_ref is the SAS1 state format (`reference_state_internal.hpp:7`); o's
    document decodes by main's SAS1 grammar (`application_state_codec_internal.hpp:7-57`) and
    agrees with R0's typed columns and balance_count as `check_state` compares them
    (`application_service.cpp:544-562`); else contradictory data, no write.
  - **N2.** New state: n = `generated_ref(work key, "keyed-recovery-state")`, the form of
    `sqlite_financial_refunds.cpp:157-162` (#949: "financial-state", :1355); format_ref,
    configuration_ref and balance_count = o's; timer and debt = `resolution.resolved`
    (`downtime_recovery.cpp:714`, :738); balances = o's decoded vector. The store refuses, no
    write, if `resolved.config` differs from the review snapshot's `current.values.config`
    (`downtime_recovery.cpp:687`): a resolution carries no retained configuration (v22:453 FK).
  - **N3.** n's document = SAS1 of N2 with basis o, as main's head moves
    (`application_service.cpp:835`; #949 `financial_refund_application.cpp:175-183`), and o's
    decoded clock observation and policy unchanged: the resolution observes no application
    clock (`downtime_recovery.hpp:233-234`); its decision observation is in kind 2 (K2).
    Stated limit: a document above value_bytes 262,144 (`sqlite-application-bundle-v1.md:370`;
    #949's bound, `financial_refund_application.cpp:177`, `sqlite_financial_values.hpp:15`)
    gives `resource_limit` before any write, and the Review hold stays (X45).

  Writes, with no balance bound or returned:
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
    known rollback.
  - **H4.** `UPDATE main.subathon_app_head SET token=? WHERE singleton=1 AND token=?` (n, o), as
    #949 does (`sqlite_financial_refunds.cpp:1673`); `changes()` = 1.

  After H4, n and its configuration_ref are "the head's" in A2, A4 and the kind-2 row, and
  each root envelope's before token is o (NEW): the next follow checks root base_token and
  envelope after against the head (follow:316, :318).

  `check_state` agreement: n's document holds o's decoded balances and H3 proves n's rows are
  o's, so n agrees exactly when o's document agrees with o's rows, the head invariant that the
  application service checks before it applies to a head (`application_service.cpp:1458`); N1
  checks its counts and typed values. ASSUMPTION: o's per-balance agreement is not re-proved;
  binding o's vector again needs ≥ 252,860 bound bytes at a full document, above the 224,036
  left. A contradictory o gives a contradictory n, which that check refuses (fail-closed).

  Cost: at most 19 / 824,540 / 12 / 939,562 for every state within the bundle limits (C1a S3).
  Main's per-balance form (access.cpp:587-597) would need 1 + b statements. The merged bundle
  contract does not promise that a BundleLimits value fits the writer defaults, and exhaustion
  rolls back honestly (`sqlite-application-bundle-v1.md:389-394`).

## 11. G834-1 restart restore (#318 comments 7284147343, 7284155206)

- **G1.** The #835 store is the only production caller of `stage_clock_checkpoint_initial`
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
| X44 | K4, S5 | resolve with a head move on X3; o has 1,024 balances, every other ref max (basis 4,096, no clock segments), targets of 223 bytes (956) and 222 bytes (68): SAS1 fixed part 20,548 + 13 × 1,024 + 228,284 = 262,144 | commits within open() plus the reload increment; n's document is 262,144 bytes and decodes to o's balances; n's 1,024 rows equal o's; head, slot base and root after = n |
| X45 | K4 N3 | as X44, but o has no basis and targets sized so that o's document is 262,144 | n's document would be 266,244: `resource_limit` before any write; Review hold kept |

## 16. Tests-stage obligations (835.4 on R835C1-10; 835.5, re-check 1 for K2 and K4)

The tests stage's case table adds rows for M1 (mask bits); M4 (lane composition); K1
(AccessUnknown; a §8 failure under allowed access names the V-step; g or s = max − 1 gives
`resource_limit` before any write); K2 (basis or selected_at_restart differs: refused, no
write); and K4 (H3 refuses before COMMIT, known rollback, when one copied balance differs or
the head state row is missing; N1 refuses an o whose document disagrees with its typed
columns; N2 refuses a changed `resolved.config`).
