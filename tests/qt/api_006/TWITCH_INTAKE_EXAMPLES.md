# TWITCH-005b examples (#1348)

The contract of [#1348](https://github.com/Kernol12/subathon-bot-ai/issues/1348) is
`server/include/subathon/server/twitch_intake_profile.hpp` and this table (advisor
decision 1348.1; scope report session 0c958a74 with its errata E1 and E2). One QtTest
function per row in `twitch_intake_tests.cpp`. Synthetic values only.

**Givens.**
- R = {`scope("install", "1001")` = {install, twitch, 1001, eventsub}, registry `tw.reg.r1`,
  profile `tw.profile.r1`, cursor `tw.cursor.v1`, generation g = `g3`}.
- R_O (O rows) = {the api_006 fixture scope {install, P, A, S}, registry `tw.reg.r1`, the
  fixture's profile `history-v1` and cursor `cursor-contract`, generation `g3`}: the
  fixture's authority and registry accept only these (1348.1 test seam).
- Q = the first-connect request {R.scope, fence {2, 2, 2, g}, R.profile}, no frontier.
- C(g) = {Q echoed, {`twitch.eventsub.live-only.v1`, `twitch.eventsub.message`, no position,
  g, `twitch.eventsub.first-connect.v1`}, inclusive}; CUT1(g) = `encode_cut(C(g))`
  (connector_intake_start.hpp).
- N(T) = the #335 notification frame of type T, broadcaster 1001, message_id `m-1`,
  normalized by #335 and mapped by `to_item`. S = {R.scope, fence {2, 2, 2, g}, R.profile}.

| Row | Given → input | Expected |
| --- | --- | --- |
| V1 | validator(R)(S, N(cheer)) | proved |
| V2 | as V1 for subscribe, subscription_gift (gifter), subscription_message (three data tags) | proved, each |
| V3 | V1 with the subscribe proof on the cheer item (Q2) | unproved |
| V4 | V1 with scope account 1002; separately provider Q; separately stream chat | unproved, each |
| V5 | V1 with selection profile `tw.profile.r2` | unproved |
| V6 | V1 with identifier namespace `twitch.eventsub.message2`, `twitch.eventsub`, empty | unproved, each |
| V7 | V1 with award class `gift_recipient`; separately `aggregate` | unproved, each |
| V8 | V1 with proof `twitch.eventsub:channel.cheer.v2`, the proof plus a trailing space, the bare prefix `twitch.eventsub:`, the proof upper-cased, empty | unproved, each |
| V9 | V1 with identifier absent; separately empty | unproved, each |
| A1 | History(R).observe_cut(Q) | C(g), compared field by field |
| A2 | Q with purpose import_upper, gap_upper, new_only_handoff, legacy_adoption | unsupported, each |
| A3 | Q with account 1002; profile `x`; generation `g9`; a prior frontier | unproved, each |
| A4 | fetch_page(any); Live.observe_progress(any) | unsupported; unsupported |
| P1 | profile(R).validate_cut(any fence, Q, C(g)) and attest_cut(same) | true, true |
| P2 | P1 with C(g) altered: position `1`; another proof; generation `g9`; exclusive; another format; another namespace | false, each, both members |
| P3 | qualify_live_item(CUT1(g), {S, empty position}) | NewSide |
| P4 | P3 with position `12`; account 1002; profile `tw.profile.r2`; retained CUT1(`g9`); retained empty | Unknown, each |
| P5 | profile(R) | validate_live, attest_live, resolve_retained_live empty; scope, revisions, cursor, generation from R; history and live borrowed |
| M1 | to_item(N(cheer)) | every Item field as the header states, compared whole |
| M2 | to_item of a gifted subscribe (is_gift true) | award class `gift_recipient`, proof `twitch.eventsub:channel.subscribe.v1` |
| O1 | api_006 fixture, R_O bound; register, activate | committed; source cut = CUT1(g3); frontier absent |
| O2 | O1, live submit to_item(N(cheer)) | committed; one contribution; validator consulted once |
| O3 | O2 retried with the same key | exact_replay; validator not consulted again |
| O4 | O1, live item whose proof is another type's (Q2) | held: audit only, no contribution |
| O5 | O1, live item with position `12` | unproved, no write |
| O6 | O1, CheckpointFirst | unproved; no operation row; frontier absent |
| O7 | O1, OpenGap | unproved; zero rows in `subathon_intake_gaps` |
| O8 | O1, BeginHistory import | unsupported, no write |
| O9 | register only (no activation), live item | stale, no write (E2: the pending fence {1, 1, 1, g0} cannot match the profile bound at g3) |
| O10 | O2, reopen the writer, new live item `m-2` | committed (cut and profile survive the reopen) |

30 rows: V 9, A 4, P 5, M 2, O 10 (E1).
