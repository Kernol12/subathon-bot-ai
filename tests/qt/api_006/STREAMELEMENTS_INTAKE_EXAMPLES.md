# StreamElements intake examples (#1078)

The contract of [#1078](https://github.com/Kernol12/subathon-bot-ai/issues/1078) is
`server/include/subathon/server/streamelements_intake_profile.hpp` and this table (advisor
decisions 1078.1 to 1078.3; the #1348 design, 1348.1 S2 and Q5). One QtTest function per row
in `streamelements_intake_tests.cpp`. Synthetic values only. Expected values come from the
cited rulings and the owner contracts, never from the code.

**Givens.**
- R = {`scope("install", "room-1")` = {install, streamelements, room-1, astro}, registry
  `se.reg.r1`, profile `se.profile.r1`, cursor `se.cursor.v1`, generation g = `g3`}.
- R_O (A, L and P3 owner rows) = {the api_006 fixture scope {install, P, A, S}, registry
  `se.reg.r1`, the fixture's profile `history-v1` and cursor `cursor-contract`, generation
  `g3`}: the fixture's authority and registry accept only these (1348.1 test seam).
- Q = the first-connect request {R.scope, fence {2, 2, 2, g}, R.profile}, no frontier.
- C(g) = {Q echoed, {`streamelements.astro.live-only.v1`, `streamelements.tip`, no position, g,
  `streamelements.astro.first-connect.v1`}, inclusive}; CUT1(g) = `encode_cut(C(g))`.
- T = the #369 Attempt that shipped `streamelements_astro::ingest` gives for a synthetic
  channel.tips frame: room `room-1`, `_id` `tip-1`, transactionId `transaction-1`, amount 4.2
  USD, username `Synthetic Donor`, createdAt `2026-01-02T04:04:05.123+01:00`, status `success`.
- S = {R.scope, fence {2, 2, 2, g}, R.profile}. Near-miss probes of a token X: a prefix, X plus
  a suffix, X upper-cased, empty, and the Twitch value; one assertion each.

| Row | Given → input | Expected | Source |
| --- | --- | --- | --- |
| C1 | History(R).observe_cut(Q) | C(g3), compared field by field, whole tokens | 1348.1 S2, Q5 |
| C2 | Q with: account `room-2`; provider near-misses of `streamelements` (Twitch `twitch`); stream near-misses of `astro` (Twitch `eventsub`); profile near-misses of `se.profile.r1` (Twitch `tw.profile.r1`); generation `g9`, `G3`, empty; a prior frontier | `unproved`, each | 1348.1 S2 |
| C3 | Q with purpose import_upper, gap_upper, new_only_handoff, legacy_adoption; fetch_page(any) | `temporarily_unavailable`, each | #1303, 374.2 Q6, 1078.1 Q3 |
| P1 | profile(R).validate_cut and attest_cut (two before-fences, Q, C(g3)) | true, true; C(g3) with position `1`, generation `g9`, exclusive, or format, namespace or cut-proof near-misses: false, each, both members | 1348.1 S2 (#1400 shape) |
| P2 | qualify_live_item(CUT1(g3), {S, empty position}) | NewSide; singly: position `12`, account `room-2`, profile `se.profile.r2`, selection generation `g9`, retained CUT1(`g9`), retained empty, retained Twitch CUT1(g3), retained C(g3) exclusive: Unknown, each | 1078.3 point 1 |
| P3 | Live.observe_progress(any); profile(R) members; owner CheckpointFirst under R_O after activation | `unsupported`; validate_live, attest_live, resolve_retained_live empty, scope, revisions, cursor, generation from R, history and live borrowed; CheckpointFirst `unproved`, no operation row, frontier absent | 1348.1 S2 |
| M1 | to_item(T) | key `streamelements.tip:tip-1`, role `support`, namespace `streamelements.tip`, identifier `tip-1`, facts = T's receipt facts, empty position, membership proof and disjointness proof, activity absent, source time reliable, evidence confirmed, kind support, award class `individual`, aggregate metric absent, normalized `streamelements.astro.tip.v1`; each field compared whole | 1078.1 Q2, header |
| M2 | to_item(T), T's facts carrying payment reference {`streamelements.transaction`, `transaction-1`} | activity == absent, compared as a whole value | 1078.3 point 3, 369.1 |
| M3 | to_item(T) with source time absent and evidence unknown | source time absent, evidence unknown | header |
| A1 | fixture: SE profile under R_O on {install, P, A, S}; the Twitch profile on {install, P, B, S} (own overlap set, primary); activate | committed; SE source cut = SE CUT1(g3), Twitch source cut = Twitch CUT1(g3), both frontiers absent | 1348.1 Q5, 1078.1 point 1 |
| A2 | A1 with the SE lane's history `HistoryRefusal` (control: A1 commits) | `unavailable`; neither source activated | connector_intake_start.cpp prepare, 374.2 Q6 |
| L1 | R_O activated; live submit to_item(T) | `held`: audit only, one receipt, entry settled observed only (phase 2, no contribution), no contribution, the disjointness hook not consulted, no award | 1078.1 Q1 (b), 1078.3 point 4 |
| L1 variants | after T, a second tip `tip-2` sharing exactly one of: transactionId, amount, username, createdAt | each `held` as L1 (equal fields confer no proof, r3 l.104-106) | 1078.1 point 4 |
| L2 | — | covered by L1: with an empty proof no validator is asked (connector_intake_live.cpp:194-195) | 1078.2 |

M1 and L1 describe `to_item` and a submit without a rule cut. Since #1587 the program sends live tips
with a v2 tag, a proof and a cut: `docs/contracts/streamelements-live-tips-v1.md`.

Dropped: V1-V3 (no validator is built, 1078.1). 12 rows: C 3, P 3, M 3, A 2, L 1, plus four
L1 variants as data rows of the L1 function (L2 is covered by L1).
