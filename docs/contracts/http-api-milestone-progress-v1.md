# HTTP API — milestone progress read v1, revision 4

CONTRACT-006g ([#980](https://github.com/Kernol12/subathon-bot-ai/issues/980)), class
normal, narrowed under advisor decision board.139 and the #1303 line l.53; design
decisions 980.1. Identity `subathon.http-api.milestone-progress.v1`, a family of the
api.v1 package ([manifest](../../schemas/http/api-v1/manifest.json),
[OpenAPI document](../../schemas/http/api-v1/api.json)). Authority: specification
v0.45 §8 (l.272–277, l.294), §10, API-01/02/03. This authored contract supplies no
implementation, running route, supported server version or capability.

Imports, all unchanged:

- [HTTP API v1](http-api-v1.md): path rules (§1), version identity (§2), envelope
  and failure table (§4), account credentials and execution-time authorization
  (§4.1) and the capability registry (§6), which holds this family's entry.
- [Reference HTTP v1 R2](reference-http-v1.md): the GET representation rules of §1
  (l.74–92), the committed-observation rules of §3 (l.193–205) and the §4 limit
  rows and phases 1–3, 5 and 6.
- [Milestone progression API v1](milestone-progression-api-v1.md):
  `advance_milestone_progression`, its types, invariants (§3) and errors (§5). This
  family adds a wire binding only. It changes no domain type, rule or default.
- [Common wire v1](wire-primitives-v1.md): Signed64, Unsigned64 and OpaqueBytes.

Cut to [#1330](https://github.com/Kernol12/subathon-bot-ai/issues/1330): milestone
editing, manual completion, reset, action release and the action queue. No route is
registered for them. [#1331](https://github.com/Kernol12/subathon-bot-ai/issues/1331)
implements this contract: the route, rows M01–M19 and gates G1–G3.

## 1. Route, security and capability

| Method and exact external path | Access and result |
| --- | --- |
| GET `/api/v1/milestones/progress` | Protected: `DesktopAccountSession` or `BrowserAccountSession` (http-api-v1 §4.1). Returns the committed progress of the installation's one milestone track |
| GET `/api/v1/milestones/details` | Protected in the same way (#1793). Returns the same progress with the name of each milestone and the time it was reached (§2.1) |

- Capability `api.milestone-progress.v1`, registered in http-api-v1 §6. A server
  advertises it only after this family's implementation is accepted and while it
  is enabled. Disabled after negotiation: 503/unavailable after authorization
  (reference l.153–154).
- The details route has its own capability `api.milestone-details.v1`, optional for a
  client, under the same rules. Everything else in this document applies to both routes.
- Permission: ordinary operation `milestone.progress.read`. Resource slot `track`
  binds the server file's `milestones.track_ref`; no quantity slots; no client
  actor or resource. Missing or unknown authority denies (reference l.190).
- Freshness: `require_fresh=false`. The route never emits
  `X-Subathon-Reauthenticate`; its 403 is `AccountForbidden`.
- Request: the reference GET rules unchanged. No query (not even `?`), fragment,
  conditional or Range header; zero body octets and no Content-Type; Accept absent
  or exactly `application/json` or `*/*`. Other methods: 405/invalid_primitive
  with `Allow: GET`. HEAD and OPTIONS are not handlers.
- Viewer and overlay link credentials are not account credentials
  (http-api-v1 l.158–159). [Overlay reads](http-api-overlay-reads-v1.md) reuses
  `MilestoneProgress` under its own routes.

## 2. Response body

`MilestoneProgress` is closed; every member is required; null only where stated.

| Member | Profile | Meaning |
| --- | --- | --- |
| `track_ref` | MilestoneReference: OpaqueBytes, 1..256 decoded bytes | The exact bytes of the server file's `milestones.track_ref` |
| `score_micro_points` | Signed64 | The committed score balance {score, `track_ref`} |
| `milestones` | Array of 0..64 MilestoneEntry, configured order | The current targets of the committed definition |
| `completed_count` | String `0`..`64`, at most the array length | k′, the committed completion prefix: entries before index k′ are reached |
| `deficit_micro_points` | Unsigned64 | Core `track_deficit_micro_points`: the last completed deficit, or 0 |
| `remaining_micro_points` | Unsigned64 or null | Core `remaining`: next target minus score; null when no next exists |
| `interval` | Null, or `earned_micro_points` Unsigned64 and `span_micro_points` Unsigned64 ≥ 1 | Core `interval`; null unless a previous and a next target both exist |

MilestoneEntry is closed: `milestone_ref` (MilestoneReference) and
`target_micro_points` (Signed64).

- One track (spec l.272; one `milestones.track_ref` in the server file). No array.
- Every value is the core projection of the observation in §3, copied unchanged.
  Previous is entry k′−1 and next is entry k′ when they exist; the client derives
  them and the track state from `completed_count` and the array length.
  Earned/span is exact; the client renders the percentage, 0 when earned is 0
  (spec l.294). No reduced fraction, display text, percentage, milestone name or
  description is sent in this body. Names and times are only in §2.1.
- The schema cannot express ascending targets, k′ ≤ length or the projection
  identities. They are producer invariants (milestone-progression-api §3). No
  missing value becomes 0, and no list is truncated.
- The largest body is 37797 bytes: 64 entries, every reference 256 bytes, every
  integer at its longest spelling. It fits the reference §4 success body of 65536.

### 2.1 Details body

`MilestoneDetails` is `MilestoneProgress` with the same members and meaning, except that
each entry of `milestones` is a closed MilestoneDetailEntry with two more required members:

| Member | Profile | Meaning |
| --- | --- | --- |
| `name` | Text of 1..160 UTF-8 bytes, or null | The exact `milestones.targets[].name` of the server file (revision 3), null for a milestone without a name. No generated text, trimming or escaping beyond JSON. A client shows it as plain text |
| `reached_utc_ms` | Signed64 or null | When the milestone was reached, in UTC milliseconds. `0` is the epoch, not a missing time |

- The time is the server's own clock observation inside the operation that carried the
  score over the target. Every milestone which that operation crossed has the same time.
  For a held contribution it is the time of the Accept, not of its arrival.
- It is null only when the milestone is not reached, or when the prefix is derived because
  the store has no milestone history (§5, G2). `completed_count` alone says whether a
  milestone is reached. A missing time is never replaced by another one.
- The largest details body is 62373 bytes: 37797, and for each of 64 entries at most 384
  bytes for the name (320 when every byte is escaped), the time and the syntax.

## 3. Order and committed observation

Order: http-api-v1 §4.1 (phases 1–3; transport steps 4–6; ingress-policy revision;
current session; current `milestone.progress.read` on the track), then the enabled
capability, then the observation. Nothing touches protected state before
authorization. There is no operation id, write, audit, job, clock read or retry.

The observation is one coherent committed read on the authoritative Qt queue,
outside any open writer unit; no staged or private writer state (reference
l.193–205). Readiness gates of the owning recovery apply unchanged.

1. The application head. Absent (before the first Start): 503.
2. The head's `configuration_ref` equals the resolved server file's R (#1305,
   decision 1305.2 D11). Unresolved or different: 503.
3. Exactly one score balance {score, `track_ref`} in the head. Absent: 503.
4. The targets of R. More than 64: 503, never a shortened list.
5. The completion prefix from the source that gate G2 (§5) admits. None: 503.
6. `advance_milestone_progression` over these facts with default limits. Any
   `MilestoneProgressionError` or allocation failure: 503. With a committed prefix,
   a nonzero `newly_completed_count` is 503: a proposal is never published as a
   committed completion.

The details route does the same in the same one read. It also takes, for every member of a
stored prefix, the state that the crossing operation committed. That state must be complete,
belong to that operation, R and this track, and agree with the stored score. A missing,
damaged, oversized or contradictory one is 503, never a null time or a partial list. A time
that somebody changed plausibly in the database by hand cannot be detected.

Every 503 here is `UnavailableFailure` with code `unavailable` and no private
cause. The read does not depend on the timer lifecycle or the pause state.

## 4. Failure mapping

| Observation | HTTP |
| --- | --- |
| Phases 1–3 (route, method, representation, query, conditional, correlation) | http-api-v1 §4 table: 404/405/406/400/431 |
| Credential missing, malformed, duplicate or mixed; supplier missing/revoked/expired | 401/not_authorized with `WWW-Authenticate: Bearer realm="subathon"` |
| Origin or CSRF refusal; permission deny or `facts_unavailable` | 403/not_authorized, `AccountForbidden` |
| Other permission errors, ingress or supplier unavailable, changed policy revision | 503/unavailable |
| Capability not enabled; any §3 step | 503/unavailable |
| Coherent observation and bounded output complete | 200, `MilestoneProgress` or, on the details route, `MilestoneDetails` |

`conflict`, `outcome_unknown` and `incompatible_version` are not responses of this
route. No successful partial body exists; after publication begins, failure closes.

## 5. Host gates (not satisfied by this contract; #1331 implements them)

- **G1 operation catalog.** `milestone.progress.read | ordinary | track | none` joins
  the trusted permission catalog, and the owner's grants cover it
  (sqlite-permission-graph-v1 l.27–45). Until then the request is
  `invalid_request` (effective-permissions-api l.239), which is 503.
- **G2 completion source.** The host reports the committed completion prefix (revision
  2, #1771: [application origin](sqlite-milestone-target-edits-v1.md)). It checks the
  retained R and server file, the targets, the selected definition, the ordered prefix
  and the origin of each member in the same read. Partial, contradictory or excess
  facts among these, totals of all revisions and reserved groups that do not fit
  together, or a prefix that misses a target at or below the current score, are 503.
  Not checked, because no reply uses them and only a direct change to the database can
  damage them: the contents of older prefix revisions, whether an empty one is missing
  or extra, the queue order of the reserved groups and the document of a unit result.
  Nor is it noticed when a change to the database removes the last member together with
  its group and its length while the score is below its target, for example after a
  refund: the read then shows that milestone as not reached, and a later credit can
  earn it again. Only a store without any milestone history, from an event that an
  older version started, may instead derive the prefix from the score (an empty
  supplied prefix), and only while both conditions below hold. They do not apply to a
  stored history. Otherwise, or without either source, step 5 is 503:
  - nothing can lower the score: no negative micro-points delta is applied, and no
    reversal, edit, manual-completion or reset owner is composed. The guard is
    #1331's server-file loader refusal: a negative `micro_points` delta is
    `unsupported_value` at `delta.fixed`;
  - the track's targets equal those of the configuration admitted at the first
    Start (spec l.276: a completed milestone stays completed). The implementation
    picks the check.
- **G3 seeded balance.** The admitted first Start seeds {score, `track_ref`, 0}
  (#1306 finding F3); without it step 3 is 503 on every read.

## 6. Examples (acceptance oracles)

Hand-authored and synthetic. References are hex of one ASCII byte: track `74`,
milestones `61` and `62`. Targets: `61` at 1000000000 and `62` at 2000000000
micro-points. `example-token` stands for a well-formed account token.

| ID | Input or condition | Required result |
| --- | --- | --- |
| M01 | Score 250000000, no completion | 200; `completed_count` `0`, deficit `0`, remaining `750000000`, interval null |
| M02 | Score 1500000000 | 200; count `1`, deficit `0`, remaining `500000000`, interval earned `500000000`, span `1000000000` |
| M03 | Score 2000000000 (exact threshold) | 200; count `2`, deficit `0`, remaining null, interval null |
| M04 | Committed prefix [`61`], score 800000000 (spec l.294) | 200; count `1`, deficit `200000000`, remaining `1200000000`, interval earned `0`, span `1000000000`. Not reachable under the G2 derivation, reachable with a stored history |
| M05 | Server file `targets` [] | 200; `milestones` [], count `0`, deficit `0`, remaining null, interval null |
| M06 | No credential | 401 with the Bearer challenge; no head read |
| M07 | Bearer with an Origin; cookie without the marker | 403 before token crypto or account lookup |
| M08 | Permission outcome deny, or `facts_unavailable` | 403, `AccountForbidden`; no head read |
| M09 | Valid session older than 300000 ms, unexpired | 200; no `X-Subathon-Reauthenticate` |
| M10 | Capability disabled after negotiation | 503/unavailable after authorization |
| M11 | No application head (before the first Start) | 503/unavailable; no invented score `0` |
| M12 | Head `configuration_ref` differs from R, or file unresolved | 503/unavailable |
| M13 | Head without the {score, `74`} balance | 503/unavailable |
| M14 | 65 configured targets | 503/unavailable; never the first 64 |
| M15 | Committed prefix [] with score 1000000000 (`newly_completed_count` 1) | 503/unavailable |
| M16 | GET with `?`, a body, a Content-Type or `If-None-Match` | 400/invalid_primitive |
| M17 | POST to the path | 405/invalid_primitive, `Allow: GET` |
| M18 | `Accept: text/html` | 406/invalid_primitive |
| M19 | Ingress-policy revision changed while queued; supplier unavailable | 503/unavailable, never a fabricated 401 |
| M20 | Details, no credit yet, or reached only by a contribution that is still held | 200; count `0`, every `reached_utc_ms` null |
| M21 | Details, one operation at 1100 crosses the first two of three targets | 200; times `1100`, `1100`, null. A later refund or restart changes neither time |
| M22 | Details, held at 1000 and accepted at 2000 | 200; time `2000` |
| M23 | Details, prefix derived without a milestone history | 200; reached by `completed_count`, times null |
| M24 | Details, a needed state is damaged, too large or does not match | 503/unavailable, while the progress route still answers |
| M25 | Details, server file of revision 1 or 2, or without names | 200; every `name` null |

M01–M05 are the package examples `milestone-progress-*.json`, and
`milestone-details.json` is the example of §2.1. Schema-only cases:
reference `00` and 256 bytes valid, 257 bytes, uppercase, odd or empty invalid;
count `64` valid, `65` and `01` invalid; 65 entries invalid; span `0` invalid;
Unsigned64 `18446744073709551615` valid, `18446744073709551616` invalid; Signed64
minimum valid; a missing `interval` or an extra member invalid.

## 7. What this revision does not establish

No running route, implementation, permission grant, completion recording, client
conformance or platform result follows from this document or a passing schema
check. Milestone editing, completion, reset and actions stay with #1330 and their
owners. Also cut to #1330: negative `micro_points`
deltas. The sample has two targets. Startup without a stored application head
refuses more than 64 (#1781). For an event already started above 64, progress still
gives 503 unavailable, never the first 64. All seven integrations, all three
exchange-rate providers and the full release scope remain required.
