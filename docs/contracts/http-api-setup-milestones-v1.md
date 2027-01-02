# HTTP API — setup milestones v1, revision 2

[#1834](https://github.com/Kernol12/subathon-bot-ai/issues/1834), part 4a of
[#1598](https://github.com/Kernol12/subathon-bot-ai/issues/1598), specification v0.45 §§8 and 16,
decisions board.362, 1598.1 and 1598.2. Identity `subathon.http-api.setup-milestones.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json).

## 1. Routes and access

| Route | Result |
| --- | --- |
| GET `/api/v1/setup/milestones` | The milestones of the next Start |
| POST `/api/v1/setup/milestones/save` | Sets or removes one milestone before the first Start, or says why it cannot |

Import [HTTP API v1](http-api-v1.md) §§1–6 and the protected POST envelope. Append
`api.setup-milestones.v1` last in registry order and advertise it only with the verified edge.
Headers, listener limits and the 4,096 bytes of a whole request are those of the
[setup rules](http-api-setup-rules-v1.md) §1. Access is that of [setup time](http-api-setup-time-v1.md)
§1: only the current enrolled owner, no permission key and no fresh authentication. Each request is
one writer unit. No log line holds a body, a name, a value, a reference, an id or the session token.
There is no preview route: before the Start a list has no effect, and it can be saved again.

## 2. State

The 200 [SetupMilestones](../../schemas/http/api-v1/examples/setup-milestones.json) is closed and
every member is required. It takes no time sample and answers also while paused or while a recovery
review is pending. After the Start it shows the milestones that the event began with.

| Member | Value |
| --- | --- |
| `configuration_ref` | The version of the settings in force, OpaqueBytes. After the Start it stays that of the Start, even after rules are saved during the event |
| `revision` | "0" before the first save, otherwise that of the newest saved milestones |
| `editable` | True exactly while no timer state is stored |
| `track_ref` | The track of the server file, OpaqueBytes |
| `targets` | 0 to 64 entries in strictly ascending order of the points |

An entry has `milestone_ref` (OpaqueBytes, 1 to 256 bytes), `target_micro_points` ("1" to
"9223372036854775807") and `name`: the exact text of
[milestone details](http-api-milestone-progress-v1.md) §2.1, or null. The largest body is 61,632
bytes. An event that an older server started with more than 64 milestones gets 503, never a
shortened list.

## 3. Save one change

The closed [SetupMilestoneSaveRequest](../../schemas/http/api-v1/examples/setup-milestones-save.json):

| Member | Value |
| --- | --- |
| `operation_id` | The command id, 1 to 256 bytes as lowercase hex. It is checked, but neither stored nor recognised again |
| `configuration_ref`, `expected_revision` | The two values of §2 that the client saw |
| `kind` | `set` replaces the milestone with this exact reference or adds it. `remove` takes it out |
| `milestone_ref` | OpaqueBytes, 1 to 256 bytes |
| `target_micro_points`, `name` | Both required with `set`, both forbidden with `remove`. A `name` of null clears the name |

The server sorts the list by the points and keeps every other milestone. The 200
[SetupMilestoneSaveResult](../../schemas/http/api-v1/examples/setup-milestones-saved.json) is sent only
after the known commit: `accepted` true, the new `revision` and the `configuration_ref` now in force.
Otherwise it has `accepted` false, `code` and `place`, and nothing is stored. The first failure wins:

| Step | Condition | Reply |
| --- | --- | --- |
| 1 Body, before the credentials | As step 1 of [setup time](http-api-setup-time-v1.md) §4. A `name` over 512 bytes is over the scan bounds | 400, 413 as there |
| 2 Access and facts | As steps 2 and 3 there | 401, 403, 503 |
| 3 State | A timer state is stored, or `configuration_ref` or `expected_revision` is not the current one | 409 `conflict` |
| 4 Room | The revision is at its maximum, or there is no current time | 503 `unavailable` |
| 5 Reference | It is not UTF-8, or `remove` names an unknown milestone | `invalid_value` at `milestone_ref` |
| 6 Name | It breaks the rule of the [server file](../../server/include/subathon/server/server_file_configuration.hpp) | `invalid_value` at `name` |
| 7 Points | Another milestone has them | `invalid_value` at `target_micro_points` |
| 8 Size | More than 64 milestones, settings over 262,144 bytes or a read over 65,536 | `resource_limit` at `milestones` |
| 9 Write | The commit failed and is known not to be stored | 503 `unavailable` |

The unit appends one row `milestones` to the [saved sections](sqlite-setup-sections-v1.md) and writes
nothing else. From the known commit on, before the reply, the list is in force without a restart. A
full queue, a lost outcome, a 503 after a commit, a repeat and the client's next read are as in
[setup rules](http-api-setup-rules-v1.md) §7.3. A rule that names a removed milestone is not checked
here; the part of #1598 that adds such rules decides it. The page that sends a name warns that it is
visible on stream.

## 4. Examples

| ID | Given | Result |
| --- | --- | --- |
| MS01, MS02 | Negotiation with and without the edge. The sample file, then a pending review | Last or absent. The package example, then `editable` false |
| MS03 | `6d31` with 1.5 points and a name | The package examples. One row, and the file stays |
| MS04 | From no milestone and back, points over a neighbour, both ends of the range | The order of the points, revision 3 also without a name |
| MS05 | A name with U+FEFF, markup and outer spaces over files of revision 1 and 2, then null | The exact bytes, then no name, also after a restart |
| MS06 | 64 milestones with the longest references and names, one more, equal points, a wrong and an unknown reference | 200, then each refusal in the order of §3 |
| MS08 | No session, another account, an Origin, an old sign-in, after logout. A revoked right to use a credit | 401, 403, 403, 200, 401. 200 |
| MS09, MS10 | Wrong bodies with and without credentials. Names that break the rule | 400 or 413. `invalid_value` at `name`, nothing in the log |
| MS11, MS12 | Settings of 262,144 bytes and one more. Saves of all three sections in two orders, a restart, the Start | 200, `resource_limit`. The same settings each time |
| MS13, MS14 | The same save again, the largest revision. After the Start and while paused | 409, 503. 409 and `editable` false |
| MS15, MS16 | A damaged and an unknown section. A lost acknowledgement | 503. No reply and one row |
