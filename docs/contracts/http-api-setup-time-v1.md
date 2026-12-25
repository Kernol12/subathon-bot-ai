# HTTP API — setup time v1, revision 1

[#1716](https://github.com/Kernol12/subathon-bot-ai/issues/1716), specification v0.45
§§4 and 16, decisions board.320 and 1678.3. Identity `subathon.http-api.setup-time.v1`
in the [api.v1 package](../../schemas/http/api-v1/manifest.json). In this revision the
family has only the read. Saving follows with
[#1678](https://github.com/Kernol12/subathon-bot-ai/issues/1678) as revision 2.

## 1. Route and access

GET `/api/v1/setup/time` imports [HTTP API v1](http-api-v1.md) §§1–6. Append
`api.setup-time.v1` last in registry order and advertise it only with the verified edge.
Headers and listener limits are those of [overlay links](http-api-overlay-links-v1.md) §1.

Use DesktopAccountSession or BrowserAccountSession. Only the current enrolled owner may
read. There is no permission key and no fresh authentication. A request is one writer unit
that writes nothing. It checks the pinned policy, the current session and the owner first,
then reads the rest in the same transaction. No log line holds a name or a reference.

## 2. Response body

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

## 3. Failures

| Condition | Reply |
| --- | --- |
| Session absent, invalid, expired or revoked | 401 `not_authorized` with the Bearer challenge |
| Origin or CSRF refused, or another account | 403 `not_authorized` |
| Changed pin, unreadable session or permission graph, damaged or unknown saved section, a newest saved timer other than the one in force, failed read | 503 `unavailable` |
| The server cannot take the read, for example because its queue is full | 503 `unavailable` at once |
| The outcome of the unit is unknown | No reply; the connection closes at once |

## 4. Examples

| ID | Given | Result |
| --- | --- | --- |
| V01 | Never saved | The values of the server file, revision "0", `editable` true |
| V02 | Largest start value, a maximum, a past hard end, `immediate`, grace 0, `shared` | Every digit as a string |
| V03 | Two saved revisions, other valid values in the file | Values and revision of the second |
| V04 | After the Start and while paused | The same values, `editable` false |
| V05 | No session, another account, an old sign-in of the owner, after logout | 401, 403, 200, 401 |
| V06 | A stored section with an unknown name, a damaged newest timer, or a sound timer other than the one in force | 503 each |
| V07 | Repeated reads before and after the Start | The store stays byte for byte |
| V08 | Private names in the server file | None in reply or log |
| V09 | Negotiation with and without the edge, and a pending review | Last or absent, and 200 with `editable` false |
