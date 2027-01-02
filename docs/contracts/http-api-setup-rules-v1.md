# HTTP API — setup rules v1, revision 8

[#1729](https://github.com/Kernol12/subathon-bot-ai/issues/1729), specification v0.45 §§6 and 16, decisions board.315, board.320, board.339 and board.340. Identity `subathon.http-api.setup-rules.v1` in the [api.v1 package](../../schemas/http/api-v1/manifest.json). Revision 1 (#1729) has the read, revision 2 ([#1730](https://github.com/Kernol12/subathon-bot-ai/issues/1730)) adds the dry run of §5, revision 3 ([#1750](https://github.com/Kernol12/subathon-bot-ai/issues/1750)) says what an exclusion names, revision 4 ([#1760](https://github.com/Kernol12/subathon-bot-ai/issues/1760), decision board.352) adds the trial of one change in §6, revision 5 ([#1774](https://github.com/Kernol12/subathon-bot-ai/issues/1774), decision 1761.1) uses saved rules, revision 6 ([#1761](https://github.com/Kernol12/subathon-bot-ai/issues/1761), decision 1761.2) saves one change (§7), revision 7 ([#1837](https://github.com/Kernol12/subathon-bot-ai/issues/1837), decisions 1764.10 and 1764.16) lets a request leave out the target of an action (§6.1), revision 8 ([#1944](https://github.com/Kernol12/subathon-bot-ai/issues/1944), decisions 1944.1 and 1944.6) tries and saves changes while the event runs (§§6–7).

## 1. Route and access

| Route | Result |
| --- | --- |
| GET `/api/v1/setup/rules` | The rules in force |
| POST `/api/v1/setup/rules/try` | What each rule does with a number of Bits (§5) |
| POST `/api/v1/setup/rules/draft` | The same after one change that is not saved, or why it cannot be saved (§6) |
| POST `/api/v1/setup/rules/save` | Saves one change, or says why it cannot (§7) |

Import [HTTP API v1](http-api-v1.md) §§1–6. `api.setup-rules.v1` stands before `api.milestone-details.v1` in registry order and is advertised only with the verified edge. Append `api.live-rules.v1` last, after `api.review-previews.v1`. Ordinary service with the verified edge offers it together with `api.setup-rules.v1`. It adds `scope` (§6.1), and a client that sends `scope` requires both names. Headers and listener limits are those of [overlay links](http-api-overlay-links-v1.md) §1.

Access is that of [setup time](http-api-setup-time-v1.md) §1: DesktopAccountSession or BrowserAccountSession, only the current enrolled owner, no permission key and no fresh authentication. The request is one writer unit. It checks the pinned policy, the current session and the owner, then the saved sections. Only a save may write. No log line holds a name or a reference.

The read and the dry run take no time sample. They answer before and after the Start, while the clock stands or cannot be used and while a recovery review is pending.

## 2. Rules

The 200 [SetupRules](../../schemas/http/api-v1/examples/setup-rules.json) is closed and every member is required.

| Member | Value |
| --- | --- |
| `configuration_ref` | The version of the settings whose rules are in force, OpaqueBytes. A client only compares it |
| `maximum_chain_depth`, `maximum_generated_events` | "1" to "4294967295" |
| `definitions` | The rules in the order of the server file, also those that are off. An empty list is valid |

The read and the dry run show the rules in force. Before the Start these are the rules of the next Start. After it they are the rules of the latest save during the event, or those of the Start until the first such save. Each [saved section](sqlite-setup-sections-v1.md#3-effective-configuration) replaces that whole value in the validated file from its commit on. A save of the [time settings](http-api-setup-time-v1.md) needs no restart and changes no rule. A save of the rules (§7) needs none either and changes no time setting. `configuration_ref` stands for the exact text of the settings in force, not only for their values. The first save can change it even with unchanged values, because the server writes them in its own format. Saving the same time values again keeps it. A replaced rule changes it each time, because the rule gets a new version (§6.2).

Every rule has the members, the order and the spellings of the [server file](../../server/include/subathon/server/server_file_configuration.hpp), section RULES, with these differences. The types are those of [common wire](wire-primitives-v1.md) §1.

| In the file | In the reply |
| --- | --- |
| Every integer: `priority`, the `value` of `count` and `integer`, a node index in `all`, `any` and `not` | Canonical decimal string |
| Every member whose name ends in `_ref` or `_refs` and holds an identifier | OpaqueBytes: the exact bytes as lowercase hex |
| `fixed` and `amount` | DecimalSource: the unchanged spelling of the file |
| Every other string | Text, unchanged. The field names `connection_ref` and the like in a `text` node and the ids of an `actor` node stay Text |

A member that may be null in the file is null here. The nodes of a condition count from 0 and node 0 is the root, so no index is "0". An empty condition always holds. Every action has a `delta`, because the server file refuses every other kind. The read returns `excluded_rule_refs` as the file has them. The server file refuses an exclusion that does not name a lower-ranked rule, so each of them names a rule in `definitions`. That the nodes form one tree is an obligation of the server that the schema does not express.

## 3. Failures

| Condition | Reply |
| --- | --- |
| Steps 2 and 3 of [setup time](http-api-setup-time-v1.md) §4, also a damaged or unknown saved section and a newest saved section other than the one in force. The newest rules of a [running event](sqlite-setup-sections-v1.md#5-rules-of-a-running-event-1944) and their retained values count too, and nothing falls back to the rules of the Start | As there |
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
| Y08 | The Start, then a pause, without a save during the event | The same reply as before |
| Y09 | No session, another account, an old sign-in of the owner, after logout | 401, 403, 200, 401 |
| Y10 | Saved sections with unknown names, damaged rules, a damaged newest timer, a sound timer other than the one in force | 503 each |
| Y11 | Repeated reads before and after the Start | The store stays byte for byte |
| Y12 | Private names in the server file | In the reply, not in the log |
| Y13 | Negotiation with and without the edge, and a pending review | `api.setup-rules.v1` and `api.live-rules.v1` in registry order or neither, and 200 |
| Y14 | A full queue, then a lost acknowledgement | 503 at once, then no reply |

## 5. Dry run

The owner tries a number of Bits and sees what each rule does. The run is that of the [setup trial](http-api-setup-trial-v1.md) §2, with the rules in force and the initial time of the timer, never the running timer. It answers when the read answers. Access and the writer unit are those of §1, and the simulation runs after the unit. Nothing is stored or sent. The command rule of [HTTP API v1](http-api-v1.md) §5 does not apply, and a repeated request is a new run.

The body is the closed [SetupTrialRequest](../../schemas/http/api-v1/examples/setup-trial-request.json). The 200 [SetupRulesTry](../../schemas/http/api-v1/examples/setup-rules-try.json) is closed and every member is required. Every reference is OpaqueBytes and every number a canonical decimal string.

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

`requested` and `applied` are Signed64 in `unit`, both after rounding. `limited` is true if the maximum of the timer cut this action. Rules run by rank, not in the order of the file, so a later rule can use up the room that an earlier one asks for.

This is the shape of the simulation that the rule editor shows (specification §6), for what the server can run today. Modifiers, messages, animations and generated events cannot occur, because the server file refuses them.

A request is refused in this order. The setup trial does not have the refusal for a damaged saved section.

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
| Z16 | Saved sections with unknown names, damaged rules, a damaged newest timer, a sound timer other than the one in force | 503 each |
| Z17 | A pending review | 200 |
| Z18 | A full queue, a lost acknowledgement | 503 at once, no reply |
| Z19 | Private names in the server file | Not in the log, in the reply only as OpaqueBytes |

## 6. Try one change

The owner tries one change of the rules, before the first Start or with `"scope":"live"` while the event runs. The server builds the complete changed list, checks it like the server file and runs §5 with it. Nothing is saved, reserved or granted. Access and the writer unit are those of §1, without fresh authentication. There is no `operation_id`, and a repeated request is a new check. No log line holds a body, a name, a reference, a proposed value or the session token.

### 6.1 Request

The body is the closed [SetupRuleDraftRequest](../../schemas/http/api-v1/examples/setup-rules-draft.json). Every value is a string and every form needs the first four members. Only `scope` is optional in every form.

| Member | Value |
| --- | --- |
| `bits` | As in §5 |
| `configuration_ref` | The value of the read (§2) that the client saw, 1 to 256 bytes as lowercase hex |
| `kind` | `new`, `replace`, `remove` or `move` |
| `index` | Canonical "0" to "4096". With N rules, `new` inserts before `index` 0 to N, where N appends. The others name one of 0 to N−1 |
| `to` | Only with `move`, the same form. The rule is removed first and then stands at `to`, 0 to N−1 and not `index` |
| `definition` | Only with `new` and `replace`: the rule as JSON text. `replace` keeps the `rule_ref` |
| `scope` | Only `live`: the change is for the running event. Without it the change is for the time before the first Start |

`definition` holds one strict JSON object, a [rule of §2](../../schemas/http/api-v1/api.json) (SetupRuleDraftDefinition) without `version_ref`, neither at the rule nor at an action. Integers are strings, references are lowercase hex of UTF-8 text, and texts and decimals stay as they are. Nothing is filled in, normalised or rounded, with one exception: `new` and `replace`, here and in §7.1, may leave out the `target_ref` of a `delta`. The server then takes the only target that its `unit` can have: the `timer_ref` of the settings in force for `milliseconds`, their `track_ref` for `micro_points`. A `target_ref` that is there, also null, is checked as it is, and without a known `unit` nothing is filled in.

The whole request keeps the 4096 bytes of [reference HTTP](reference-http-v1.md) §4: method, target, 12, all header fields and the body. Within them only `definition` has a bound of 4096 for the quoted and for the decoded string. The other scan bounds stay.

### 6.2 The changed list

Both generation limits stay. The server gives the versions. An inserted, replaced or moved rule gets `setup/V/K`: V is the next revision of the saved rules, so 1 while none are saved, and K is the first number from 0 for which no rule and no action of the current list has that version. Every action of an inserted or replaced rule gets the same version. A moved rule keeps those of its actions, and every other rule stays as it is. During the event V goes on from the revision of the Start. The versions are provisional, and no trial reserves a revision.

The changed settings are the bytes in force with a new value of the top-level key `rules`: compact JSON with the members in the order of the file and of `definition`. The new `version_ref` stands last in its object, or in its old place after a move. A `target_ref` that the server fills in stands immediately before `fixed`, or last without one. In a string `"` and `\` have a backslash, bytes below 0x20 are lowercase `\u00xx` and everything else is UTF-8. Their version follows from these bytes as for a [server file](../../server/include/subathon/server/server_file_configuration.hpp).

### 6.3 Reply

The 200 [SetupRuleDraftResult](../../schemas/http/api-v1/examples/setup-rules-draft-result.json) is closed and every member is required.

| Member | Value if the change could be saved |
| --- | --- |
| `accepted` | true |
| `revision` | The revision of the saved rules that the change starts from. "0" while none are saved. During the event it goes on from the saved rules of the Start |
| `version_ref` | The provisional version of the rule, OpaqueBytes. Null for `remove` |
| `trial` | The reply of §5 for the changed settings, with their `configuration_ref` |

`trial` says what the rules select and add. A missing fact or a reached limit in it does not prevent saving. It promises nothing about a later contribution.

| Member | Value if it could not |
| --- | --- |
| `accepted` | false |
| `code` | `invalid_syntax`, `unknown_key`, `missing_key`, `invalid_value`, `unsupported_value`, `resource_limit`, `author_use` or `author_grant` |
| `place` | `index`, `to`, `definition`, `rules` or a path in the changed list, such as `rules.definitions[1].actions[0].delta`. Indices count from 0 |
| `detail` | For a wrong exclusion "no such rule" or "rules.definitions[K] does not rank lower", otherwise null |

No reply holds a name or a value of a refused definition.

### 6.4 Order

The first failure wins. These end without a result:

| Step | Condition | Reply |
| --- | --- | --- |
| 1 Body, before the credentials | As step 1 of [setup time](http-api-setup-time-v1.md) §4, for the members of §6.1. The text in `definition` is not read yet | 400 `invalid_encoding`, `invalid_json` or `invalid_primitive`, 413 `resource_limit` |
| 2 Access and facts | Steps 2 and 3 there | 401, 403, 503 |
| 3 State, without `scope` | A timer state is stored, or `configuration_ref` is not the one in force | 409 `conflict` |
| | The revision of the saved rules is at its maximum, for every `kind`. The read and the dry run still answer | 503 `unavailable` |
| 3 State, `live` | The order of §6.5 | 409, 503 |

Then the change is checked, and the first problem is the 200 with `accepted` false:

| Step | Condition | `code` at `place` |
| --- | --- | --- |
| 4 Position | `index`, then `to` outside its range | `invalid_value` at the member |
| 5 Text | No strict JSON text, a key twice in an object. No object. Nested deeper than the server file allows | `invalid_syntax`, `invalid_value`, `resource_limit` at `definition` |
| 6 Version | A `version_ref` at the rule, then at an action | `unknown_key` at that object |
| 7 Spelling | In the order of the text: an integer that is not a canonical string in its range, or a reference that is not lowercase hex of UTF-8 text | `invalid_value` at the member |
| 8 Identity | `new` with a `rule_ref` of the list, or `replace` with another one | `invalid_value` at the `rule_ref` |
| 9 List | The checks 2 and 5 to 9 of the server file for the changed settings, exclusions last, also of rules that are off. An unknown key gives its object. More than 262,144 bytes gives `resource_limit` at `rules` | As there |
| 10 Read | The read of the changed settings would exceed 65,536 bytes | `resource_limit` at `rules` |
| 11 Credit | Only for `new` and `replace`, also for a rule that is off: for each action in order, the owner may not use this exact credit, or may not delegate it | `author_use`, then `author_grant` at the `delta` |

Step 11 never looks at another rule. `move` and `remove` check no credit right. Unreadable rights, or a reply over 65,536 bytes, give 503 `unavailable`. A full queue and an unknown outcome are as in §3.

### 6.5 During the event

With `"scope":"live"` a trial and a save check the state in this order, always before the change itself. A trial thus never passes a state that the save then refuses.

| Condition | Reply |
| --- | --- |
| No event has started | 409 `conflict` |
| A recovery review waits, or the clock is unavailable | 503 `unavailable` |
| A saved section, the retained file of the Start, the stored timer or the newest rules of the event do not agree with what is in force | 503 `unavailable` |
| `configuration_ref`, or for a save `expected_revision`, is not the one in force | 409 `conflict` |
| A fresh time sample fails or does not fit the stored timer | 503 `unavailable` |
| The event is over at that time, also if nothing has stored that yet | 409 `conflict` |
| The revision is at its maximum, for every `kind`, or there is no current time | 503 `unavailable` |

So Main and Grace allow a change, also while paused. The first change of the event names the `configuration_ref` of the Start and the revision N of its saved rules. The same bytes can come back later, so a client compares both the reference and the revision.

A trial with `scope` also takes a time sample. If the clock fails there, it is unavailable from then on, as after any other request that reads the timer. Nothing is stored by it.

A trial from before the Start does not count after it. The client discards it at the Start, even if `configuration_ref` and `revision` are unchanged, reads the rules and tries the change again with `scope` before the owner saves it. The server asks for no proof of a trial and stores none, because the save checks everything again.

### 6.6 Examples

S is the sample server file. Rules answer every cheer unless stated otherwise.

| ID | Given | Result |
| --- | --- | --- |
| RD01 | S, `replace` with 1500 ms, 100 and 99 Bits | The package example, then `condition_no_match` and the same version |
| RD02 | S, a rule of 17 ms before and after `sub` | Both orders, 60017 ms |
| RD03 | S, `remove` | No rules, `version_ref` null |
| RD04 | a and b in one group, equal priority, b moved first | The tie b, a. Only b gets a version |
| RD05 | a excludes b: b removed, moved first, replaced with a higher priority | The exclusion and why |
| RD06 | S, a rule that is off excludes itself or an unknown rule. A rule before `sub` excludes it | The exclusion and why, then accepted |
| RD07 | A `rule_ref` twice, another one on `replace`, `index` and `to` out of range | `invalid_value` at each |
| RD08 | An unknown key, a missing name, another target, negative points, a `version_ref` | The code and place of each |
| RD09 | An unknown fact under `not`. Integers at their ends and a name that begins with U+FEFF | `missing_fact`, then every digit and byte in the version |
| RD10 | A saved timer with a maximum, the old and the new `configuration_ref` | 409, then the cut credit |
| RD11 | 4096 list entries and one rule more. More rule text than a configuration holds | `resource_limit` at `rules.definitions`, at `rules` |
| RD12 | A server file of the largest size, the same rule in S. A request of 4096 bytes and of 4097 | `resource_limit` at `rules`, accepted. 200, 431 |
| RD13 | No session, another account, an Origin, an old sign-in, after logout | 401, 403, 403, 200, 401 |
| RD14 | Wrong bodies with and without credentials, a key twice in `definition` | 400 or 413, `invalid_syntax` |
| RD15 | The right to use or to delegate a credit is missing | `author_use`, `author_grant`, also when off. `move` and `remove` are accepted |
| RD16 | Repeated trials, then without `scope` after the Start and while paused | Store, read and dry run unchanged, then 409 |
| RD17 | Private names and an unknown key, then a damaged saved timer | Nothing in the log, 503 |
| RD18 | A full queue, a lost acknowledgement | 503 at once, no reply |
| RA01 | S, `replace` with 1500 ms and no `target_ref`. The same with a wrong one, without `unit` and with an unknown `unit` | The rule of RD01, in the trial and in the save. Then the code and place of each |
| RA02 | S with the track `pool`, `replace` with 2.5 points and no `target_ref` | Points for `pool`, and the next read shows it |
| RA03 | The same file, a rule of 17 ms and 2.5 millionths of a point before `sub`, both without `target_ref` | 60017 ms, 2 millionths and both targets |
| RS01 | S with compact rules and the action version `setup/2/0`, the same rules saved as revision 1, `replace` | `revision` "1" and the version `setup/2/1`. The time settings keep revision "0" |
| RS02 | The same rules saved with the largest revision, then read, dry run, `remove` and `replace` | 200, 200, 503, 503 |

## 7. Save one change

The owner saves one change of §6, before the first Start or with `"scope":"live"` while the event runs. The server repeats the whole check, so the request needs no proof of a trial. It gives nobody a right. The command is one writer unit with the access of §1 and without fresh authentication. No log line holds a body, a name, a value, a reference, an id or the session token.

### 7.1 Request

The body is the closed [SetupRuleSaveRequest](../../schemas/http/api-v1/examples/setup-rules-save.json): the request of §6.1 without `bits`, with the same optional `scope` and with two more members, both required. The forms and all bounds stay.

| Member | Value |
| --- | --- |
| `operation_id` | The command id, 1 to 256 bytes as lowercase hex. It is checked, but neither stored nor recognised again |
| `expected_revision` | The `revision` of the saved rules that the trial returned, canonical "0" to "9223372036854775807" |

### 7.2 Reply

The 200 [SetupRuleSaveResult](../../schemas/http/api-v1/examples/setup-rules-saved.json) is closed and every member is required. It is sent only after the known commit.

| Member | Value if the change is saved |
| --- | --- |
| `accepted` | true |
| `revision` | The new revision of the saved rules, from "1", during the event one more than the last |
| `configuration_ref` | The version of the settings now in force, as in the read. After a save during the event the milestones still name that of the Start |
| `version_ref` | The version of the inserted, replaced or moved rule, OpaqueBytes. Null for `remove` |

If the change cannot be saved, the 200 has the four members of a refusal in §6.3 and nothing is stored.

### 7.3 Order and effect

The first failure wins.

| Step | Condition | Reply |
| --- | --- | --- |
| 1 Body, before the credentials | As step 1 of §6.4, for the members of §7.1 | 400, 413 as there |
| 2 Access and facts | As there | 401, 403, 503 |
| 3 and 4, `live` | The order of §6.5 | 409, 503 |
| 3 State, without `scope` | A timer state is stored, `configuration_ref` is not the one in force, or `expected_revision` is not the revision of the saved rules | 409 `conflict` |
| 4 Room, without `scope` | The revision is at its maximum, for every `kind`, or there is no current time | 503 `unavailable` |
| 5 Change | Steps 4 to 11 of §6.4 for the settings in force | 200 with `accepted` false, or 503 for unreadable rights |
| 6 Write | The commit failed and is known not to be stored | 503 `unavailable` |

A full queue gives 503 at once. If the outcome is unknown, there is no reply and the connection closes at once. A 503 does not prove that nothing is stored, because the pin can change after the commit. A save runs no simulation, so no `reason` of a trial prevents it.

Without `scope` the unit appends one row to the [saved sections](sqlite-setup-sections-v1.md): `rules`, the next revision V, the complete compact value of §6.2, the account and the UTC time. It writes nothing else. From the known commit on, before any later work and before the reply, the changed settings are in force without a restart for the read, the trials, the setup status, the Start and the intake. A Start that the writer runs first uses the old rules and refuses the save.

With `"scope":"live"` the unit appends one `live_rules` row with the next revision, also for `remove`, and the [retained values](sqlite-setup-sections-v1.md#5-rules-of-a-running-event-1944) of the changed file. Its time is that of the sample. The row `rules` stays locked, and so do the file of the Start, the timer, the time and milestone settings and every connection. From the known commit on, before any later work and before the reply, the new rules are in force for the read, all trials, the number of rules in the setup status and every new live support that is stored after the save. Support that was stored before it keeps its rules, also while it waits or is held. A commit that is known to have failed changes nothing. After an unknown one the server takes no more work and needs a restart, which reads either the old or the new rules. Support that a provider does not send again after such a failure can be lost before it is recorded.

Of two saves from the same base one is stored and the other gets 409, also a repeat with the same `operation_id`. The same values from a fresh base are a new revision. After a 409, a 503 or no answer the client reads the state and tries the change again before another save. It keeps the `operation_id` for the same operation and never repeats a save by itself. This also holds during the event. Neither a 409 nor a 503 says who saved what.

### 7.4 Examples

| ID | Given | Result |
| --- | --- | --- |
| RS03 | The change of RD01 | The package example. One row, and read, dry run and trial use it |
| RS04 | A second rule before `sub` | Both count. The status shows two rules |
| RS05 | The change of RD04, then a removed, without a right to use time | Both saved. Only the moved rule gets a version |
| RS06 | `sub` removed, then inserted again | No rules, then the version `setup/2/0` |
| RS07 | A save of the time and one of the rules, in both orders, then a restart | The same settings each time |
| RS08 | The same save twice, an old `expected_revision`, a fresh base | 200, 409, 409, 200 |
| RS09 | No session, another account, an Origin, an old sign-in, after logout | 401, 403, 403, 200, 401 |
| RS10 | Wrong bodies with and without credentials. A request of 4096 bytes and of 4097 | 400 or 413. 200, 431 |
| RS11 | Wrong exclusions, an unknown key, wrong JSON text | The code and place of each, nothing in the log |
| RS12 | A missing right, also when the rule is off | `author_use`, `author_grant`. `remove` is saved |
| RS13 | Without `scope` after the Start and while paused | 409 |
| RS14 | A full queue, a lost acknowledgement | 503 at once, then no reply and one row |
| RS15 | Damaged or other saved sections, the largest revision | 503, there also before a wrong `index` |
| RS16 | A save of the time while saved rules are in force, up to the size limit | Both sections in force, one byte more 503 |
| LR01 | A change tried before the Start, both `live` requests too early, and the save after the Start. Then the change with `scope` | 409 for all three. 200 with revision "1", in force at once |
| LR02 | Paused, the last rule removed after one save before the Start | `revision` "2", `version_ref` null, no rules. The pause and the milestones stay |
| LR03, LR04 | In Grace, running and paused | Both saved, and the timer stays |
| LR05 | Grace has run out, and nothing has stored that | 409, also before a wrong `index`. The read and the dry run answer |
| LR06, LR07 | A pending review, a clock that goes back | 503. The read and the dry run answer |
| LR08 | No session, another account, an Origin. Another `scope`, also in §5 | 401, 403, 403. 400 |
| LR09 | The cases of RD15 and RS12 during the event | `author_use`, `author_grant`. `move` and `remove` are saved |
| LR10 | Two saves at once, the winner again, one old value, a fresh base | 200 and 409, 409, 409, 200 |
| LR11 | A full queue, a lost acknowledgement, a restart after a save | 503 at once, no reply and one row, the saved rules |
| LR12 | The newest saved rules of the event are damaged | 503 for the read, the dry run, the trial and the save |
| LR13 | The largest revision | 503, also before a wrong `index`. An old revision gives 409 |
