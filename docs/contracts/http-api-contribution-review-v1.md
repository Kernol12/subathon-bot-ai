# HTTP API — contribution review v1, revision 9

[#1330](https://github.com/Kernol12/subathon-bot-ai/issues/1330), specification v0.45 §§3, 5
and 10, decisions board.315, 1330.17, 1330.24 and 1330.25. Identity
`subathon.http-api.contribution-review.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json). The rules of a preview, a decision
and a Resume are in `server/include/subathon/server/reviewed_credit.hpp`. Revision 2
([#1847](https://github.com/Kernol12/subathon-bot-ai/issues/1847)) adds held StreamElements tips to
the list and their Reject. Revision 3 (#1847) adds their Accept with the choices of `settle`. Nothing
changes for Twitch. Revision 4 (#1847) adds interrupted first automatic credits of both providers to
the list and to Resume. Revision 5 (#1576) adds the Accept of a tip at the recorded rate in force.
Revision 6 ([#1967](https://github.com/Kernol12/subathon-bot-ai/issues/1967)) adds a rate by hand.
Revision 7 (#1986) adds the list of stopped credits. It also states §5 more exactly (#1992).
Revision 8 adds a preview of several decisions in one read (#1677).
Revision 9 (#2123) keeps a preview valid when only time passes.

## 1. Routes and access

The owner lists the Twitch contributions and the StreamElements tips that the server holds,
previews one, accepts or rejects it and closes an attempt that was cut off. A held contribution
credits nothing until its Accept. The Accept of a tip carries the choices in §2. The list also shows
a contribution whose first automatic credit was cut off. It needs a Resume and no Accept (§5).
The owner can also list support whose automatic credit stopped with no credit made (#1986).

| Route | Request | 200 body |
| --- | --- | --- |
| POST `/api/v1/review/list` | [ReviewListRequest](../../schemas/http/api-v1/examples/review-list-request.json) | [ReviewList](../../schemas/http/api-v1/examples/review-list.json) |
| POST `/api/v1/review/preview` | [ReviewPreviewRequest](../../schemas/http/api-v1/examples/review-preview-request.json) | [ReviewPreview](../../schemas/http/api-v1/examples/review-preview.json) |
| POST `/api/v1/review/decision` | [ReviewDecisionRequest](../../schemas/http/api-v1/examples/review-decision-request.json) | [ReviewDecision](../../schemas/http/api-v1/examples/review-decision-applied.json) |
| POST `/api/v1/review/resume` | [ReviewResumeRequest](../../schemas/http/api-v1/examples/review-resume-request.json) | [ReviewResumed](../../schemas/http/api-v1/examples/review-resumed.json) |
| POST `/api/v1/review/previews` | `ReviewPreviewsRequest` | `ReviewPreviews` |

Import [HTTP API v1](http-api-v1.md) §§1–6 and the protected POST envelope. Register
`api.contribution-review.v1` in the order of [HTTP API v1](http-api-v1.md) and advertise it only with the verified edge.
Use DesktopAccountSession or BrowserAccountSession. The limits of the shipped listener are those of
[setup status](http-api-setup-status-v1.md). There is no fresh authentication and no query.

Only the current enrolled owner may use the routes. Session and owner are checked again in the
transaction of every read and write, also on a retry. Rights for other reviewers follow with
[#424](https://github.com/Kernol12/subathon-bot-ai/issues/424).

## 2. Values

All bodies are closed and every member is required, `tip` only in the row of a tip, `automatic` only
in an interrupted automatic row, `settle` and a rate by hand only where a choice applies and
`conversion` only as §3 says. Integers are canonical decimal strings, opaque bytes lowercase hex pairs.

| Member | Value |
| --- | --- |
| `contribution_id` | Unsigned 64-bit. "0" is the first contribution of an installation |
| `receipt_id` | Unsigned 64-bit from "1". It names the contribution together with `contribution_id` |
| `intent` | `accept` or `reject` |
| `operation_id` | 1 to 113 bytes, so 2 to 226 hex characters |
| `reason` | Text of 1 to 256 bytes in UTF-8. JSON Schema counts characters, the server counts bytes |
| `expected_revision` | The 64 hex characters of a `ready` preview with the same pair and intent |
| `unit` | "U" and a number from 1 to 4294967295 without leading zeros, from the list |
| `settle` | The choices of the owner for a tip, below |
| `use_recorded_rate` in `settle` | For an Accept only, append `use_recorded_rate` once after any `paused` and `accept_labelled_completion` in `settle`, in both requests. It asks to value a tip held for `missing_rate` or `valuation_unresolved` at the verified rate in force now. No choice is implied. The list keeps the reasons of the receipt. An unsuccessful Accept settles nothing. |
| `manual_rate`, `manual_inverse_rate` | Only for Accept, send the same optional choice in preview and decision. Choose at most one of `use_recorded_rate` in `settle`, `manual_rate` or `manual_inverse_rate`. The last two are separate top-level strings. Their presence makes the choice. `manual_rate` gives server file currency units for one unit of the listed currency. `manual_inverse_rate` gives listed currency units for one unit of the server file currency. Keep any pause and completion choices in their existing order. The list is unchanged. |
| Their text | Supply a strictly positive ASCII JSON number as text, preserving its decoded spelling, including trailing zeros and exponent. Allow at most 512 bytes, 256 mantissa digits and an absolute explicit exponent of 256. Within scan limits an invalid value, competing choices or a choice outside Accept gives 400 `invalid_primitive`. The scan and request limits of §6 still apply. |

Only Accept preview and decision may include `settle`. It is a nonempty JSON array containing
`paused` for a pause at receipt, then `accept_labelled_completion` for confirmed completion under
`require_settlement_review` with unverified refund coverage. Send exactly the applicable choices once
in that order in both requests. Omission means no choices. Twitch needs none. A completion that the
owner accepts stays labelled as reported by the provider with unverified refund coverage.

Send exactly one member to POST `/api/v1/review/list`. Send `after_receipt_id` for the ordinary list
or `stopped_after_receipt_id` for stopped credits. Each is null for the first page, otherwise a
receipt ID. An older server refuses the new member with 400 `invalid_primitive`. Never interpret that
refusal as an empty list.

## 3. List and preview

**List.** `after_receipt_id` is null for the first page, else a receipt id. The ordinary list has 0 to 16
`items` with rising receipts and `next_after_receipt_id`: the last receipt when more follow, else
null. Only whole rows within 65,536 bytes are sent, so a page can be shorter.

| Member of a row | Value |
| --- | --- |
| `kind` | `cheer`, `gift_bundle`, `new_subscription`, `reported_resub` or `tip` |
| `amount` | Bits or number of gifts. Null for both subscription kinds and for a tip |
| `arrival_utc_ms` | When the server received it. The provider's own time is not shown |
| `supporter_name` | The name as shown at arrival, null if anonymous |
| `needs_resume`, `resume_unit` | true and the open unit of an attempt that was cut off, else false and null |
| `automatic` | Only an interrupted automatic row includes `automatic`, always `true`, with `needs_resume:true` and its numbered `resume_unit`. Resume lets the server credit it by itself; no preview and no Accept follows |
| `tip` | The object below. Only in the row of a tip |

| Member of `tip` | Value |
| --- | --- |
| `amount` | The positive amount as text, spelled as it was received, at most 512 bytes |
| `currency` | The code as it was received |
| `settlement_reason` | `refund_coverage_unverified`: the provider reports the payment as completed, but refunds are not covered. `unclassified`: that is not known either |
| `reasons` | Every reason that holds the tip, each once, in the order below. `[]` exactly when `automatic` is present, else at least one |

| Reason | Cause |
| --- | --- |
| `evidence_review_required` | The status is absent or not `success` |
| `settlement_review_required` | The settlement is open and not accepted automatically |
| `settlement_record_only` | The server file only records tips |
| `missing_rate` | The rates at the receipt had no pair to the server file currency |
| `valuation_unresolved` | The rates at the receipt could not be used |
| `paused` | The timer was paused by hand at the receipt. It stays after the pause |
| `repeated_payment_reference` | An earlier tip of the same channel has this transaction |

A stored open review with neither of the last two causes is damaged history. The reasons are those
of the receipt. Today's rates and settings change none of them, and the transaction itself is not
shown. A tip above the decimal limits has no receipt and no row, and one that was recorded before
tips could count has no row either.

**Stopped credits.** The second answer has exactly `stopped` and `next_after_receipt_id`. Inspect up to
16 pending automatic originals after the cursor in rising receipt order. Return only their known stops
in that order. If more candidates follow, the next cursor is the last receipt inspected, even for an
empty array. Continue until null and start again to see earlier changes. Each page is one read of the
current state and fits in 65,536 bytes.

Each stopped row has exactly `contribution_id`, `receipt_id`, `provider` (`twitch` or
`streamelements`) and `reason`. The pair uses §2. The server has proved that this original has no
credit and no open attempt. A missing row proves neither success nor failure. An ordinary review, an
interrupted attempt and a pending automatic retry are not stops.

`no_root_capture` means the server cannot resolve the saved arrival for credit. `capacity` means the
server had no room for it. `conflict` means the host classified a conflict and `begin_unavailable`
means it could not begin. `paused` means a pause stopped the credit after receipt. `writer_rollback`
means the retry allowance ran out without a commit. The underlying cause may be unknown. Never infer
overflow or fault by a provider.

The saved inputs and any attempts and closures survive a restart. The host does not save the stop
reason. After a restart the server checks the inputs again and may try the credit again. The end of
the last pause releases a pause stop. `no_root_capture` ends when the arrival can be resolved. Every
other stop lasts until a restart. Listing never releases anything.

**Preview.** Nothing is written. The body repeats the pair and `intent`. The preview shows what
an Accept would credit now. Passing time alone does not invalidate it. A manual correction that
changes only the main time does not either. An Accept repays debt first and adds the time that fits
when it runs. The time added and the time lost to the cap can differ from the preview. If the timer
has finished, the Accept returns `finished` without credit.

| `status` | Meaning | `blockers` | `award` | `expected_revision` |
| --- | --- | --- | --- | --- |
| `ready` | The decision is possible now | None for an Accept. For a Reject, the reasons that would hold an Accept | What an Accept credits now, null if unknown | Set |
| `held` | Another reason holds it | At least one | null | null |
| `finished` | The timer has ended, only for an Accept | At least `finished` | null | null |
| `needs_resume` | An attempt is open, §5 | null | null | null |
| `unsupported` | The server cannot calculate the credit, or `settle` lacks the pause or has a choice that does not apply | null | null | null |

`blockers` are named in this order: `evidence`, `valuation`, `settlement`, `recovery`, `ordinary`,
`financial`, `repeated_payment`, `author_use`, `author_grant`, `authority_unavailable`, `capacity`,
`numeric`, `finished`. `award` has the time added, the debt repaid and the time lost to the cap in
milliseconds, the micro-points for `track_ref`, and 0 to 64 `crossings` of milestones. It is not
credited by a Reject. The body has the same members for a tip, and `blockers` keep the names above:
the reasons in the row are not repeated there.

A remaining blocker gives `held`. Otherwise missing pause consent or an extra choice gives
`unsupported` before revision comparison. Without its choice an open completion stays `held` with
`settlement`. An unknown, duplicate, reversed, empty or ill-typed list or one outside Accept is
`invalid_primitive` within scan limits.

| Rate choice | Rule |
| --- | --- |
| `conversion` | Only a `ready` preview with a rate choice includes `conversion`. With `use_recorded_rate` it has `currency` (three uppercase letters of the server file), `rate` (file currency units per unit of the listed currency), `value` (the original amount times that rate) and `sources`. Both numbers have exactly `numerator` and `denominator`, coprime positive decimal integer strings without leading zeros. Each component has at most 2,467 digits and 8,192 bits for the rate or 2,979 digits for the value. |
| `sources` | `sources` lists each distinct source and day once in order from the tip to the file currency along a shortest path of active constraints, using stored constraint order to break ties. Each of the 1 to 18 objects has `kind` (`fetched`, `pinned` or `temporary`), `provider_ref` (1 to 256 bytes as lowercase hex for fetched, otherwise null) and `day` (the verified source date YYYY-MM-DD or null if unknown). A pin or temporary override has no source day. Never substitute a fetch, publication or decision date. Every object is closed and every nested member is required. The whole body stays within 65,536 bytes. |
| By hand | For either `missing_rate` or `valuation_unresolved`, a manual choice uses only that pair, even if a recorded rate exists. A ready manual preview includes `conversion` with the same `currency`, `rate` and `value` as defined for a recorded conversion. In place of `sources` it echoes exactly the chosen member name and decimal spelling. The rate always runs from the listed currency to the file currency. The value is the exact product. No other preview gains a conversion. |
| By hand, refused or changed | An inapplicable choice, including equal currencies, gives `unsupported` after blockers. An unrepresentable valuation stays `held` on `valuation`. A numerical effect overflow stays `held` on `numeric`. An unsuccessful Accept saves no resolution. An otherwise ready change of method, spelling, direction, pair, rate or value invalidates the preview even for equal awards. Unrelated table changes do not invalidate a manual choice. A changed entry on a decided key gives 409 `conflict`. |
| Without a recorded value | For either valuation hold, omitting the choice, lacking a pair in a valid table or exceeding the exact valuation bounds keeps valuation blocked. The result is `held` with `valuation` and any other remaining blockers, null award and revision. A choice that does not apply gives `unsupported` after blockers. Damaged or unreadable history gives 503 `unavailable`. The existing order of refusals applies. An otherwise ready decision with a changed table, source, day, rate or value gives 409 `conflict` even for equal effects. The owner must preview again. |
| Later | Only explicit acceptance can add a valuation to a held tip later. No other hold is lifted without its own consent. Resume of an interrupted Accept only closes the attempt. A repeat of a committed decision uses its stored result even after rates change. |

The list and the preview are reads by POST. They have no `operation_id`, no 409 and only 503
`unavailable`.

## 3a. Preview several

Require `api.review-previews.v1` for this route. Offer it only alongside `api.contribution-review.v1` in ordinary service with the verified edge. The protected read by POST uses §§1–3 and 6. Only the current enrolled owner may preview or receive the result. There is no query, fresh authentication, operation ID or 409.

Send only `items`, an array of one to five `ReviewPreviewRequest` objects. Each names its own intent and choices. Accept and Reject may be mixed. Require distinct contribution IDs and distinct receipt IDs. Check the whole body first. Within scan limits, an empty list, more than five rows or a repeated ID gives 400 `invalid_primitive`. The whole request including headers must fit in 4,096 bytes.

Simulate at one clock reading in ascending unsigned receipt ID order, as in [contribution review](contribution-review-writer-v1.md). A `ready` Accept changes the projected timer, debt, score and completed milestones for the following rows. A `ready` Reject shows the credit it would suppress when known. It changes nothing for later rows. No other row advances the projection. Nothing is stored.

A 200 body contains only `items`, one result per request item in ascending receipt ID order. Use `ReviewPreview` from §3. A pair that does not exist or is already decided, an interrupted automatic credit, damage or an uncertain read fails the whole request as in §6. The client then reads the list again.

A missing required rate choice leaves an Accept `held` with `valuation`. Use exactly the conversion and choice rules of §3. Return no rows on failure. If the complete body exceeds 65,536 bytes or the writer cannot finish the read, return 503 `unavailable`. The client can request fewer rows and must show the new preview.

Each `ready` revision is for its own §4 decision in the state projected for that row. Passing time alone does not invalidate these revisions, even at the maximum. Each Accept uses the clock and cap when it runs, as in §3. A change to another fact bound by the revision still requires a new preview. Show the ordered results and affected milestones before confirmation. Use the same pair, intent, choices and revision for each confirmed ready decision, in order, with a separate operation ID and reason. A changed selection or choice needs a new preview. On an unexpected result stop, reconcile that decision under §6 and preview the remaining selection again. There is no group commit or group retry.

## 4. Decision

The client sends the pair, `intent`, a new `operation_id`, the `expected_revision` of its preview
and `reason`. A decided contribution answers `applied` with the four totals in `actual`, or
`rejected` with `actual` null. A Reject is final and credits nothing. A tip with a
repeated transaction cannot be rejected and stays `held`. Totals are those of the credit itself; all
are "0" when no rule matched.

A contribution that cannot be decided now answers 200 with `status` `held`, `finished`,
`needs_resume` or `unsupported` and `blockers` as in §3, without `operation_id` and `actual`.
No decision and no credit is stored, and the `operation_id` stays free. `needs_resume` means that an
Accept was cut off and its unit is still open, §5. If this request itself left the unit open, the
five routes answer 503 `unavailable` until a restart, as without a rule host (§6), and Resume works
after it.

The exact repeat of a decided request returns the first result, also after a restart or later
credits. The same `operation_id` with any other member changed gives 409, also another choice. The
server authorizes and verifies a stored decision and compares the full request before any fresh
trial. When two operations meet, the first one decides and the other gets 409.

## 5. Resume

An Accept that was cut off leaves an open unit. Resume closes only the named attempt, without a
credit and without a decision, and requires a new preview and Accept. While the reviewed pair remains
held, an exact repeat of a verified Resume answers 200. A different operation on that unit or a wrong
unit gives 409.

A first automatic credit that was cut off leaves an open unit too. The server never repeats it by
itself, also not after a restart or a pause. Its Resume permits one new attempt, which the server
makes at its next turn under its usual checks. Before credit, an acknowledged closure or exact repeat
returns 200 `resumed`. This confirms only the release for another attempt, and a pause delays the
credit until the pause ends. A client that does not understand `automatic` must offer no Resume.
For a verified automatic pair, an exact repeat on a resumed unit gives 200 and a different operation
on it gives 409. Otherwise a wrong unit gives 409 while an attempt is open and 503 when none is open.
A pair that cannot be verified gives 503. After credit every Resume gives 503 `unavailable` and the
row is gone. A known failure offers no Resume. Only the separate list shows the stop while it lasts.

## 6. Failures

| Condition | Reply |
| --- | --- |
| No valid JSON text | 400 `invalid_encoding` or `invalid_json` |
| Missing, additional or wrong member, a value outside its bounds, an invalid `settle` or an invalid rate by hand | 400 `invalid_primitive` |
| A string above the bounds of the body scan | 413 `resource_limit` |
| Whole request above 4,096 bytes | 431 `resource_limit` |
| No session, or an expired or revoked one, also on a retry | 401 `not_authorized` with the Bearer challenge |
| Origin or CSRF refused | 403 `not_authorized` |
| Any account but the enrolled owner, for every pair, stored or not | 403 `not_authorized` |
| Outdated preview, also of the chosen rate | 409 `conflict` |
| The operation belongs to another request | 409 `conflict` |
| Another operation decided this pair, and its stored record is verified | 409 `conflict` |
| Wrong unit or operation as specified in §5 | 409 `conflict` |
| No running rule host with a Twitch setup or a StreamElements channel, then for every request that passes the checks of the transport | 503 `unavailable` |
| Busy, or a changed pin | 503 `unavailable` |
| The owner names a pair that does not exist, or one already decided for a preview or a Resume | 503 `unavailable` |
| Preview or decision of an interrupted automatic credit, or a Resume without an open or resumed attempt of it as specified in §5 | 503 `unavailable` |
| A Resume that is known to be rolled back | 503 `unavailable`, and the unit stays open |
| A first row above 65,536 bytes, damaged or unclear history | 503 `unavailable` |
| A failed read after a credit | 503 `unavailable` |
| The outcome of a decision or Resume is unknown | 503 `outcome_unknown`, then 503 `unavailable` until a restart |

The body scan allows 512 decoded bytes for each string and 1,024 bytes for its JSON text, 4,096 for
that of `reason`. So 257 bytes of `operation_id` or 513 bytes of `reason` give 413.

**Without a rule host.** The transport checks the session first, so a missing or ended session gets
401 here too. The 503 comes before the owner check, so every signed-in account gets it. It says
nothing about a contribution or whether the account is the owner.

**Connection.** No provider has to be connected, and the server waits for none. The routes use the
rule host that the program's intake runs for Twitch or StreamElements and never start one. A lost
connection between client and server changes nothing in the server.

**Retry.** 503 never proves a rollback: a credit can be stored although the answer is 503. For
Accept and Reject the client keeps the `operation_id` and repeats the same request. For Resume the
client discards the request and never retries it. After 200, 409, 503 or a lost or unreadable reply it
reads the list once from the start, on reconnection if necessary. Only another confirmation on a
listed attempt starts a new Resume with a new `operation_id`. The server does not queue a request
that meets other work.

**Stopped credits.** An unproved pair, unreadable history or exhausted read budget gives 503
`unavailable` for the entire page.

**Limits.** An open automatic U4294967295 has no successor. Its ordinary list page and Resume are
unavailable. A reviewed unit already stored at this number remains readable and closable. C15
establishes no general maximum. Reading 4,097 attempts and 4,096 closures in full needs 8,193 rows
against 8,192. The three permission checks in the deciding transaction of Resume with 1,400 short
graph rows need at least 4,200 statements against 4,096. General selection remains with #1625.

**Changed by hand.** If both the root and receipt of an open attempt are changed by hand, the ordinary
list can miss it and automatic credit can proceed without Resume. Deleting the attempt can have the
same effect. The attempt itself credits nothing.

## 7. Examples of tips

File M, the rates F and G and the cases T of [live tips](streamelements-live-tips-v1.md) §8. Tip A is
the pair (0, 1): Viewer, 4.20 EUR, arrival 1000, `refund_coverage_unverified`, no open attempt. A
Reject below is its preview.

| ID | Given | Expected |
| --- | --- | --- |
| K01 | A Cheer of 250 Bits during a pause, then T07 | Two rows: (0, 1) `cheer` "250" and (1, 2) `tip` with `settlement_review_required` |
| K02 | T07 | Tip A with `settlement_review_required`. Reject `ready`, blockers `settlement`, no award |
| K03 | T08 | "4.20" USD, `unclassified`, five reasons: evidence, settlement review, record only, missing rate, paused. Reject `ready`, blockers `evidence`, `valuation`, `settlement`, no award |
| K04 | T38 | "5.04" USD with `valuation_unresolved` only. Reject `ready`, blockers `valuation`, no award |
| K05 | T10 | Only (1, 2) with `repeated_payment_reference`. Preview and Reject `held`, blockers `repeated_payment` |
| K06 | T05, the new tip during a pause | Only (0, 2) with `paused`. The old entry stays as it is |
| K07 | A tip of 600 digits, then T07 | Only tip A. The first has no receipt |
| K08 | T07, another account, then the owner | 403 for all four routes and any pair, then tip A |
| K09 | T07, a Reject with operation 72, its repeat, a restart, the repeat, the same tip again | Three times `rejected`, one stored decision, an empty list. Another reason or operation: 409 |
| K10 | A tip during a pause, its Reject previewed, the pause ended | The old revision gives 409 twice, a new one rejects once |
| K11 | 17 tips of 5.04 USD during a pause, the 29 rates of T37, then G | 16 rows and next "16", then 17 and null, each "5.04" USD with `paused`. Reject for 17 `ready` without blockers: 2,000 ms added, 0 repaid, 3,000 lost, 2,500,000 micro-points, m1 and m2 |
| K12 | A tip during a pause, Accept without `settle` and with the revision of its Reject, Resume of U1 | `unsupported` without blockers, 409, and the tip stays listed |
| K13 | A tip during a pause whose stored transaction key is lost | 503 `unavailable` for list, preview and Reject |
| K14 (x4) | T07, listed. Then one stored value is changed while the server is stopped: (a) the evidence of its support observation becomes unknown, (b) the amount of its first attempt becomes 9.00, (c) that attempt becomes a conflict, (d) after T01 instead, with an empty list, the transaction key of its credited tip becomes that of a new tip, which then arrives and is held | 503 `unavailable` for list, preview and Reject, and no write. In (d) for the new tip, and the credit of T01 stands once |
| K15 | A tip of 600 digits, then a tip with the same transaction | Only the second, (0, 1), with `repeated_payment_reference`. Preview `held`, blockers `repeated_payment` |

The Accept of a tip. [P] is `["paused"]`, [S] is `["accept_labelled_completion"]` and [P,S] is both.
"Counts" means `applied` for operation 61 with 2,000 ms added, 0 repaid, 3,000 lost and 2,500,000
micro-points, m1 and m2, and then an empty list. Reads and pre-attempt refusals write nothing.

| ID | Given | Expected |
| --- | --- | --- |
| B01 | A tip during a pause that lasts, [P], also spelled with escapes and spaces | Counts, and the pause stays |
| B02 | T07, [S] | Counts. The current contribution and its credit keep the choice, operation 61 and account A, the receipt does not |
| B03 | T07 during a pause that then ends, [P,S] | Counts, as B02 |
| B04, B05 | B03 with [P], then with [S] | `held` with `settlement`; `unsupported` |
| B06 | B02 without `settle` | `held` with `settlement` |
| B07 | B01 with [P,S] | `unsupported` |
| B08–B14 | An unknown name, [P,P], [S,P], an empty list, a text, [P,S,P], and [P] with a Reject | 400 `invalid_primitive` for preview and decision |
| B15, B16 (x4) | T09 and T38: alone, paused with [P], each also under `require_settlement_review` with [S] and [P,S] | `held` with `valuation` |
| B17 (x2) | T07 under `record_only`, alone and paused, also with [S] and [P,S] | `held` with `settlement` |
| B18 (x4) | T10 alone and paused with [P], K15 under `require_settlement_review` with [S] and [P,S] | `held` with `repeated_payment`. The Reject too; under `require_settlement_review` it also names the open `settlement` |
| B19 (x2) | T06, alone and paused, also with [S] and [P,S] | `held` with `evidence` and `settlement`. The Reject still decides |
| B20 | T08 with the pause still in force and [P,S] | `held` with `evidence`, `valuation` and `settlement` |
| B21 | B03 whose reply is lost, its repeat, a restart, the repeat | The same totals. Only [P], another reason or another revision: 409. The same for B01 with [P,S] |
| B22 | Two previews of B02, then operations 61 and 62 | 61 counts, 62 gets 409 |
| B23 | B02, a restart, the same tip again, then another spelling of its amount | A retry and a conflict, no second credit |
| B24 | B03 cut off after its attempt is stored, a restart | 503, then `needs_resume` with U1. Resume of U2: 409. Resume of U1 answers `resumed`, also after a restart, and credits nothing. Another operation and the old revision: 409. A new preview counts once in U2, then Resume gives 503 |
| B25 | B03 fails before its COMMIT, and the server ends after closing U1 | 503. After a restart the same request counts once in U2 |
| B26 | B02 is cut off directly after its COMMIT | 503. After a restart its repeat counts once |
| B27 | The COMMIT of B03 is not acknowledged | 503 `outcome_unknown`, then 503 `unavailable`. After a restart its repeat counts once |
| B28 | T21 during a pause, a preview, then G | The same revision counts at 5/6 |
| B29 | B03 by another account, also with an open U1, after the credit and for a missing pair | 403 `not_authorized` |
| B30 | The Cheer of K01 with [P], then without `settle` | `unsupported`, then `applied` with four times "0", because no rule matches |
| B31 | B01 with the revision of its Reject, then with one from before the end of the pause | 409 twice. A new preview counts |
| B32 | T21 during a pause under `require_settlement_review`, 31 actions of 1 ms and one of 64 points, 64 goals, the longest values, cut off and closed first | 31 ms added, 0 lost, 64,000,000 micro-points and 64 crossings, once. Measured below |
| B33 | B02, then another actor in the stored choice, then neither choice, decision reference nor actor there | Each repeat gives 503 `unavailable`. The credit stands once |
| B34, B35 | T07 as in K14: the review of its support observation becomes open, or its entry names an activity | 503 `unavailable` for list, preview and Reject |
| B36 | K15, then another account of the stored tip of 600 digits | 503 `unavailable` for list, preview and Reject |
| B37 | B03, then the stored pause of its receipt is removed | [P,S] and [S] with the same revision give 503 `unavailable`. The credit stands once |
| B38 (x2) | B02, then its stored settlement is changed: automatic acceptance without a choice, or another policy reference | The repeat with [S] and the one without `settle` give 503 `unavailable`. The credit stands once |
| B39 | B02 with a rule description of 4,096 characters | Counts once, also after a restart |
| B40 (x2) | The rule description of B39, without a review: a Cheer of 250 Bits for 5,000 ms and no cap, and T01 | Credited at once and once, also after a restart: 85,000 ms, and the totals of T01 |
| B41 | T57 with a later sync of 0.90 USD instead of G, then a preview and [P] | Counts, compared at F: 5.04 USD. The later rate would give 3.78 and no match. The root keeps exactly F, also after a restart and the repeat |

An interrupted first automatic credit. Its row is `automatic` with U1 and a tip has `reasons` `[]`.
Operation 72 resumes U1 unless a row says otherwise. "Once" means the totals of T01 in U2 without a
decision of the owner, also after a restart, then no row and 503 for every Resume.

| ID | Given | Expected |
| --- | --- | --- |
| C01 | A Cheer of 250 Bits for 5,000 ms, cut off, a restart, the Cheer again, then Resume | Listed as `cheer` "250", also after the repeat. Then 85,000 ms once in U2, also after a restart and another repeat |
| C02 | T16, two restarts, a pause that ends, then Resume and the same tip again | Neither credits it. Tip A is listed. Then once, and the repeat is a retry |
| C03 | The COMMIT of the attempt itself is not acknowledged, a restart | Tip A is listed. Resume, then once |
| C04 | T17, a restart, Resume with operations 72 and 73 | T01 once in U1 and no closure. An empty list and 503 |
| C05 | The stored U1 becomes U2 | 503 `unavailable` for the list and for Resume of U1 and U2, no write |
| C06 | Operations 72 and 73, then 72 again before the next turn. Before them 72 meets other work | 503 for the first. Then 200, 409 and 200, one closure, then once |
| C07 | The COMMIT of the closure is not acknowledged | 503 `outcome_unknown`, then 503 `unavailable`. After a restart once |
| C08 | The closure is rolled back, a restart | 503 `unavailable`, and tip A is still listed. Another Resume, then once |
| C09 | Resume of U2 and of the pair (9, 9), preview and decision of both intents, another account | 409 for U2, 503 for the others, 403 for the other account, also after the credit. U1 still resumes, then once |
| C13 | A tip during a pause between two interrupted ones, Resume of the third | Three rows, the second with `paused` and without `automatic`. The third counts once, the others stay |
| C15 | 17 interrupted tips of 5.04 USD, the 29 rates of T37, Resume of the last with 113 bytes | 16 rows and next "16", then 17 and null. 17 counts once at 5/6, then 16 rows and null |
| C17 | T40 | An empty list, 503 for Resume, no new closure |
| C18 | U1 names another valid receipt | No credit or closure. The ordinary list and Resume for U1 or U2 give 503 |
| C19 | U1 names an unused root | No credit or closure. The ordinary list and Resume for U1 or U2 give 503 |

Stopped credits. A row is (0, 1) with its provider and the reason named, next is null, the ordinary list
is empty and Resume of U1 gives 503. "Both" is a Cheer and a tip. "Once" is as above, in the unit named.

| ID | Given | Expected |
| --- | --- | --- |
| N01, N02 | A Cheer without its author, also after a restart. A tip without its author | `no_root_capture` and no attempt |
| N03 | Both, with no room in the rule host, then a restart with room | `capacity` and no attempt, then once in U1 |
| N04 | Both, the attempt cannot be stored twice, then a restart | No row after the first time, then `writer_rollback`, then once in U1 |
| N05 | Both, the first unit conflicts | `conflict`, U1 closed and no U2. A disputed value is not shown |
| N06 | Both, received while running, then a pause before the credit, its end and a restart | `paused` with U1 and U2 closed, then once in U3 and no row |
| N07 | A Cheer that asks for 2^63 ms, then a pause that ends | `writer_rollback`, U1 and U2 closed, also after the pause |
| N08 | 16 interrupted tips, a 17th stopped by a pause and an 18th during it | No row and next "16", then (16, 17) `paused` and null. The ordinary list has 1–16, then only 18. Another account: 403 |
| N09 | Both members, none, a number, "0", "01" or another member | 400 `invalid_primitive` |
| N10 | The stored U1 of an interrupted tip becomes U2, a restart | 503 `unavailable`, no write |
| N11 | 17 Cheers stopped by a pause | Receipts 1–16 `paused` and next "16", then 17 and null |
| N12 | A tip held as `paused`, then its stored intake phase becomes that of an automatic credit | An empty page, then 503 `unavailable`, no write |
| N13 | The Cheer of N01, then the stored arrival time of its intake entry changes | `no_root_capture`, then 503 `unavailable`, no write |

**Measured for B32.** Only this combination and its permission graph, which every action loads again.
It is no maximum for other stores. Access alone took 26 statements, 28 result rows, 1,740 bytes in and
10,572 bytes out, each of the two empty lists after the credit 27, 28, 1,809 and 10,572. The longest
SQL text of the first list, 8,804 bytes, includes setup before it. The next identical list had 3,261.
A local probe that is used again must be reset when a measurement starts.
