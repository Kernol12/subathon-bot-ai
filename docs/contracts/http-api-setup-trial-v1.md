# HTTP API — setup trial v1, revision 2

[API-042](https://github.com/Kernol12/subathon-bot-ai/issues/1527), specification
v0.45 §16 SETUP-01, decisions 290.2, 290.3 and 1527.1–2.
Identity `subathon.http-api.setup-trial.v1` in the [api.v1 package](../../schemas/http/api-v1/manifest.json).

## 1. Request and access

POST `/api/v1/setup/trial` uses [HTTP API v1](http-api-v1.md) §§1–6 and the
protected POST envelope. Append `api.setup-trial.v1` last in registry order.
Advertise it only with the verified edge and the family enabled. As for
[setup status](http-api-setup-status-v1.md), the shipped listener has limits
on browser access, correlation echo, Accept and routing (#1455, #1339).

[SetupTrialRequest](../../schemas/http/api-v1/examples/setup-trial-request.json)
has exactly one member, `bits`, an unsigned decimal string from "1" through
"1000000" with no leading zeroes. This POST computes a read-only projection.
The command rule in §5 does not apply. There is no `operation_id`, revision
or receipt. Repeating the request starts a new trial.

Use DesktopAccountSession or BrowserAccountSession. Check transport, session
and pinned policy. In one forwarded writer unit, resolve the current session
again, load the combined permission graph and compare the session account with
the enrolled owner. The unit writes nothing. No permission key or fresh
authentication is required. On Qt, confirm the work outcome, access, pinned
policy and capability before running the bounded simulation. It is available
before Start, during the run and while a review is pending.

Apply §4 refusal priority. Invalid request members give 400 `invalid_primitive`.
Absent, invalid or revoked sessions give 401 `not_authorized` with the Bearer
challenge. Origin or CSRF refusal and a different account give 403
`not_authorized`. A changed pin, unreadable graph, session source failure,
disabled capability or unavailable output gives 503 `unavailable`. An uncertain
outcome sends no reply and closes the connection at once. Never disclose
credentials, names, references or URLs in a reply or request log.

## 2. Disposable state

Use all rules from the validated server file for this process, with each
[saved section](sqlite-setup-sections-v1.md) in place of its value there from the commit
of that save on. In the copy,
map each milliseconds target equal byte for byte to `timer_ref` to `Main`.
Refuse any other milliseconds target. Keep micro-points on the file's own
track. Validate the copied rules again. Clear `hard_end_utc_ms` only in the
copy because the trial has no clock.

Run one confirmed synthetic cheer with only `bits` and provider `twitch` as
facts. Supply no actor, name, time, account or pause fact. Main runs from
that timer's initial value with its configured cap and zero elapsed time.
Start with zero score and debt, no modifiers and no milestone progression.
Read no live timer or score. Discard the entire trial. Nothing reaches
accounts, ledger, receipts, jobs, providers, chat, Start or a later session.

## 3. Response

Both forms of 200 [SetupTrialResult](../../schemas/http/api-v1/api.json) are
closed. All listed members are required. Return the [numeric result](../../schemas/http/api-v1/examples/setup-trial-result.json)
only for a complete simulation with a published turn, no pass failure or
opening refusal, no unknown rule decision and every selected action accepted
without a stop.

| Member | Meaning |
| --- | --- |
| `simulated` | Always true |
| `bits` | Exact request value |
| `matched_rules` | Count selected after exclusions and exclusive groups, canonical unsigned decimal string |
| `main_delta_ms`, `main_after_ms` | Actual change after the cap and resulting Main, [Signed64](wire-primitives-v1.md) strings |
| `score_delta_micro_points` | Actual score change, Signed64 string |
| `limited` | True exactly when an accepted time effect has positive `cap_limited_ms` |
| `not_covered` | In order, `other_events`, `live_state` (including the hard end), `permissions`, `milestones`, `providers` |

Otherwise send only `simulated: true`, `disposition: "not_simulated"` and
`reason` with the first applicable code below. Never include partial numbers.

1. `limit_reached` for resource hold, chain limit or numeric hold.
2. `missing_fact` for any enabled rule skipped as `condition_unknown`, even under negation.
3. `unsupported_rule` for a refused or stopped action or any other simulation refusal.

For example, the shipped file at 100 bits selects one rule and adds 60000 ms
to 3600000 ms. At 99 bits it selects none. A cap of 3610000 ms cuts the
addition to 10000 ms. A rounded negative time action credits nothing live
and suppresses all trial numbers, even after an accepted action. A fixed
−0.4 ms rounds to zero and succeeds.

What each rule and action does stands in [setup rules](http-api-setup-rules-v1.md) §5.
