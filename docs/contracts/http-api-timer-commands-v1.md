# HTTP API — timer editorial commands v1, revision 2

CONTRACT-006 ([#158](https://github.com/Kernol12/subathon-bot-ai/issues/158)), Tier A,
contract stage, PR 3 of 3 (K4; advisor decision 158.1). Identity
`subathon.http-api.timer-commands.v1`, a family of the api.v1 package
([manifest](../../schemas/http/api-v1/manifest.json),
[OpenAPI document](../../schemas/http/api-v1/api.json)). Authority: specification
v0.45 §4 and §10, API-01/02/03. Revision 2 (#1588) adds the committed read and signed
correction of the remaining time.

Imports, all unchanged:

- [HTTP API v1](http-api-v1.md): the envelope and failure table (§4), account
  credentials and execution-time authorization (§4.1), command conventions (§5) and
  the capability registry (§6), which holds both entries of this family. Always in
  the current revision.
- [Timer editorial commands API v1](timer-editorial-commands-api-v1.md): the
  command, its four payload variants, dispositions, errors, stage order and limits.
  This family adds a wire binding only. It changes no domain type, rule or default.
- [Common wire v1](wire-primitives-v1.md) for primitives, and
  [reference HTTP v1 R2](reference-http-v1.md) §4 for the limit rows reused in §2.

## 1. Route, security and capability

| Method and exact external path | Access and result |
| --- | --- |
| GET `/api/v1/timer/adjustment` | Protected. Return 200 with `TimerAdjustmentState` from one committed read. |
| POST `/api/v1/timer/editorial-commands` | Protected: `DesktopAccountSession` or `BrowserAccountSession` (http-api-v1 §4.1). Evaluates one command against current state and, for `accepted`, commits it |

`api.timer-adjustment.v1` covers this GET and only `signed_delta` on POST
`/api/v1/timer/editorial-commands`, including stored replay. Advertise it only in ordinary service
with the verified edge when complete and enabled. `api.timer-editorial.v1` requires all four
commands. T02, T03, T06, T07 and T15 describe the full family. With only the adjustment capability,
refuse every other kind as 400 `invalid_primitive` after authorization.

Both routes use http-api-v1 §4.1 without fresh authentication. Use exact paths without query or
conditions and the reference GET and POST profiles. Apply the shipped browser, GET and
unmatched-route limitations of http-api-setup-status-v1 §1. During restore review neither route
exists. In ordinary service a pending clock review gives 503 `unavailable` after authorization.

GET requires `timer.state.read` on the configured timer. The closed result requires `timer`, the
unchanged TimerLifecycleState of http-api-timer-lifecycle-v1 §2, and `revision`, the 33 bytes of
sqlite-timer-adjustments-v1 in 66 lowercase hex digits. Use one committed cut, including Ready.
Issue the revision from the head before observation and the latest correction root or zero. Show the
head with any committed heartbeat applied once. Never sample the clock for this read.

## 2. Request profile and domain binding

`TimerEditorialCommandRequest` is closed. The client supplies only these fields;
the host supplies everything else in `TimerEditorialInput`.

| Wire field | Domain field | Profile |
| --- | --- | --- |
| `operation_id` | `command.operation` | TimerReference: nonempty hex, 1..256 bytes |
| `expected_revision` | `command.expected_revision` | TimerReference |
| `reason` (optional) | `command.reason` | TimerReason: hex, 0..256 bytes; absent and present-empty stay distinct |
| `payload` | `command.payload` | One of the four variants below, selected by `kind` |

| `kind` | Domain variant | Fields |
| --- | --- | --- |
| `signed_delta` | `TimerSignedDelta` | `requested_ms` Signed64; `negative_policy` optional, allowed only when `requested_ms` is negative: `stop_at_zero`, `carry_time_debt`, `require_review` = `StopAtZero`, `CarryTimeDebt`, `RequireReview` |
| `cap_replacement` | `TimerCapReplacement` | `maximum_remaining_ms` required, nonnegative or null (null = absent cap); `choice` optional `keep`/`reduce`/`abort`; `warning_preview` optional. With a null cap the preview is absent and the choice is absent or `abort` |
| `deadline_replacement` | `TimerDeadlineReplacement` | `hard_end_utc_ms` required, Signed64 or null (null = disabled) |
| `first_start_deadline_check` | `TimerFirstStartDeadlineCheck` | No fields. Not Start, absolute-Main setting, setup validation or reopening |

`warning_preview` carries `revision` (TimerReference), `main_remaining_ms`,
`old_cap_ms` (nonnegative or null) and `proposed_cap_ms`. The domain's stage 2
and stage 5 checks still apply. A preview is history, never current state.

Host-supplied fields: `current` (the authoritative snapshot and its revision),
`access` (from the §4.1 permission evaluation), `observations` and `final_utc_ms`
(the host clock path) and `actor`. `actor` is never a request field; a request
that carries one fails closed-schema validation. The client cannot choose a
snapshot, access fact, clock step or deficit default.

**Reference bound (advisor 158.9, 158.10).** There is a conflict between the domain's
default `TimerEditorialLimits::reference_bytes` of 4096 (domain l.78–83) and two
other bounds: the merged edge body of 4096 bytes and the reference JSON scan's
decoded strings of at most 512 bytes (reference §4 l.219). Wire §4 l.165–168
forbids narrowing an OperationReference to the correlation limit. The domain
resolves the conflict through its own configurable bound, without changing any
merged contract:

- **Host gate: `reference_bytes` configured exactly 256 (158.9, 158.10).** A host
  serving this route composes the timer editorial domain with
  `TimerEditorialLimits::reference_bytes` configured exactly 256. The domain's limits are
  positive defaults, and every nonnumeric string is within `reference_bytes`
  (domain l.387). So the route's 256-byte bounds on `operation_id`,
  `expected_revision`, the preview revision and `reason` are the same value as the
  domain bound: the domain's own configured bound, not the correlation limit.
  Wire §4 holds. The K1 scan is unchanged (512 hex characters decode to 256
  bytes), and reference.v1 is unchanged.
- **Client rejection.** A client-supplied reference, revision or reason over 256
  bytes is refused before the domain runs: 413/resource_limit at the scan, or
  400/invalid_primitive at the schema. It never reaches the domain as
  `input_limit`, and it is never silently truncated.
- **Host strings.** The host-supplied actor and access strings are bounded to 256
  bytes by the same configuration (domain l.387).
- **Issued revision.** The GET issues exactly 33 bytes. The command accepts 1..256 bytes and only
  compares them.
- **Aggregate budget gate (#280/#292, V158C-4).** Stage 1's `input_owned_bytes`
  and stage 8's `result_owned_bytes` also count client bytes (domain §5).
  Counting with the domain's B rules (§5; values B39 plus 8 for each present cap
  or hard end, §6), the route's maxima are:
  - client bytes 1063: operation 256, expected revision 256, reason 1+256,
    variant tag 1, largest payload 293 (`cap_replacement` with a preview);
  - host bytes 834 + 17N: snapshot revision 256, values 55, actor 1+256, access
    1+1+256, final UTC 8, and 17 per clock step N.
  The composed host configures `input_owned_bytes` ≥ 1897 + 17 ·
  `observation_steps` and `result_owned_bytes` ≥ 2099 + 22 · `observation_steps`.
  The result adds 202 + 5N to the input. The domain defaults satisfy both.
  `reference_bytes` and `observation_steps` are per-item, not aggregate. With
  these gates, `input_limit` and `result_limit` can come only from a host defect,
  never from an admitted client payload.

Limits: the reference §4 rows for the edge, the application semantic request,
the imported transport, the JSON scan and scratch, and response publication apply
unchanged. The body is at most 4096 bytes. A maximal compact body (four
512-character hex strings plus member names, about 2.4 KB) fits that body bound
only. The semantic-request bound also counts every header, so a maximal body with
a long correlation and Origin can still be 431. No fit beyond the body bound is
promised.

## 3. Order and result mapping

POST uses the closed §2 request. Check the current session and `timer.adjust` USE for this timer
before closed validation. Check any usable requested_ms as the exact signed adjustment in ms over
one. When there is no usable amount, disregard quantity constraints solely to decide between a
permission refusal and 400. This decision cannot authorize execution. A deny that is limited to some
amounts counts as a deny here. A missing or unknown right gives 403 `not_authorized`. Absent or no
longer valid credentials give 401 `not_authorized`. The scan of http-api-v1 §4.1 comes before the
credentials. The domain's stages 0–8 keep their own order.

| Domain outcome | HTTP |
| --- | --- |
| Disposition `accepted`, after the host's actual commit completes | 200, `TimerEditorialResult` |
| `cap_choice_required`, `aborted`, `prerequisite_not_ready`, `policy_not_ready`, `timer_review_required`, `numeric_overflow_review`, `start_deadline_blocked`, `start_deadline_clear` | 200, `TimerEditorialResult`; nothing changed |
| `access_denied`, `access_unknown` | 403/not_authorized, `AccountForbidden` |
| `revision_conflict` | 409/conflict, `Conflict` (closed CommonFailure; no current state) |
| Error `invalid_command` | 400/invalid_primitive, `BadRequest` |
| Errors `invalid_limits`, `input_limit`, `invalid_snapshot`, `invalid_access`, `invalid_observation`, `result_limit`, `allocation_failure` | 503/unavailable, `CommandUnavailable` |
| Commit outcome not known | 503/outcome_unknown, `CommandUnavailable` |

- The scan (413) and the request schema (400) reject malformed client input
  before the domain runs. `invalid_command` covers client shapes the schema
  cannot express, such as a preview whose revision differs from
  `expected_revision`. The other domain errors describe host-supplied input or
  resources, so they are 503.
- `TimerEditorialResult` carries `disposition`, `prerequisite`, `adjustment` (the
  six exact components or null) and `warning` (or null), as the domain defines
  them. It returns no timer values, transitions or new revision. The GET of §1 shows them.
- A 200 with `accepted` states that the host's actual commit completed (wire §6).
  It does not define durability beyond the host and writer contracts.

## 4. Retry and deduplication

Keep operation_id, expected_revision, requested_ms, negative_policy and reason, including presence,
for a retry. Compare decoded values within installation, timer and authenticated account. A changed
intent gives 409 `conflict`. Return an authorized exact stored result before testing today’s
revision. A stale miss gives 409 `conflict`. Recheck session and one current grant covering request
and actual effect at commit or disclosure. Actual effect is Main adjustment plus debt repaid minus
debt added.

Commit the clock, debt, revision and immutable record together for every acceptance, including zero
and a fully capped effect. A repeat writes nothing. Return only TimerEditorialResult with the six
exact components and null warning. A nonacceptance stores nothing. For the other variants, authorize
retries again and evaluate current state. A committed operation can then conflict.

A lost commit acknowledgement gives 503 `outcome_unknown`. Neither a 503 nor a lost reply confirms
success or failure. Read again when available. Only repeat the original operation with its original
revision and intent under the same account to learn the recorded result. A new sign-in and
correlation are allowed. The server never retries. Apply http-api-v1 §5 on refusal or stop.

## 5. Examples (acceptance oracles)

Values are hand-authored and synthetic. Adjustment literals are the domain's own
facts (ED18, ED42). `example-token` stands for a well-formed account token.

| ID | Input or condition | Required result |
| --- | --- | --- |
| T01 | Bearer `example-token`, permitted; `signed_delta` `"8"` on Active Main100/debt5/cap60 (ED42), current revision | 200 `accepted`; adjustment requested 8, main 0, debt_repaid 5, debt_added 0, cap_limited 3, unapplied 0; warning null |
| T02 | `cap_replacement` `"60"`, `reduce`, Main100 (ED18) | 200 `accepted`; requested and main -40; warning main 100, proposed 60, reduction 40 |
| T03 | Same cap without `choice` | 200 `cap_choice_required`; adjustment null; warning recorded |
| T04 | `signed_delta` `"-1"` without `negative_policy` | 200 `policy_not_ready`; nothing changed |
| T05 | `signed_delta` `"8"` with `negative_policy` | 400/invalid_primitive (closed schema) |
| T06 | `cap_replacement` null with `choice` `keep` | 400/invalid_primitive (closed schema) |
| T07 | `first_start_deadline_check` on Ready, enabled deadline at or before now | 200 `start_deadline_blocked`, prerequisite `first_start_absolute_main` |
| T08 | Stale `expected_revision` | 409/conflict, closed body, no current state |
| T09 | Permission outcome deny, or `facts_unavailable` | 403/not_authorized before any domain evaluation |
| T10 | No credential | 401 with `WWW-Authenticate: Bearer realm="subathon"` |
| T11 | Request with an `actor` member | 400/invalid_primitive; actor comes only from the host |
| T12 | `expected_revision` of 257 bytes (514 hex characters) | 413/resource_limit at the JSON scan; above `reference_bytes` configured exactly 256, refused before the domain (158.9, 158.10) |
| T13 | Commit outcome unknown after `accepted` evaluation | 503/outcome_unknown; client reads state before any retry |
| T14 | Host snapshot invalid (domain `invalid_snapshot`) | 503/unavailable |
| T15 | `deadline_replacement` null on Finished | 200 `accepted`; Finished does not finish again (domain §4) |

The next examples use the sample server file: Start at UTC 1000 with Main 3600000 and Grace 120000.
Six numbers are requested, Main, repaid, added, capped and unapplied.

| Given | Expected |
| --- | --- |
| D01. Read Ready and try +1 before Start. Start, read, let a heartbeat commit at UTC 6000, read and add 5 at UTC 6010 with the Start revision. | Ready shows null values and gives 200 prerequisite_not_ready, first_start_absolute_main, (1,0,0,0,0,1). Start gives a different revision. The heartbeat shows Main 3595000 and retains it. Accept (5,5,0,0,0,0) with Main 3594995. |
| D02. Add 4, log out, sign in and repeat with reordered JSON and another correlation. Change amount, revision or absent reason to empty separately. Try −3 under another key first stale then refreshed with stop_at_zero. Change just its policy. | Accept (4,4,0,0,0,0) once and return it again. Each change and the stale miss gives 409 conflict. Accept (−3,−3,0,0,0,0) once. Main is 3600001 with two records. |
| D03. Main 81998 is capped at 82000. Try +8 with separate grants for [8,8] and [2,2], then with one for [2,8]. Repeat it with only [8,8]. Submit +8 and zero at the cap without a limit. | Separate grants give 403. One grant accepts (8,2,0,0,6,0). Replay is forbidden with the last narrow grant. Accept (8,0,0,0,8,0) then six zeros. Three distinct manual revisions leave Main 82000. |
| D04. Main is 1. Try −2 without policy and with require_review. Carry the signed minimum with carry_time_debt and then carry −1. | Return 200 policy_not_ready then timer_review_required, each (−2,0,0,0,0,−2). Accept (−9223372036854775808,−1,0,9223372036854775807,0,0). In Grace return 200 numeric_overflow_review (−1,0,0,0,0,−1). |
| D05. Send an actor, an extra payload member, another kind, odd or uppercase hex, a number, plus sign, leading zero, −0, overflow or a policy on +1. Send 514 hex digits as revision without credentials. | Authorized bad shapes give 400 invalid_primitive. The scan gives 413 resource_limit before sign-in. No correction occurs. |
| D06. Account B has no right. Take only timer.adjust from A after an acceptance and try the repeat, a fresh and a malformed command. Grant only [8,8] and try a malformed amount, then +7 with an extra member. Omit or revoke the session. | B gets 403 on both routes. A can read but gets 403 on all three commands. With [8,8] the malformed amount gives 400 and the known +7 gives 403. Without a current session both give 401 with the Bearer challenge, even on a malformed amount. |
| D07. On both routes send Bearer with Origin, a cookie without marker, then the marked cookie with matching Origin. Fill the queue of the writer, then all but one place, then all but two. | The foreign forms give 403 not_authorized and the marked cookie 503 unavailable without Set-Cookie. The full queue gives 503 unavailable and writes nothing. So does one free place. With two the correction is accepted once. |
| D08. Pause at Start, read and lose the commit answer of +7. Restart the server on the same store, sign in again, read and repeat the exact request. | First return 503 outcome_unknown with no success claim. After the restart return accepted (7,7,0,0,0,0). Main stays 3600007 with Manual and exactly one record. |
| D09. Require the adjustment capability with and without the verified edge. Require the full editorial family separately. | The ordinary verified edge lists it last. Without the edge the list is empty. A missing requirement, the full family included, gives 422 unsupported_capability with the upgrade header. |

## 6. What this revision does not establish

For the other three variants no running route, implementation, durable commit, deduplication, client
conformance or platform result follows from this document or a passing schema
check. Timer lifecycle and configuration (Start, reopening, end and grace modes,
schedules) stay with #988. All seven integrations, all three exchange-rate
providers and the full release scope remain required.
