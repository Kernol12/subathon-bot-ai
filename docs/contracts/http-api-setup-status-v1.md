# HTTP API — setup status v1, revision 4

[API-007](https://github.com/Kernol12/subathon-bot-ai/issues/290), decisions
290.2–290.4, specification v0.45 §16 SETUP-01. Identity
`subathon.http-api.setup-status.v1` in the [api.v1 package](../../schemas/http/api-v1/manifest.json).

## 1. Route, security and capability

GET `/api/v1/setup/status` imports [HTTP API v1](http-api-v1.md) §§1–6 including
the envelope, limits, correlation, failure priority and §4.1 account access.
Use DesktopAccountSession or BrowserAccountSession without fresh authentication.
Only the current enrolled owner can read the status. There is no permission key
for this read. The server advertises `api.setup-status.v1` only with the
verified edge and while the family is enabled.

The [reference GET](reference-http-v1.md) rules prohibit a body, Content-Type,
query, conditional headers and Range. The shipped listener lacks correlation
echo and Accept evaluation (#1455). An unmatched path or method gets its fixed
400 and close outside the envelope (#1339). The browser path has the same
limitations as the protected milestone GET.

## 2. Response body

[SetupStatus](../../schemas/http/api-v1/api.json) and its nested objects are
closed. Every member is required. Arrays have the order given here.

| Member | Value |
| --- | --- |
| `steps` | Twelve objects with `step` and `state` as below |
| `start_blockers` | All applicable codes in §3 order, each at most once |
| `reporting_currency` | Three uppercase ASCII letters from the validated server file |
| `timer_initial_ms` | Initial Main, positive [Signed64](wire-primitives-v1.md) string |
| `timer_maximum_ms` | Main limit in the same form, at least the initial value, or null for no limit |
| `rule_count`, `milestone_count` | Counts of definitions and targets as unsigned decimal strings without leading zeroes |
| `providers` | Two objects with `provider` (`twitch` then `streamelements`), `configured` (boolean), `linked` (boolean or null) |

Configured means that a Twitch callback address is in use, from the file or made by a
checked deployment (#1844), or that the effective configuration has a
StreamElements Account ID. Read `linked` from the same snapshot as
[provider status](http-api-provider-status-v1.md) §2. Without a reader it is null.
The `services` step depends only on configuration, regardless of the link.
No rate provider, URL, identifier, private name, credential,
hard end or observation time appears in the reply or request logs.

| Step in order | State |
| --- | --- |
| `owner`, `public_url` | `done` |
| `language`, `timezone` | `not_available` |
| `reporting_currency` | `done` |
| `services` | `open` if neither configured, otherwise `not_available` |
| `timer` | `done` |
| `rules`, `milestones` | Each `done` for a positive count, otherwise `open` |
| `scene`, `simulation` | `not_available` |
| `start` | `done` when an application head exists, otherwise `open` |

## 3. Order and committed observation

After transport and access, check the pinned policy. In one forwarded writer
unit resolve the current session again, load the combined permission graph and
compare the account with its owner. Only for the owner, read the same application
head as [Start](http-api-timer-lifecycle-v1.md). Only without a head, check
`timer.start` on the configured timer. This unit writes nothing.

On Qt check the work outcome, policy pin, access and capability before observing
the program. Running and `not_started` permit the read. Use the validated file
loaded for this lifetime, with each [saved section](sqlite-setup-sections-v1.md) in place of its value there.
A restart before Start picks up changed settings; a saved section applies from its commit on, without a restart.
With a head, return no blockers. Otherwise report, in order,

1. `hard_end_reached` if a configured hard end is at or before one fresh UTC
   sample from Start's sampler. Take no sample without a configured hard end.
2. `start_not_permitted` if the permission check returned denied.

The status is an observation. A deadline can pass before the command arrives.
Start decides. The read never issues a Start observation, changes the journal,
saves progress or contacts providers.

## 4. Failure mapping

| Observation | Result |
| --- | --- |
| Routing, representation or transport refusal | HTTP API v1 §4 with §1 listener limits |
| Absent or invalid session, including revoked | 401 `not_authorized` with `WWW-Authenticate: Bearer realm="subathon"` |
| Origin or CSRF refusal, or another account | 403 `not_authorized` |
| Changed policy, session source failure, unreadable graph (including before provisioning), head read failure or other timer permission refusal | 503 `unavailable` |
| Capability disabled, other program state, required sample absent or output unavailable | 503 `unavailable` |
| Complete observation | 200 SetupStatus |

An unknown commit outcome withholds publication; the connection closes at once. No
partial status is served.

## 5. Examples

| ID | Input or condition | Required result |
| --- | --- | --- |
| P01 | Empty configuration lists, neither provider, no head | Services, rules, milestones and start open, other eight as in §2 |
| P02 | Either or both configured without a reader | Exact flags, links null, services unavailable |
| P03 | One rule, one milestone or a head separately | Only the corresponding step changes to done |
| P04 | Absent or present limit | Null or exact decimal string |
| P05 | Hard end relative to now +1, 0, −1 ms or absent | Deadline blocker only at 0 and −1 |
| P06 | Head with elapsed deadline or denied Start | Start done, empty list |
| P07 | Deadline reached and denied Start | Both codes in §3 order |
| P08 | Graph unavailable, same account, different account | Unavailable, permit, deny |
| P09 | Running, not started, each other program state | 200, 200, otherwise 503 |
| P10 | No sample before Start | 503 with hard end, otherwise no blocker |
| H01 | No credential | 401 and challenge |
| H02 | Owner then revocation | 200 then 401 |
| H03 | Second enrolled account | 403 without status |
| H04 | Owner before Start, shipped sample | 200 [before](../../schemas/http/api-v1/examples/setup-status-before.json) |
| H05 | Same after Start | 200 [after](../../schemas/http/api-v1/examples/setup-status-after.json) |
| H06 | Restart before Start with changed file | New counts, provider and limit |
| H07 | Review pending | 503 without status |
| H08 | Read then Start at deadline −1, 0, +1 ms | Clear and started, then blocked and deadline_reached in both remaining cases |
| H09 | Owner loses timer.start | Permission blocker, Start returns 403 |
| H10 | Repeated reads before and after Start | Unchanged store and timer, intervening Start works |
| H11 | Private markers in file and request | None in response or request logs |
| H12 | Negotiation with and without edge | Seven entries in registry order or none |

Shared GET refusals are covered by `api-1331-host`. Schema examples establish
shape only. Trial runs (#1527), stored drafts (#1528) and installation settings
(#990) remain separate.
