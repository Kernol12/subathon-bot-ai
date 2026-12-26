# HTTP API — setup rules v1, revision 3

[#1729](https://github.com/Kernol12/subathon-bot-ai/issues/1729), specification v0.45 §§6
and 16, decisions board.315, board.320, board.339 and board.340. Identity
`subathon.http-api.setup-rules.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json). Revision 1 (#1729) has the
read, revision 2 ([#1730](https://github.com/Kernol12/subathon-bot-ai/issues/1730)) adds the
dry run of §5, revision 3 ([#1750](https://github.com/Kernol12/subathon-bot-ai/issues/1750))
says what an exclusion names.

## 1. Route and access

| Route | Result |
| --- | --- |
| GET `/api/v1/setup/rules` | The rules in force |
| POST `/api/v1/setup/rules/try` | What each rule does with a number of Bits (§5) |

Import [HTTP API v1](http-api-v1.md) §§1–6. Append `api.setup-rules.v1` last in registry
order and advertise it only with the verified edge. Headers and listener limits are those of
[overlay links](http-api-overlay-links-v1.md) §1.

Access is that of [setup time](http-api-setup-time-v1.md) §1: DesktopAccountSession or
BrowserAccountSession, only the current enrolled owner, no permission key and no fresh
authentication. The request is one writer unit. It checks the pinned policy, the current
session and the owner, then the saved sections, and writes nothing. No log line holds a name
or a reference.

The read takes no time sample. It answers before and after the Start, while the clock stands
and while a recovery review is pending.

## 2. Rules

The 200 [SetupRules](../../schemas/http/api-v1/examples/setup-rules.json) is closed and every
member is required.

| Member | Value |
| --- | --- |
| `configuration_ref` | The version of the settings in force, OpaqueBytes. A client only compares it |
| `maximum_chain_depth`, `maximum_generated_events` | "1" to "4294967295" |
| `definitions` | The rules in the order of the server file, also those that are off. An empty list is valid |

These are the rules that the server uses: before the Start those of the next Start, after it
those that the event began with. They come only from the server file. A save of the
[time settings](http-api-setup-time-v1.md) is visible from its commit on, without a restart,
and changes no rule. `configuration_ref` stands for the exact text of the settings in force,
not only for their values. The first save can change it even with unchanged values, because
the server writes them in its own format. Saving the same values again keeps it.

Every rule has the members, the order and the spellings of the
[server file](../../server/include/subathon/server/server_file_configuration.hpp), section
RULES, with these differences. The types are those of [common wire](wire-primitives-v1.md) §1.

| In the file | In the reply |
| --- | --- |
| Every integer: `priority`, the `value` of `count` and `integer`, a node index in `all`, `any` and `not` | Canonical decimal string |
| Every member whose name ends in `_ref` or `_refs` and holds an identifier | OpaqueBytes: the exact bytes as lowercase hex |
| `fixed` and `amount` | DecimalSource: the unchanged spelling of the file |
| Every other string | Text, unchanged. The field names `connection_ref` and the like in a `text` node and the ids of an `actor` node stay Text |

A member that may be null in the file is null here. The nodes of a condition count from 0 and
node 0 is the root, so no index is "0". An empty condition always holds. Every action has a
`delta`, because the server file refuses every other kind. The read returns
`excluded_rule_refs` as the file has them. The server file refuses an exclusion that does not
name a lower-ranked rule, so each of them names a rule in `definitions`. That the nodes form one
tree is an obligation of the server that the schema does not express.

## 3. Failures

| Condition | Reply |
| --- | --- |
| Steps 2 and 3 of [setup time](http-api-setup-time-v1.md) §4, also a damaged or unknown saved section and a newest saved timer other than the one in force | As there |
| The body would be larger than 65,536 bytes ([reference HTTP](reference-http-v1.md)). A valid server file can reach that | 503 `unavailable`, never a shortened list |
| The server cannot take the request, or the outcome of the unit is unknown | As there |

## 4. Examples

| ID | Given | Result |
| --- | --- | --- |
| Y01 | The sample server file | The package example |
| Y02 | Every trigger kind, node kind, field and operator that the file accepts | Each spelling and the order of the file |
| Y03 | Integers at the ends of their range, decimals of different spelling | Every digit and spelling |
| Y04 | A name with a quote, a backslash, a line break and U+0001, a rule that is off, a group and an exclusion | Valid JSON with the same characters |
| Y05 | No rules | `definitions` is an empty list |
| Y06 | A body of exactly 65,536 bytes, and one byte more | 200 whole, 503 |
| Y07 | A save of the time settings, the same save again, then a changed rule in the file before the Start and a restart | The rules of the file each time. `configuration_ref` changes with the first save and with the changed rule; the repeated save keeps it |
| Y08 | The Start, then a pause | The same reply as before |
| Y09 | No session, another account, an old sign-in of the owner, after logout | 401, 403, 200, 401 |
| Y10 | A saved section with an unknown name, a damaged newest timer, a sound timer other than the one in force | 503 each |
| Y11 | Repeated reads before and after the Start | The store stays byte for byte |
| Y12 | Private names in the server file | In the reply, not in the log |
| Y13 | Negotiation with and without the edge, and a pending review | Last or absent, and 200 |
| Y14 | A full queue, then a lost acknowledgement | 503 at once, then no reply |

## 5. Dry run

The owner tries a number of Bits and sees what each rule does. The run is that of the
[setup trial](http-api-setup-trial-v1.md) §2, with the settings in force and the initial time of
the timer, never the running timer. It answers when the read answers. Access and the writer unit
are those of §1, and the simulation runs after the unit. Nothing is stored or sent. The command
rule of [HTTP API v1](http-api-v1.md) §5 does not apply, and a repeated request is a new run.

The body is the closed [SetupTrialRequest](../../schemas/http/api-v1/examples/setup-trial-request.json).
The 200 [SetupRulesTry](../../schemas/http/api-v1/examples/setup-rules-try.json) is closed and
every member is required. Every reference is OpaqueBytes and every number a canonical decimal
string.

| Member | Value |
| --- | --- |
| `simulated`, `bits` | Always true, and the exact request value |
| `configuration_ref` | The version of the settings that the run used, the same value as in the read |
| `reason` | null, or `limit_reached`, `missing_fact` or `unsupported_rule` in the cases and the order of the [setup trial](http-api-setup-trial-v1.md) §3 |
| `totals` | null if there is a reason. Otherwise `matched_rules`, `main_delta_ms`, `main_after_ms`, `score_delta_micro_points` and `limited`, equal to the setup trial |
| `rules` | null if the simulator made no selection. Otherwise one entry for each rule in the order of the server file |
| `priority_ties` | Lists of `rule_ref`: enabled rules of one group with the same priority, in the order of the file, so the first one ranks highest. They do not depend on the Bits. Empty if `rules` is null |
| `not_covered` | As in the setup trial, also with a reason |

| Member of a rule | Value |
| --- | --- |
| `rule_ref` | As in the read |
| `decision` | `selected`, `disabled`, `condition_no_match`, `condition_unknown`, `excluded` or `exclusive_group` |
| `blocked_by` | For `excluded` and `exclusive_group` the `rule_ref` of the highest-ranked selected rule that blocks this one, otherwise null. The decision says how that rule blocks this one. If it does so in both ways, the decision is `excluded`. |
| `actions` | Empty if there is a reason or the rule is not selected. Otherwise every action in the order of the file: `action_ref`, `unit`, `requested`, `applied` and `limited` |

`requested` and `applied` are Signed64 in `unit`, both after rounding. `limited` is true if the
maximum of the timer cut this action. Rules run by rank, not in the order of the file, so a later
rule can use up the room that an earlier one asks for.

This is the shape of the simulation that the rule editor shows (specification §6), for what the
server can run today. Modifiers, messages, animations and generated events cannot occur, because
the server file refuses them.

A request is refused in this order. The setup trial does not have the refusal for a damaged saved
section.

| Condition | Reply |
| --- | --- |
| The body, before the credentials: no valid JSON text, or a wrong, missing or extra member | 400 `invalid_encoding`, `invalid_json` or `invalid_primitive` |
| The body, before the credentials: a string over the scan bounds | 413 `resource_limit` |
| The conditions of §3 | As there |

| ID | Given | Result |
| --- | --- | --- |
| Z01 | The sample server file and 100 Bits | The package example |
| Z02 | 99 Bits | `condition_no_match`, no action, totals of 0 |
| Z03 | Large and fractional points, time of −0.4 ms, a timer name with spaces | Every digit, half-to-even, "0" |
| Z04 | A maximum that cuts one action, the lower-ranked rule or two actions | What each asked for and got |
| Z05 | An unknown fact, also under `not`, and a rule that is off | `missing_fact` without a number, `disabled` |
| Z06 | Exclusion, a group, both, and equal priorities | The decision, the blocking rule and the tie |
| Z07 | Negative time, a run over its memory limit, a number over the range | The reason and no number. `rules` is null only without a selection |
| Z08 | Every file of Z02 to Z07 | The totals or the reason of the setup trial |
| Z09 | A body of exactly 65,536 bytes, and one byte more | 200 whole, 503 |
| Z10, Z11 | Runs before and after the Start, a past hard end | Settings, store and running timer stay the same |
| Z12 | A pause during the event, a restart before it | The full initial time each time |
| Z13 | A save of the time settings between two runs | Read and run name the same version, and the new maximum counts |
| Z14 | No session, another account, an Origin, an old sign-in, after logout | 401, 403, 403, 200, 401 |
| Z15 | Wrong bodies, with and without credentials | 400 or 413 |
| Z16 | A saved section with an unknown name, a damaged newest timer, a sound timer other than the one in force | 503 each |
| Z17 | A pending review | 200 |
| Z18 | A full queue, a lost acknowledgement | 503 at once, no reply |
| Z19 | Private names in the server file | Not in the log, in the reply only as OpaqueBytes |
