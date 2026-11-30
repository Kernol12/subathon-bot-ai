# HTTP API — timer editorial commands v1, revision 1

CONTRACT-006 ([#158](https://github.com/Kernol12/subathon-bot-ai/issues/158)), Tier A,
contract stage, PR 3 of 3 (K4; advisor decision 158.1). Identity
`subathon.http-api.timer-commands.v1`, a family of the api.v1 package
([manifest](../../schemas/http/api-v1/manifest.json),
[OpenAPI document](../../schemas/http/api-v1/api.json)). Authority: specification
v0.45 §4 and §10, API-01/02/03. This authored contract supplies no implementation,
running route, supported server version or capability.

Imports, all unchanged:

- [HTTP API v1](http-api-v1.md): the envelope and failure table (§4), account
  credentials and execution-time authorization (§4.1) and command conventions
  (§5), unchanged since revision 2. Also the capability registry (§6) in revision
  3, which holds this family's entry.
- [Timer editorial commands API v1](timer-editorial-commands-api-v1.md): the
  command, its four payload variants, dispositions, errors, stage order and limits.
  This family adds a wire binding only. It changes no domain type, rule or default.
- [Common wire v1](wire-primitives-v1.md) for primitives, and
  [reference HTTP v1 R2](reference-http-v1.md) §4 for the limit rows reused in §2.

## 1. Route, security and capability

| Method and exact external path | Access and result |
| --- | --- |
| POST `/api/v1/timer/editorial-commands` | Protected: `DesktopAccountSession` or `BrowserAccountSession` (http-api-v1 §4.1). Evaluates one command against current state and, for `accepted`, commits it |

- Capability `api.timer-editorial.v1`, registered in http-api-v1 §6. A server
  advertises it only after this family's implementation is accepted and while
  it is enabled.
- **Freshness:** no route of this family requires fresh authentication.
  Specification §10 requires it for ownership, login-method and recovery-setting
  changes only. `ReauthenticationRequired` is therefore not a response of this
  route; its 403 is `AccountForbidden`.
- Unsupported methods return 405/invalid_primitive with `Allow: POST`. There is no
  query, conditional header or GET form.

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
- **Issuance gate (#280/#292).** The composed host issues timer state revisions
  within the editorial domain's configured `reference_bytes`; a revision above it
  is a host defect, not a client error. Such a snapshot fails as domain
  `input_limit`, which is 503 (§3).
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

Order: http-api-v1 §4.1 (routing, representation and bounded body scan;
transport; ingress-policy revision; current session; current permission), then
closed schema validation of the request, then domain evaluation over the
host-loaded input. Then, for `accepted` only, the host's commit. Nothing touches
protected state before authorization succeeds. The domain's stages 0–8 keep
their own order.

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
- Access is evaluated twice by design: §4.1 refuses first, and the domain's
  stage 3 returns `access_denied` or `access_unknown` from the same current fact.
  Both map to the same 403. Two more host gates stay open (#280/#292), beside the
  issuance gate of §2; this contract satisfies neither:
  - the permission request §4.1 evaluates for this route (operation, `timer`
    resource slot, `adjustment` quantity), which belongs to the product
    operation catalog (effective-permissions-api l.294);
  - the domain's commit-time recheck that the current whole-command permission
    covers the actual Reduce or delta (domain §4). For Reduce, that amount is
    known only after observation.
- `TimerEditorialResult` carries `disposition`, `prerequisite`, `adjustment` (the
  six exact components or null) and `warning` (or null), as the domain defines
  them. It returns no timer values, transitions or new revision. Clients read
  current state and its revision through the timer read path (reference
  `GET /api/reference/v1/timer` today; live state is CONTRACT-007, #159).
- A 200 with `accepted` states that the host's actual commit completed (wire §6).
  It does not define durability beyond the host and writer contracts. The host
  commit path is owned by #280 API-002 and #292 API-008.

## 4. Retry and deduplication

The domain gives revision issuance, deduplication and the actual atomic commit
to the host. No merged contract defines a stored-result retry for this family.
So this revision defines none:

- A retry keeps its `operation_id` (http-api-v1 §5), is authorized again and is
  evaluated against current state.
- After an unknown outcome, the client reports no confirmed failure. It reads the
  current state and revision before deciding to retry.
- A retry after an actual commit can get 409/conflict, because the revision it
  expected is no longer current. A later host contract may add stored-result
  replay under http-api-v1 §5; this revision neither promises nor forbids it.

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

## 6. What this revision does not establish

No running route, implementation, durable commit, deduplication, client
conformance or platform result follows from this document or a passing schema
check. Timer lifecycle and configuration (Start, reopening, end and grace modes,
schedules) stay with #988. All seven integrations, all three exchange-rate
providers and the full release scope remain required.
