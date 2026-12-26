# HTTP API — setup time v1, revision 3

[#1716](https://github.com/Kernol12/subathon-bot-ai/issues/1716) and
[#1678](https://github.com/Kernol12/subathon-bot-ai/issues/1678), specification v0.45
§§4 and 16, decisions board.320 and 1678.3. Identity `subathon.http-api.setup-time.v1`
in the [api.v1 package](../../schemas/http/api-v1/manifest.json). Revision 2 (#1678) adds
the save to the read, revision 3 ([#1774](https://github.com/Kernol12/subathon-bot-ai/issues/1774))
checks saved rules as well.

## 1. Routes and access

| Route | Result |
| --- | --- |
| GET `/api/v1/setup/time` | The time settings of the first Start |
| POST `/api/v1/setup/time/save` | Replaces them until the first Start |

Import [HTTP API v1](http-api-v1.md) §§1–6 and the protected POST envelope. Append
`api.setup-time.v1` last in registry order and advertise it only with the verified edge.
Headers and listener limits are those of [overlay links](http-api-overlay-links-v1.md) §1.

Use DesktopAccountSession or BrowserAccountSession. Only the current enrolled owner may
use the routes. There is no permission key and no fresh authentication. Each request is one
writer unit. It checks the pinned policy, the current session and the owner first, then
does the rest in the same transaction. The read writes nothing. No log line holds a body, a
name or a reference.

## 2. State

The 200 [SetupTime](../../schemas/http/api-v1/examples/setup-time.json) is closed and every
member is required. Numbers are canonical decimal strings up to "9223372036854775807".

| Member | Value |
| --- | --- |
| `initial_main_ms` | Main at the first Start, from "1" |
| `maximum_main_ms` | Null for no limit, otherwise from `initial_main_ms` up |
| `hard_end_utc_ms` | Null for no hard end, otherwise UTC milliseconds from "0" |
| `end_mode` | `immediate` or `grace`. Waiting for a confirmation is not offered ([#1356](https://github.com/Kernol12/subathon-bot-ai/issues/1356)) |
| `grace_duration_ms` | From "0", also with `immediate` |
| `grace_reuse` | `fresh` or `shared`, also with `immediate` |
| `revision` | "0" before the first save, otherwise the revision of the newest [saved timer](sqlite-setup-sections-v1.md) |
| `editable` | True exactly while no timer state is stored, so until the first Start |

The first six are the values that the next Start uses: those of the server file before the
first save, afterwards those of the saved timer. After the Start they stay the values that the
timer started with, never the remaining time. That the maximum is not below the initial value
is an obligation of the server that the schema does not express.

The read takes no time sample and does not depend on the clock. While the clock stands or a
recovery review is pending the answer is still 200. A hard end in the past is shown like any
other; [setup status](http-api-setup-status-v1.md) §3 reports it as a Start blocker.

## 3. Save

The closed [SetupTimeSave](../../schemas/http/api-v1/examples/setup-time-save.json) has the first
six members of §2 with the same ranges and two more. All eight are required.

| Member | Value |
| --- | --- |
| `operation_id` | The command id, 1 to 256 bytes as lowercase hex. It is checked, but neither stored nor recognised again |
| `expected_revision` | The `revision` that the client saw, from "0" |

There is no `timer_ref`, because the server puts in its own. The 200
[SetupTimeSaved](../../schemas/http/api-v1/examples/setup-time-saved.json) has only the new
`revision` and is sent only after the known commit. The unit appends one row to the saved
sections with the account and the time. The same values with the current revision are stored
again as a new row.

From the commit on the new values are in force without a restart: for the read, the setup
status, the trial and the Start. A Start that the writer runs before the save uses the old
values and refuses the save. Later, other valid values in the `timer` value of the server file
have no effect ([setup sections](sqlite-setup-sections-v1.md) §3).

The save compares nothing with a clock. A hard end in the past is stored, and only
[Start](http-api-timer-lifecycle-v1.md) §3 refuses it. A grace period of "0" is allowed.

## 4. Failures

A save is refused in this order. The read uses steps 2 and 3.

| Step | Condition | Reply |
| --- | --- | --- |
| 1 Body, before the credentials | No valid JSON text | 400 `invalid_encoding` or `invalid_json` |
| | A string over the scan bounds, for example an `operation_id` over 512 characters | 413 `resource_limit` |
| | A wrong, missing or extra member, a wrong range, a maximum below the initial value, `confirmation`. The reply names no member | 400 `invalid_primitive` |
| 2 Access | Session absent, invalid, expired or revoked | 401 `not_authorized` with the Bearer challenge |
| | Origin or CSRF refused, or another account, also with an old revision and after the Start | 403 `not_authorized` |
| 3 Facts | Changed pin, unreadable session or permission graph, damaged or unknown saved section, a newest saved section other than the one in force, failed read | 503 `unavailable` |
| 4 State | A timer state is stored, also paused or finished, or `expected_revision` is not the current revision | 409 `conflict` without detail. The read shows which |
| 5 Room | The revision is at its maximum, there is no current time, or the server file and the timer together exceed 262,144 bytes | 503 `unavailable` |
| 6 Write | The commit failed and is known not to be stored | 503 `unavailable` |

| Any step | Reply |
| --- | --- |
| The server cannot take the request, for example because its queue is full | 503 `unavailable` at once |
| The outcome of the unit is unknown | No reply; the connection closes at once |

No refusal changes anything. A 503 does not prove it ([HTTP API v1](http-api-v1.md) §5), because
the pin can change after the commit. This family sends no `outcome_unknown`. The schema of the
save allows it, and a client treats it like no answer.

After a 409, a 503 or no answer the client reads the state first. It never repeats a save by
itself. A repeat after a lost reply gives 409 if the first save was stored and runs if it was not.

## 5. Examples

N is start "1000", maximum "1500", no hard end, `grace`, "7000", `shared`.

| ID | Given | Result |
| --- | --- | --- |
| V01 | Never saved | The values of the server file, revision "0", `editable` true |
| V02 | Largest start value, a maximum, a past hard end, `immediate`, grace 0, `shared` | Every digit as a string |
| V03 | Two saved revisions, other valid values in the file | Values and revision of the second |
| V04 | After the Start and while paused | The same values, `editable` false |
| V05 | No session, another account, an old sign-in of the owner, after logout | 401, 403, 200, 401 |
| V06 | Stored sections with unknown names, damaged rules, a damaged newest timer, or a sound timer other than the one in force | 503 each |
| V07 | Repeated reads before and after the Start | The store stays byte for byte |
| V08 | Private names in the server file | None in reply or log |
| V09 | Negotiation with and without the edge, and a pending review | Last or absent, and 200 with `editable` false |
| V10 | Save N at "0" | 200 "1", one row, and the read shows N |
| V11 | Save another start and maximum | Status, trial and Start use them without a restart |
| V12 | Save, restart, Start, restart | The saved values, and both restarts are accepted |
| V13 | Save after the Start and while paused | 409, nothing stored |
| V14 | Two saves at "0", the first again, the same values at "1" | 200, 409, 409, 200 "2" |
| V15 | Every wrong body, with and without credentials | 400 or 413 of step 1, nothing stored |
| V16 | Every value at an end of its range, then the largest `expected_revision` | 200 with every digit, 409 |
| V17 | No session, another account, a bearer with an Origin | 401, 403, 403, nothing stored |
| V18 | A hard end that has passed, Start, no hard end, Start | 200, `deadline_reached`, 200, `started` |
| V19 | The largest revision, unknown sections and damaged rules, no room | 503 each, nothing stored |
| V20 | A full queue, then a lost acknowledgement | 503 at once and no row, then no reply and one row |
