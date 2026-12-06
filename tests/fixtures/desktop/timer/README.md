# DESKTOP-002A fixed fixture data and case table

These synthetic values are the desktop fixture contract for #1178. The later
CONTRACT-006* task must carry the same values or revise the fixture. No wire
encoding is established here. Spec references below are line numbers at
`4491c0a0685cd5098c3297b2fb54a2269c8c34df`.

## Snapshot examples

`snapshots.json` keys are fixture tags. Omitted members mean unavailable.
An explicit null cap or hard end means disabled.
Durations are whole milliseconds. Observation and hard end are UTC instants.
Clock reference is the server clock reading at observation, distinct from the
desktop's monotonic elapsed-time source. Each received fixture is a fresh sample
anchored at receipt. A countdown reaching zero locally stays at zero in its
sampled state until another sample arrives.

| Fixture data | Meaning and source |
| --- | --- |
| observation, clock | UTC observation and independent clock reference, §4:190,194 |
| lifecycle, phase, waiting, main, grace | Ready/Active/Finished, Main/Grace, confirmation flag, independent countdowns, §4:168–175,184–190 |
| holds | Independent Manual/Scheduled/Offline/ClientDisconnect/Recovery/Other reasons, §4:186–188,200 |
| cap, hardEnd | Optional remaining cap and authoritative deadline, §4:158–159,170–171 |
| endMode, graceDuration, graceBudget, unusedShared | Immediate/Grace/Confirm, configured duration, Fresh/Shared and unused budget, §4:168–172 |
| offline, clientDisconnect, unknownTimeout | Independently available signal (Available/Unavailable/Unknown), configured delay, pending delay and established reason. No client identity. §4:163–166,173 and plan-v3:19,95 |
| schedule | Local occurrence, configured timezone, Shift/Skip, Once/Twice and scripted future UTC occurrences, §4:194 |
| downtime, checkpointInterval, recoveryGap | Server-supplied CountElapsed/Freeze/Review, checkpoint cadence and offline gap, §4:162,198–200 |

### Projection cases

All expected snapshots round-trip whole, including fields outside the active
countdown. Times below are local advances after receipt. A change in the clock
alone never changes the sampled lifecycle, wait flag, phase or holds.

| `status` row | Snapshot, local advance | Expected status and Main/Grace display (ms) | Source |
| --- | --- | --- | --- |
| ready | ready, 900 | Ready, 8000/4000 | §4:184–190 |
| running | running, 1250 | Running, 6750/4000 | §4:188–190 |
| main-at-zero | running, 8000 | Running, 0/4000 | §4:168,190 |
| main-past-zero | running, 9000 | Running, 0/4000 | §4:168,190 |
| grace | grace, 1250 | Grace, 0/2750 | §4:168–174,188–190 |
| grace-at-zero | grace, 4000 | Grace, 0/0 | §4:169,190 |
| grace-past-zero | grace, 5000 | Grace, 0/0 | §4:169,190 |
| finished | finished, 900 | Finished, 0/1750 | §4:176–177,184–190 |
| waiting | waiting, 900 | Awaiting confirmation, 0/4000 | §4:168,175 |
| paused-main | two-holds, 900 | Paused, 8000/4000, both reasons | §4:186–188 |
| paused-grace | recovery-held, 900 | Paused, 0/3200, Grace retained | §4:188,200 |
| hard-end-paused | hard-end, 900 (deadline +500) | Paused, 8000/4000, deadline preserved until replacement snapshot | §4:170,188–190 |
| hard-end-grace | grace-hard-end, 900 (deadline +500) | Grace, 0/3100, deadline preserved until replacement snapshot | §4:170,190 |
| offline-pending | offline-pending, 900 (pending 500) | Running, 7100/4000, pending 500 as sampled | §4:173,190 |
| disconnect-pending | client-pending, 900 (pending 750) | Running, 7100/4000, pending 750 as sampled | §4:173,190 |
| unknown-offline-held | unknown-offline-held, 900 | Paused, 8000/4000, established Offline retained | §4:163–165 |
| unknown-snapshot | unavailable, 900 | No status, both durations unavailable | AGENTS.md unknown fields, §4:190 |
| missing-main | missing-main, 900 | Running, Main unavailable/4000 | AGENTS.md unknown fields, §4:190 |
| missing-grace | missing-grace, 900 | Grace, 0/Grace unavailable | AGENTS.md unknown fields, §4:190 |
| missing-holds | missing-holds, 900 | No derived status, 8000/4000 frozen | AGENTS.md unknown fields, §4:188–190 |
| missing-wait | missing-wait, 900 | No derived status, 8000/4000 frozen | AGENTS.md unknown fields, §4:175,188–190 |
| missing-phase | missing-phase, 900 | No derived status, 8000/4000 frozen | AGENTS.md unknown fields, §4:185,188–190 |
| settings | settings, 900 | Ready, 8000/4000, complete settings preserved | §4:158,163,168–173,194,198 |
| alternate-settings | alternate-settings, 900 | Ready, 8000/4000, including explicitly disabled cap and hard end | §4:158,168–173,194,198 |
| immediate-freeze | immediate-freeze, 900 | Ready, 8000/4000, Immediate end and Freeze downtime preserved | §4:162,168 |

Ready and Finished ignore phase, wait and holds for countdown animation because
they are outside the Active lifecycle. Any known independent hold freezes either
Active phase, irrespective of its source. Confirmation freezes the countdown
independently of holds. Optional display-only fields are pass-through values
irrespective of status and do not multiply the clock cases.

| `transitions` row | Successive snapshots and observations | Expected display (Main/Grace ms) | Source |
| --- | --- | --- | --- |
| start-and-expire | ready, running +9000, grace +5000, finished +900 | Ready 8000/4000, Running 0/4000, Grace 0/0, Finished 0/1750 | §4:168–169,184–190 |
| overlapping-holds | two-holds +900, scheduled-only +900, running +900 | Paused 8000/4000 (Manual + Scheduled), Paused 8000/4000 (Scheduled), Running 7100/4000 | §4:186–190 |
| recovery-hold | recovery-held +900, client-held +900, grace +900 | Paused 0/3200 (Recovery + ClientDisconnect), Paused 0/3200 (ClientDisconnect), Grace 0/3100 | §4:186–190,200 |
| confirmation | waiting +900, waiting +900, credited +900 | Awaiting confirmation 0/4000 twice, Running 1600/4000 | §4:175,190 |
| grace-to-main | grace +1250, credited +900 | Grace 0/2750, Running 1600/4000 | §4:174,190 |
| finish-and-reopen | hard-end +900, finished +900, reopened +900 | Paused 8000/4000, Finished 0/1750, Running 5100/1750 | §4:170,177–178,190 |
| resample-running | running +3500, corrected-running +900 | Running 4500/4000, Running 5100/4000 (fresh anchor, new sampled Main 6000) | §4:190 |
| repeated-refresh | running +900, refresh after another 600, refresh without advancing, refresh after another 7000 | Running 7100/4000, Running 6500/4000 twice, Running 0/4000 with the same snapshot | §4:190 |

### Command examples

`commands.json` describes the fake's previews and result outcomes. The request
inputs and the expected copies of the scripted replies are literal test
examples. The same envelope carries an opaque operation ID and expected
revision to the fake for both steps. IDs use the `demo/` prefix, with
case and spacing significant. Revisions 7 and 19 are synthetic. A new preview
replaces the old one. A result is solicited explicitly for the shown preview.
The returned result is feedback, with no client-side clock or accounting effect.

| `previews` row | Input | Expected exact scripted preview | Source |
| --- | --- | --- | --- |
| start | Start | Ready → Active, Main 8000 | #1178, §4:168–171,184 |
| pause | Manual pause | Active, Main 6750, add Manual alongside Scheduled | #1178, §4:186–190 |
| resume | Manual resume | Active, Main 6750, Scheduled retained | #1178, §4:186–190 |
| confirm | Finish confirmation | Active → Finished, Main 0, clear confirmation wait | #1178, §4:168,175 |
| reopen-retain | Main 6000, Retain, no correction, Keep deferred | Finished → Active, Grace 1750, debt 1200, pending deferred | §4:177–178 |
| reopen-reset | Main 9000, Reset, correction −200, Resume | Finished → Active, Grace 4000, debt 1000, group resumed | §4:177–178 |
| reopen-skip | Main 5000, Retain, correction +100, Skip, disable passed deadline | Finished → Active, Grace 1750, debt 1300, group skipped, deadline explicitly disabled | §4:177–178 |
| recovery-count | Count elapsed, no correction | Gap 3000, Main alternatives 5000/8000, proposed 5000, Scheduled remains | §4:162,198–200 |
| recovery-freeze | Freeze, no correction | Same alternatives, proposed 8000, Scheduled remains | §4:162,198–200 |
| recovery-correct | Freeze, correction −500 | Same alternatives, proposed 7500, Scheduled remains | §4:200 |
| refund-stop | Stop at zero | Main 0 and Finished, debt 0 | §4:202–212 |
| refund-debt | Carry time debt | Main 0, debt 650, Grace 4000 | §4:202–212 |
| refund-review | Require review | Main 700, held adjustment | §4:202–212 |
| editorial-time | Signed time +1500 | Proposed Main 9500, revision 19 carried | §4:160 |
| editorial-deadline | Enable deadline at sampled observation | Active → Finished; exact deadline scripted | §4:170–171 |
| editorial-clear | Disable deadline and cap | Both explicitly disabled in preview, Main 8000 | §4:158,170–171 |
| editorial-choices | Proposed cap 5000 below Main 8000, choice pending | Explicit Keep/Reduce/Abort warning and all outcomes | §4:159 |
| editorial-keep | Cap 5000, Keep | Proposed Main 8000, cap 5000, future additions limited | §4:159 |
| editorial-reduce | Cap 5000, Reduce | Proposed Main 5000, cap 5000, audited reduction | §4:159 |
| editorial-abort | Cap 5000, Abort | Main 8000, cap unchanged at 10000 | §4:159 |
| editorial-time-capped | Signed time +3500 | Current Main 8000, cap 10000. Proposed Main 10000. The server limits the addition to 2000 under the current cap | §4:158–159 |
| editorial-reduce-after-countdown | Cap 5000, Reduce after a warning at Main 8000 | By the server's fresh observation Main is already 4000. The cap becomes 5000 and Main stays 4000. A cap reduction cannot increase Main | §4:159,190 |
| reopen-deadline-blocked | Main 5000, Retain, correction +100, Keep deferred, retain deadline | Finished with Main 0, Grace 1750 and debt 1200 preserved. At the server's observation the deadline has passed, so reopening and its accompanying correction have no proposed effect | §4:170,177–178 |
| recovery-count-capped | Count elapsed, correction +3000 | 3000 gap, 1500 under scheduled pause, so Count elapsed yields 6500 and Freeze yields 8000. The server limits the correction to 2000 at cap 8500, with Scheduled still held | §4:158–160,198–200 |
| editorial-time-unreported-cap | Signed time +3500 | Current Main 8000. The server applies only 2000, so proposed Main is 10000 | §4:158–159,190 |
| editorial-reduce-fresh-observation | Cap 5000, Reduce | Displayed current Main 8000. At the server's fresh observation Main is already 4000, so the proposed cap is 5000 and Main stays 4000 | §4:159,190 |
| reopen-server-deadline | Main 5000, Retain, correction +100, Keep deferred, retain deadline | Finished, Main 0, Grace 1750 and debt 1200 all preserved. The passed deadline prevents reopening and its accompanying correction | §4:170,177–178,190 |
| recovery-count-unreported-debt | Count elapsed, correction +3000 | Gap 3000 with 1500 under Scheduled, giving alternatives 6500/8000. The server repays 1200 of debt first, so Main becomes 8300 with Scheduled held | §4:190,198–200,209 |
| recovery-freeze-unreported-debt | Freeze, correction +3000 | Same server alternatives and debt repayment. Main becomes 9800 with Scheduled held | §4:190,198–200,209 |

The last five rows use server-only facts for the particular preview. Each
reply exposes a snapshot (§4:190), with the following inputs to the server's
decision absent from the command and the snapshot received by the client.

| Row | Server-only fact and why the client lacks it |
| --- | --- |
| editorial-time-unreported-cap | The configured cap is 10000 (§4:158–159). The request edits time only and neither returned snapshot supplies the cap. |
| editorial-reduce-fresh-observation | The server observed Main at 4000 before evaluating Reduce (§4:159,190). The client has the earlier Main 8000 snapshot and no timing evidence for that fresh observation. |
| reopen-server-deadline | The server has an enabled deadline at or before its authoritative observation (§4:170,177,190). The request retains the deadline and neither returned snapshot gives its value or the observation instant. |
| recovery-count-unreported-debt, recovery-freeze-unreported-debt | The server has 1200 outstanding debt from reversal, repaid before adding time (§4:198–200,209). The request supplies only the choice and correction. The reply gives the alternatives before correction and no debt balance. |

Reopening previews also show the existing review hold and performed group.
The refund-stop example observes Immediate mode, so reaching zero finishes
without consuming the separate grace budget (§4:168,208).
Grace, pending-group and correction inputs are independent fields carried
verbatim. There is no client-side cross-product of outcomes. Every family uses
the same envelope and fake dispatch with explicit submission.

In each cap warning, `limitsFutureAdditions` means this attempt installs a lower
cap governing future additions. Abort keeps the old cap's existing limit and
sets this per-attempt flag false. `auditedReduction` means taking this choice
would record an immediate audited reduction of Main (§4:159).

| `feedback` row | Fake response after a shown preview | Expected result and calls | Source |
| --- | --- | --- | --- |
| current | Current | Exact response, one preview and one result with the same envelope | #1178 acceptance 2 |
| stale | Stale | Exact stale feedback, one preview and one result, no replay | #1178 acceptance 2–3 |
| rejected | Rejected (scripted 403) | Exact failure feedback, one preview and one result, no replay | #1178 cut rule |
| latest-preview | Stale for the second of two previews | Two preview calls, one result with the second ID/revision only, exact stale feedback | #1178 acceptance 2–3 |
| feedbackReplaced | Current for Start, then show a Manual pause preview | Old result visible after Start feedback, empty when Pause appears. Two preview calls and only the Start result call | #1178 acceptance 3 and preview replacement |
