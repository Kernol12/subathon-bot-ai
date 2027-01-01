# HTTP API — timer lifecycle v1, revision 4

CONTRACT-006n ([#988](https://github.com/Kernol12/subathon-bot-ai/issues/988)), class
normal, narrowed under #1303 (S5) and advisor decision board.143; design decisions
988.1. Identity `subathon.http-api.timer-lifecycle.v1`, a family of the api.v1 package
([manifest](../../schemas/http/api-v1/manifest.json),
[OpenAPI document](../../schemas/http/api-v1/api.json)). Authority: specification
v0.45 §4 (l.171, l.177–178, l.186–190, l.200) and §10 (l.347–348), API-01/02/03.
This authored contract supplies no implementation, running route, supported server
version or capability.

Imports, all unchanged:

- [HTTP API v1](http-api-v1.md): path rules (§1), envelope and failure table
  (§4), credentials and execution-time authorization (§4.1), command conventions
  (§5) and the capability registry (§6), which receives this family's entry under
  gate G3.
- [Reference HTTP v1 R2](reference-http-v1.md): §1 representation rules (POST
  and GET), §4 limit rows and phases 1–3 and 5–6.
- [Common wire v1](wire-primitives-v1.md): Signed64, OperationReference (§4).
- The headers that are these producers' contracts: the admitted Start
  (`timer_command_authority.hpp`, #1297), the Start stage
  (`clock_start_checkpoint.hpp`, #318), the live clock and its store
  (`live_clock.hpp`, #1328; `live_clock_store.hpp`, #836), core
  `timer_lifecycle.hpp` and `pause_policy.hpp`. This family adds a wire binding
  only. It changes no domain type, refusal, rule or default.

**Cut to the after-mvp follow-up of #988** (S5; #1303 narrowing rule): end mode and
grace mode settings, downtime policies, the client-disconnect policy setting (owned
by [#1353](https://github.com/Kernol12/subathon-bot-ai/issues/1353), the
designated-client feature), recurring schedules, reopening (remaining time, grace
budget, debt correction, pending-action choice), finish confirmation and the
recovery-review decision (988.1). No route is registered for them; an unlisted path
is 404 (http-api-v1 §1). A store that holds a pending recovery review refuses every
route of this family with 503 (§5), because the live clock does not start
(`live_clock.hpp:61`). [#280](https://github.com/Kernol12/subathon-bot-ai/issues/280)
implements the routes and gates G2 and G5; #1306 composes them.

Timer editorial commands (K4, http-api-timer-commands-v1) stay separate: its
first-Start check "is not Start" (timer-editorial-commands-api-v1 l.222).

## 1. Routes, security and capability

| Method and exact external path | Access and result |
| --- | --- |
| GET `/api/v1/timer` | Protected. The committed state of the installation's one timer (§2) |
| GET `/api/v1/timer/with-debt` | Protected. Read the timer, correction revision and outstanding time debt together (§2.1) |
| POST `/api/v1/timer/start` | Protected. The first Start of the configured timer (§3) |
| POST `/api/v1/timer/manual-pause` | Protected. Sets or clears the Manual pause reason (§4) |

- Security: `DesktopAccountSession` or `BrowserAccountSession` (http-api-v1 §4.1).
- Permission: one ordinary operation per route, resource slot `timer` bound
  to the server file's `timer.timer_ref`, no quantity slot, no client actor or
  resource: `timer.state.read`, `timer.start`, `timer.manual_pause`. Missing or
  unknown authority denies. Start also rechecks inside its writer work through
  the trusted `TimerCommandPermission` port (operation `start`).
- Freshness: `require_fresh=false` (1297.1 D5; spec l.347). No route emits
  `X-Subathon-Reauthenticate`; every 403 is `AccountForbidden`.
- Capability `api.timer-lifecycle.v1` (gate G3). A server advertises it only after
  this family's implementation is accepted and while it is enabled. Disabled after
  negotiation: 503/unavailable after authorization.
- GET follows the reference GET rules: no query, fragment, conditional or Range
  header; zero body octets; other methods 405 with `Allow: GET`. Each POST takes a
  JSON body under the reference POST rules; other methods 405 with `Allow: POST`.
  HEAD and OPTIONS are not handlers.

## 2. GET `/api/v1/timer`: TimerLifecycleState

Closed body; every member is required; null only where stated.

| Member | Profile | Meaning |
| --- | --- | --- |
| `lifecycle` | `ready`, `active`, `finished` | Core `TimerLifecycle` |
| `phase` | `main`, `grace`, or null | Core `CountdownPhase`; null only when `ready` |
| `main_ms` | Nonnegative Signed64 string, or null | Main remaining at `observed_utc_ms`; null only when `ready` |
| `grace_ms` | Nonnegative Signed64 string, or null | Grace remaining (retained budget during Main); null only when `ready` |
| `awaiting_confirmation` | Boolean | Core flag; `false` when `ready` |
| `pause_reasons` | Array of 0..6 unique strings, in this order: `manual`, `schedule`, `stream_offline`, `designated_client_disconnected`, `recovery_review`, `stream_status_unknown` | Core `PauseReasons`; empty means no pause, and it is empty when `ready` |
| `observed_utc_ms` | Signed64 string, or null | The committed observation the values describe; null only when `ready` |

Observation, one coherent committed read on the authoritative Qt queue:

1. `LiveClock::unavailable()`: `entering` or any latched reason → 503. A stopped
   clock never shows a running countdown.
2. One `LiveClockStore::read` work (it writes nothing and rolls back,
   `live_clock_store.hpp:165-169`). No cut (empty store) → `ready` with the null
   members above. A cut with `pending` → 503. A head that is not Active or
   Finished → 503.
3. The head's `configuration_ref` must have a `LiveConfig` (the composed
   configuration port, `live_clock.hpp:53`); otherwise 503.
4. Values: core `advance_timer(head.timer, config, heartbeat)` when the cut has a
   heartbeat step, else the head's timer, per invariant I1
   (`live_clock_store.hpp:12-13`). `observed_utc_ms` is the heartbeat's UTC, else
   the head's SAS1 observation UTC. `pause_reasons` is the cut's `pause.reasons`.
   A core exception → 503.

The client animates locally from this snapshot and derives Running, Paused, Grace
period and Finished (spec l.188, l.190); the server owns every transition.
TimerLifecycleState contains no revision, debt, cap or hard end. The order of
`pause_reasons` and the link between `lifecycle` and `phase` beyond the `ready`
nulls are producer invariants the schema does not express.

### 2.1. GET `/api/v1/timer/with-debt` · TimerDebtState

Revision 4 (#2069) adds a separate read under `api.timer-debt.v1`. Advertise it only in ordinary
service with the verified edge, `api.timer-lifecycle.v1` and `api.timer-adjustment.v1`. Do not
install it during restore review. No change to either earlier GET, any command or an overlay.

Apply the GET rules, account sessions, limits, failures and shipped listener limitations of
[the correction read](http-api-timer-commands-v1.md) §1. Require `timer.state.read` on the
configured timer at execution, without fresh authentication. No `timer.adjust` permission is
needed. Advertising the capability grants no right.

Return 200 with one closed object. Require `timer` and `revision` exactly as in
TimerAdjustmentState, and `time_debt_ms`, a canonical nonnegative Signed64 decimal string in whole
milliseconds. Take all three from one committed read. Use `"0"` for a confirmed empty Ready store
and the head’s outstanding balance for Active and Finished. Apply a committed heartbeat to the timer
and observation once as in §2. It never changes debt. Do not sample the clock or calculate debt from
a receipt. If the state cannot be established, return 503 `unavailable` without values after
authorization.

New eligible time repays the debt before increasing Main. For example, removing 150 ms from 100 ms
with Carry leaves `"50"`. Adding 17 ms leaves `"33"` and Main stays at zero. Read the balance on
every observation, even with an unchanged revision. Absence on an older read means unknown.

## 3. POST `/api/v1/timer/start`

`TimerStartRequest` is closed: `operation_id`, an OperationReference of nonempty
lowercase hex, 1..256 decoded bytes (the K4 TimerReference profile). There is no
`expected_revision`: before the first Start the timer has no head. The client
cannot supply Main, configuration, deadline, observation, actor or lineage; they
come from the server file (#1305), with each saved section in place of its value there
([setup sections §3](sqlite-setup-sections-v1.md#3-effective-configuration)), also one that was saved
while this server runs ([setup time](http-api-setup-time-v1.md)), and the live clock.

Order: http-api-v1 §4.1 with `timer.start`; closed schema validation; then one
Start work (`clock_start_checkpoint.hpp:10-11`; 318.1):
`LiveClock::issue_start()` → `admit_timer_start` → `stage_timer_start` →
retain the effective server file → COMMIT acknowledged → `LiveClock::started()`.
Admission uses the Start observation of the same work: the Start facts'
`observed_utc_ms` is the `utc_ms` of that work's `issue_start()` observation, with
no second sample (988.2; gate G5). W1 requires the two to be equal
(`clock_start_checkpoint.hpp:31`).
Operation key: scope `api.timer-lifecycle.v1.start`, ref = the decoded
`operation_id` bytes; it becomes the initial checkpoint's key.

| Producer result | HTTP |
| --- | --- |
| COMMIT acknowledged after `staged` | 200 `{"disposition":"started"}` |
| `admit_timer_start` `already_started`, or stage `already_started` | 200 `{"disposition":"already_started"}`; nothing written |
| `admit_timer_start` `deadline_reached` (spec l.171) | 200 `{"disposition":"deadline_reached"}`; nothing written; the timer stays Ready |
| `denied`, `access_unknown` | 403/not_authorized, `AccountForbidden` |
| `invalid_input`, `configuration_unavailable`, `lineage_unavailable`; stage `invalid_input`, `observation_mismatch`, `store_refused`; any `WorkError`; any `issue_start` LiveUnavailable | 503/unavailable, `CommandUnavailable` |
| Commit outcome not known | 503/outcome_unknown, `CommandUnavailable` |

- A refusal writes nothing (`timer_command_authority.hpp:93-95`). The
  first-Start deadline check is core's (`TimerFirstStartDeadlineCheck`): an
  enabled hard end at or before the Start observation refuses.
- `access_unknown` joins a session-source failure inside the work; it shows as 403
  because §4.1 has already resolved the session before the work.
- Retry: a retry keeps its `operation_id`, is authorized again and is evaluated
  against current state. After an actual commit it answers `already_started`. No
  stored-result replay is defined.
- If the server cannot take a later step of a command that it already started, it closes
  the connection at once without a reply. The client reads GET before any retry (S11).
  This holds for §4 too.

## 4. POST `/api/v1/timer/manual-pause`

`TimerManualPauseRequest` is closed: `operation_id` (as §3) and `paused`, a JSON
boolean. `true` sets and `false` clears the Manual reason only; other reasons stay
(spec l.188). There is no `expected_revision`: the request sets a target state,
and the live clock writes against its own current cut
(`live_clock.cpp:490-494`). `operation_id` is required by http-api-v1 §5; it is
not stored, and the pause write uses the clock's own operation key
(`live_clock_store.hpp:87-89`).

Order: http-api-v1 §4.1 with `timer.manual_pause`; closed schema validation; then
on the owner thread: `LiveClock::unavailable()` is `not_started` → 200
`not_started` with nothing called; otherwise `LiveClock::set_manual_pause(paused)`.
The pause write first advances to its observation with the pause in force before
the change (`live_clock_store.hpp:135-137`).

| Outcome | HTTP |
| --- | --- |
| Committed semantic write | 200 `{"disposition":"applied"}` |
| Store refusal `unchanged` (Manual already in the requested state) | 200 `{"disposition":"unchanged"}`; nothing written |
| Clock `not_started` (no head) | 200 `{"disposition":"not_started"}`; nothing written |
| Store refusal `finished` | 200 `{"disposition":"finished"}`; nothing written; the clock keeps serving (gate G2) |
| Clock latched or `entering`; any other refusal or `WorkError` | 503/unavailable, `CommandUnavailable` |
| Commit outcome not known | 503/outcome_unknown, `CommandUnavailable` |

- Permission is evaluated at execution on the owner thread immediately before
  the clock enqueues the pause work. The store work itself has no permission
  step.
- Retry: `unchanged` is decided by the Manual state when the request executes. A
  retry applies its target again against the current state, so after an opposite
  change in between it answers `applied`, and on a Finished head it answers
  `finished`. After 503/outcome_unknown the client reads GET before any retry, as
  S11 does for Start. No operation ID is stored (988.1).

## 5. Failures common to all three routes

| Observation | HTTP |
| --- | --- |
| Phases 1–3 (route, method, representation, query, conditional, correlation) | http-api-v1 §4: 404/405/406/400/431 |
| Body over 4096 bytes; a decoded string over the scan bound | 413/resource_limit at the first excess |
| Duplicate key; extra or missing member; wrong type; uppercase or odd hex | 400/invalid_json or 400/invalid_primitive |
| Credential missing, malformed, duplicate or mixed; supplier missing/revoked/expired | 401/not_authorized, `WWW-Authenticate: Bearer realm="subathon"` |
| Origin or CSRF refusal; permission deny or `facts_unavailable` | 403/not_authorized |
| Other permission errors; ingress or supplier unavailable; changed policy revision; capability disabled | 503/unavailable |

`conflict` and `incompatible_version` are not responses of this family. No failure
body carries state. Every 200 body above is closed (`disposition` only, for POST).

## 6. Host gates (not satisfied by this contract)

- **G1 operation catalog.** `timer.state.read`, `timer.start` and
  `timer.manual_pause` (ordinary, slot `timer`, no quantity) join the trusted
  catalog revision, the owner's grants cover them, and the production
  `TimerCommandPermission` binding maps `start` to `timer.start` (#1306 under
  1113.1 D9 and its 1297.1 note; catalog revision #1156). Until then: 503.
- **G2 live clock, Finished and completion.** #280 makes the live clock treat a
  Manual pause refused as `finished` like `unchanged`: no write and no latch. The
  routes then reply 200 `{"disposition":"finished"}` (§4). #280 also makes
  `set_manual_pause` complete each request exactly once on every path, including
  its prerequisite resync (`live_clock.cpp:469-480`, `:256-314`): if that resync
  finds no head or a Ready head, the request answers 200 `not_started`; any other
  failed resync answers 503/unavailable with no pause write. Until those changes,
  the rows P05 and P10 are not met.
- **G3 capability.** Three steps: the registry row in http-api-v1 §6, a later
  commit of this family's PR; the code registry entry in `api_negotiation::registry`
  (#280); enabling it at composition (#1306). Until all three hold, no server
  advertises `api.timer-lifecycle.v1`.
- **G4 seeded balances.** Start seeds the balances #1306 F3 names; outside this
  family's rows.
- **G5 one Start observation.** #280 wires the Start work so that the facts
  `admit_timer_start` admits carry `issue_start()`'s `utc_ms` as `observed_utc_ms`
  (§3), with no second clock read. The production `ServerFileTimerStartSource`
  samples the clock in `facts()` (`server_file_configuration.hpp:182-190`). Until
  then, the row S12 is not met.

## 7. Examples (acceptance oracles)

Hand-authored and synthetic. Server file: `timer_ref` `74`, `initial_main_ms`
3600000, `end_mode` `grace`, `grace_duration_ms` 120000, `grace_reuse` `fresh`,
`hard_end_utc_ms` null unless stated. Live samples are given as (monotonic
elapsed since the head's anchor, UTC). `example-token` is a well-formed token;
every row is permitted unless stated.

| ID | Input or condition | Required result |
| --- | --- | --- |
| L01 | GET; empty store, clock `not_started` | 200 `{"lifecycle":"ready","phase":null,"main_ms":null,"grace_ms":null,"awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":null}` |
| L02 | GET right after S01 (head observation UTC 1000, no heartbeat) | 200 `active`, `main`, `"3600000"`, `"120000"`, false, `[]`, `"1000"` |
| L03 | GET; L02's head plus heartbeat step (5000, UTC 6000) | 200 `active`, `main`, `"3595000"`, `"120000"`, false, `[]`, `"6000"` |
| L04 | GET after P01 | 200 `active`, `main`, `"3598000"`, `"120000"`, false, `["manual"]`, `"3000"` |
| L05 | GET; head Finished after an unpaused Grace expiry | 200 `finished`, `grace`, `"0"`, `"0"`, false, `[]`, the head's observation UTC |
| L06 | GET; clock latched (`stopped`, `review_pending`, `reanchor_required`, `unqualified`, `configuration`) or `entering` | 503/unavailable; no stale values |
| L07 | GET; no `LiveConfig` for the head's `configuration_ref` | 503/unavailable |
| L08 | GET with `?x`, a body, or `If-None-Match`; POST to `/api/v1/timer` | 400/invalid_primitive; 405 with `Allow: GET` |
| S01 | POST start `{"operation_id":"01"}`; Ready; Start sample UTC 1000 | 200 `started`; then L02 |
| S02 | S01 again, same `operation_id`, after its commit | 200 `already_started`; nothing written |
| S03 | Ready; `hard_end_utc_ms` 1000; Start sample UTC 1000 | 200 `deadline_reached`; nothing written; GET gives L01 |
| S04 | As S03 with Start sample UTC 999 | 200 `started` |
| S05 | Server file unresolved (no start facts) | 503/unavailable; GET still L01 |
| S06 | Request with `main_ms`, `expected_revision` or `actor` | 400/invalid_primitive (closed schema) |
| S07 | `operation_id` of 257 bytes (514 hex characters) | 413/resource_limit at the JSON scan; never truncated |
| S08 | `operation_id` `""`, `"0"` or `"AB"` | 400/invalid_primitive |
| S09 | Permission deny at §4.1; or allowed at §4.1 and `denied` inside the work | 403/not_authorized; nothing written |
| S10 | Clock `entering`, or `issue_start` gives `unqualified` | 503/unavailable; nothing written |
| S11 | COMMIT acknowledgement lost | 503/outcome_unknown; the client reads GET before any retry |
| S12 | Ready; `hard_end_utc_ms` 1000; `issue_start` sample UTC 999; a clock whose next read would give 1000 | 200 `started` |
| P01 | Active after S01; pause `true` at (2000, UTC 3000) | 200 `applied`; then L04 |
| P02 | P01 again | 200 `unchanged`; nothing written |
| P03 | After P01, pause `false` at (10000, UTC 13000) | 200 `applied`; GET `active`, `main`, `"3598000"`, `"120000"`, false, `[]`, `"13000"` |
| P04 | Pause `true` before any Start | 200 `not_started`; nothing written |
| P05 | Pause `true` on L05's head (Finished after an unpaused Grace expiry) | 200 `finished`; nothing written; the GET after the refusal equals the GET before it (L05), not 503 |
| P06 | `paused` missing, `"true"` or `1`; or an `expected_revision` member | 400/invalid_primitive |
| P07 | Clock latched | 503/unavailable |
| P08 | Store has a pending recovery review at startup | 503/unavailable on all three routes; L06 |
| P09 | Revoked owner session, any route | 401 with the Bearer challenge |
| P10 | Admitted pause whose prerequisite resync fails other than by no head or a Ready head | 503/unavailable; nothing written; the request completes |
| C01 | POST `/api/v1/timer/reopen` or `/api/v1/timer/recovery-review` | 404/invalid_primitive (cut; not registered) |

Values: L03 is 3600000 − 5000; L04 is 3600000 − 2000 at the pause observation;
P03 keeps 3598000 because the pause was in force over (3000, 13000]. S03, S04 and
S12 follow spec l.171 ("at or before"); in S12 admission sees the `issue_start`
sample 999, never the later read of 1000 (§3).

The bodies of L01, L04, S01, S03, P01 and P05 are the package examples
`timer-lifecycle-*.json`. Schema-only cases: `operation_id` `01` and 256 bytes
valid, 257 bytes, uppercase, odd or empty invalid; `paused` as a string or a number
invalid; a `ready` state with a non-null member, a nonempty `pause_reasons` or
`awaiting_confirmation` true invalid; an `active` state with a null member invalid;
a repeated or unknown reason invalid; a negative `main_ms` invalid;
`conflict`-style or K4 dispositions invalid; an extra or missing member invalid.

## 8. What this revision does not establish

No running route, implementation, permission grant, capability, client
conformance or platform result follows from this document or a passing schema
check. The cut lines above stay required release scope in the after-mvp follow-up
and in #1353. All seven integrations, all three exchange-rate providers and the
full release scope remain required.
