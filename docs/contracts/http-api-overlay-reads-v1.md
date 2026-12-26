# HTTP API — overlay reads v1, revision 2

CONTRACT-006i (#982, #1793), decisions 982.1, 982.3 and FN A. Specification v0.45
§§10, 11 and 13, VIEW-04. The [OpenAPI document](../../schemas/http/api-v1/api.json)
defines these operations in api.v1.

## 1. Exact routes

| GET path | Required OverlayGrant | Closed 200 body |
| --- | --- | --- |
| `/api/v1/overlay/timer` | timer | [TimerLifecycleState](http-api-timer-lifecycle-v1.md#2-get-apiv1timer-timerlifecyclestate) |
| `/api/v1/overlay/progress` | progress | [MilestoneProgress](http-api-milestone-progress-v1.md#2-response-body) |
| `/api/v1/overlay/progress-label` | progress | OverlayProgressLabel, below |

Import [HTTP API v1](http-api-v1.md) §§1–6 unchanged, including the envelope,
correlation, limits, failure priority and [reference GET](reference-http-v1.md)
representation rules. No body, Content-Type, query, conditional or Range.
No redirect or CORS permission. The account rules in §4.1 still apply to account
routes only. No read here registers a capability. Without a verified deployment
origin only the public pages remain available for overlays.

OverlayProgressLabel is MilestoneProgress, every member unchanged, plus the required
`next_name`: the exact name (milestone details §2.1) of the milestone at index
`completed_count` in the same observation. It is null when that milestone has no name or
none is left. No other name, no time, no language and no substitute text is sent. The page
writes its own text for a milestone without a name and shows a name as plain text. The
largest body is 38181 bytes. The progress route and its body stay as they are.

**Known limits of the shipped listener**. These GETs lack correlation echo and
Accept evaluation (#1455). An unmatched path or method receives the listener's
fixed 400 and close (#1339), outside the JSON envelope.

## 2. Credential and observation

Each release-matched page takes its own `#credential=<token>` from the
[console link](overlay-grants-v1.md). It polls at once and every 1000 ms
with `Authorization: Bearer <token>`, omitting cookies and referrer and
never following redirects. No token in an HTTP target, cookie, body, log
or reply. Keep the digest out of logs and replies too.

1. Apply transport and representation checks first. Bad field or cookie syntax
   gives 400/invalid_primitive and header or cookie limits give 431/resource_limit.
2. Require the [overlay_read guard](session-transport-v1.md) on trusted ingress.
   Origin may be absent or occur once with the configured value. X-Subathon-CSRF
   may be absent or occur once as OWS-trimmed `1`. Reject any account cookie.
   Scan unrelated cookies for syntax and limits only.
3. Require one Authorization field. After outer OWS, accept case-insensitive
   Bearer, one or more ASCII spaces and exactly the token of overlay-grants §2.
   Prepare synchronously on borrowed input. Discard preparation on guard failure.
   Only a bounded presentation may go forward, never the raw credential.
4. On the owner require the same current policy pin and guard revision. Check the
   presentation against the installation's current grant for this route under
   [overlay-grants §4](overlay-grants-v1.md#4-execution-and-outcomes).
   Only permit allows the observation. Never resolve an account.
5. Read once under timer-lifecycle §2 or milestone-progress §§2–3 (observation
   only), preserving the entire body and readiness rules. Change no state.
   After a yield check authority again before releasing the result. Never reuse
   authority from an earlier poll or page load. Settle once even if a check
   answers inline. A disconnected request cannot receive a later completion.

A missing, malformed, duplicate, unknown, replaced, revoked, wrong-installation or
wrong-projection credential, mixed account cookie, Origin or marker refusal
or verifier denial always gives the same 403/not_authorized without challenge.
Unknown ingress, changed policy, verifier unavailability and observation
failure give 503/unavailable. Withhold the whole observation on failure.
Scene delivery, assets and configurable expiry remain outside these reads.
[Overlay links](http-api-overlay-links-v1.md) manages the links over HTTP.

## 3. Examples

A and B are independently issued timer and progress grants. A2 replaces A.
Shared rows apply to all routes. D2, D5 and D6 refer to decision 982.3.
L and M refer to the respective body contracts. No read means no observation.

| Row | Given and request | Expected | Source |
| --- | --- | --- | --- |
| E01 | Each shipped page with its credential fragment | One GET at once, then every 1000 ms, to its own overlay path; Bearer only; no query, cookie, referrer or redirect | #451 C02, S1 |
| E02 | No `Authorization` | 403 closed body, no challenge, no cookie, no read | D2 |
| E03 | Wrong scheme; empty token; malformed token; two equal `Authorization` fields; account cookie and Bearer together. Control: a foreign cookie next to a valid Bearer | The same 403 as E02, no read. Control: 200 | D2 |
| E04 | Unknown token; A on progress; B on timer; an active account session token | The same 403, no read | D2, overlay-grants section 4 |
| E05 | Token A on the account timer GET and on a timer command | Account refusal 401; the command has no effect | http-api-v1 section 4.1 |
| E06 | A replaced by A2 before the queued check runs | A gets 403, no read; A2 gets 200; B is unchanged | overlay-grants section 4 |
| E07 | A replaced after the first permit, while the timer read is pending | 403, the read value is withheld | overlay-grants section 4 |
| E08 | Same-origin GET without Origin; exact configured Origin | 200 for both, no CORS header | D2 |
| E09 | Repeated, foreign and `null` Origin; repeated marker; a marker other than `1` | 403, no read | D2 |
| E10 | `check` answers `unavailable` the first time; the second time; each once before `check` returns and once after | 503 `unavailable`, no body of an observation in either case | overlay-grants section 4 |
| E11 | A, empty store, timer not started | Exactly the body of row L01 | timer-lifecycle L01 |
| E12 | A, after Start, then at the next heartbeat | Bodies of its rows L02 and L03, exact decimal strings; the polls change no timer state | timer-lifecycle L02, L03 |
| E13 | A, manual pause | Body of row L04 | timer-lifecycle L04 |
| E14 | A, clock not ready or recovery pending | 503, no countdown | timer-lifecycle L06 |
| E15 | B, before Start, then after the first Start | 503, then 200 with score zero and count zero | milestone-progress M11, sections 2 to 4 |
| E16 | B, the state of row M02 | Exactly the body of row M02, field order and uniqueness included | milestone-progress M02 |
| E17 | B, head without the score balance | 503, no zero and no shortened list | milestone-progress M13 |
| E18 | GET with a body; with Content-Type; with `If-None-Match`; with Range; with a malformed cookie; each without a credential | 400 `invalid_primitive`, before authorization | D2, http-api-v1 section 4 |
| E19 | Query on the path; POST to the path | The listener's fixed 400 and close, recorded as that and not as a JSON result | D5, #1339 |
| E20 | Shutdown or full queue with a request pending | 503 when answerable, otherwise close; a late completion answers nobody | http-api-v1 section 4 |
| E21 | No verified edge origin configured | No credential read is active; the public pages still load | D6, #284 |
| E22 | Capability list of the assembled server | Unchanged, exact order | D6 |
| E23 | Any refusal and any success | The token and its digest appear in no log line and no reply | 982.1 point 1 |
| E24 | In `api-982-host`, policy and guard: `overlay_read` on a GET route and on a POST route; a POST guarded for that purpose; its success; `desktop_sign_in` and `public_pre_session` on a GET route | The policy accepts the GET route and refuses the POST route; the guard refuses the POST; the success names no account and carries the policy revision; the two other purposes on GET stay refused | FN, 982.3 |
| E25 | B on the progress label, next milestone named; unnamed; all reached; no targets | 200, the body of the progress route plus `next_name`: the exact name, then null three times | milestone-progress sections 2 and 2.1 |
| E26 | B replaced before the first check of a label read; replaced while the read is pending | 403 without a challenge, no read; 403, the read value with its name is withheld. The new link gets 200 | overlay-grants section 4 |
