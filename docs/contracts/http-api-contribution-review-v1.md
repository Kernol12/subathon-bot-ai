# HTTP API — contribution review v1, revision 2

[#1330](https://github.com/Kernol12/subathon-bot-ai/issues/1330), specification v0.45 §§3, 5
and 10, decisions board.315, 1330.17, 1330.24 and 1330.25. Identity
`subathon.http-api.contribution-review.v1` in the
[api.v1 package](../../schemas/http/api-v1/manifest.json). The rules of a preview, a decision
and a Resume are in `server/include/subathon/server/reviewed_credit.hpp`. Revision 2
([#1847](https://github.com/Kernol12/subathon-bot-ai/issues/1847)) adds held StreamElements tips to
the list and their Reject. Nothing changes for Twitch.

## 1. Routes and access

The owner lists the Twitch contributions and the StreamElements tips that the server holds,
previews one, accepts or rejects it and closes an attempt that was cut off. A held contribution
credits nothing until its Accept. A tip can only be rejected: its Accept answers `unsupported` until
the revision that adds the Accept of a tip.

| Route | Request | 200 body |
| --- | --- | --- |
| POST `/api/v1/review/list` | [ReviewListRequest](../../schemas/http/api-v1/examples/review-list-request.json) | [ReviewList](../../schemas/http/api-v1/examples/review-list.json) |
| POST `/api/v1/review/preview` | [ReviewPreviewRequest](../../schemas/http/api-v1/examples/review-preview-request.json) | [ReviewPreview](../../schemas/http/api-v1/examples/review-preview.json) |
| POST `/api/v1/review/decision` | [ReviewDecisionRequest](../../schemas/http/api-v1/examples/review-decision-request.json) | [ReviewDecision](../../schemas/http/api-v1/examples/review-decision-applied.json) |
| POST `/api/v1/review/resume` | [ReviewResumeRequest](../../schemas/http/api-v1/examples/review-resume-request.json) | [ReviewResumed](../../schemas/http/api-v1/examples/review-resumed.json) |

Import [HTTP API v1](http-api-v1.md) §§1–6 and the protected POST envelope. Append
`api.contribution-review.v1` last in registry order and advertise it only with the verified edge.
Use DesktopAccountSession or BrowserAccountSession. The limits of the shipped listener are those of
[setup status](http-api-setup-status-v1.md). There is no fresh authentication and no query.

Only the current enrolled owner may use the routes. Session and owner are checked again in the
transaction of every read and write, also on a retry. Rights for other reviewers follow with
[#424](https://github.com/Kernol12/subathon-bot-ai/issues/424).

## 2. Values

All bodies are closed and every member is required, `tip` only in the row of a tip. Every integer is
a canonical decimal string, opaque bytes are lowercase hex with an even length.

| Member | Value |
| --- | --- |
| `contribution_id` | Unsigned 64-bit. "0" is the first contribution of an installation |
| `receipt_id` | Unsigned 64-bit from "1". It names the contribution together with `contribution_id` |
| `intent` | `accept` or `reject` |
| `operation_id` | 1 to 113 bytes, so 2 to 226 hex characters |
| `reason` | Text of 1 to 256 bytes in UTF-8. JSON Schema counts characters, the server counts bytes |
| `expected_revision` | The 64 hex characters of a `ready` preview with the same pair and intent |
| `unit` | "U" and a number from 1 to 4294967295 without leading zeros, from the list |

## 3. List and preview

**List.** `after_receipt_id` is null for the first page, else a receipt id. The body has 0 to 16
`items` with rising receipts and `next_after_receipt_id`: the last receipt when more follow, else
null. Only whole rows within 65,536 bytes are sent, so a page can be shorter.

| Member of a row | Value |
| --- | --- |
| `kind` | `cheer`, `gift_bundle`, `new_subscription`, `reported_resub` or `tip` |
| `amount` | Bits or number of gifts. Null for both subscription kinds and for a tip |
| `arrival_utc_ms` | When the server received it. The provider's own time is not shown |
| `supporter_name` | The name as shown at arrival, null if anonymous |
| `needs_resume`, `resume_unit` | true and the open unit of an attempt that was cut off, else false and null |
| `tip` | The object below. Only in the row of a tip |

| Member of `tip` | Value |
| --- | --- |
| `amount` | The positive amount as text, spelled as it was received, at most 512 bytes |
| `currency` | The code as it was received |
| `settlement_reason` | `refund_coverage_unverified`: the provider reports the payment as completed, but refunds are not covered. `unclassified`: that is not known either |
| `reasons` | Every reason that holds the tip, each once and at least one, in the order below |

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

**Preview.** Nothing is written. The body repeats the pair and `intent`.

| `status` | Meaning | `blockers` | `award` | `expected_revision` |
| --- | --- | --- | --- | --- |
| `ready` | The decision is possible now | None for an Accept. For a Reject, the reasons that would hold an Accept | What an Accept credits now, null if unknown | Set |
| `held` | Another reason holds it | At least one | null | null |
| `finished` | The timer has ended, only for an Accept | At least `finished` | null | null |
| `needs_resume` | An attempt is open, §5 | null | null | null |
| `unsupported` | The server cannot calculate the credit, or it is the Accept of a tip | null | null | null |

`blockers` are named in this order: `evidence`, `valuation`, `settlement`, `recovery`, `ordinary`,
`financial`, `repeated_payment`, `author_use`, `author_grant`, `authority_unavailable`, `capacity`,
`numeric`, `finished`. `award` has the time added, the debt repaid and the time lost to the cap in
milliseconds, the micro-points for `track_ref`, and 0 to 64 `crossings` of milestones. It is not
credited by a Reject. The body has the same members for a tip, and `blockers` keep the names above:
the reasons in the row are not repeated there.

The list and the preview are reads by POST. They have no `operation_id`, no 409 and only 503
`unavailable`.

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
four routes answer 503 `unavailable` until a restart, as without a rule host (§6), and Resume works
after it.

The exact repeat of a decided request returns the first result, also after a restart or later
credits. The same `operation_id` with any other member changed gives 409. When two operations meet,
the first one decides and the other gets 409.

## 5. Resume

An Accept that was cut off leaves an open unit. Resume closes this unit without a credit and
without a decision. The client then needs a new preview. While the contribution is still held, the
exact repeat answers the same. Another operation on a closed unit, or a unit that is not the open
one, gives 409.

## 6. Failures

| Condition | Reply |
| --- | --- |
| No valid JSON text | 400 `invalid_encoding` or `invalid_json` |
| Missing, additional or wrong member, or a value outside its bounds | 400 `invalid_primitive` |
| A string above the bounds of the body scan | 413 `resource_limit` |
| Whole request above 4,096 bytes | 431 `resource_limit` |
| No session, or an expired or revoked one, also on a retry | 401 `not_authorized` with the Bearer challenge |
| Origin or CSRF refused | 403 `not_authorized` |
| Any account but the enrolled owner, for every pair, stored or not | 403 `not_authorized` |
| Outdated preview | 409 `conflict` |
| The operation belongs to another request | 409 `conflict` |
| Another operation decided this pair, and its stored record is verified | 409 `conflict` |
| Resume of a unit that is not open or was closed by another operation | 409 `conflict` |
| No running rule host with a Twitch setup or a StreamElements channel, then for every request that passes the checks of the transport | 503 `unavailable` |
| Busy, or a changed pin | 503 `unavailable` |
| The owner names a pair that does not exist, or one already decided for a preview or a Resume | 503 `unavailable` |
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

**Retry.** 503 never proves a rollback: a credit can be stored although the answer is 503. The
client keeps the `operation_id` and repeats the same request. The server does not queue a request
that meets other work.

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
| K12 | A tip during a pause, Accept with the revision of its Reject, Resume of U1 | `unsupported` without blockers, 409, and the tip stays listed |
| K13 | A tip during a pause whose stored transaction key is lost | 503 `unavailable` for list, preview and Reject |
| K14 (x4) | T07, listed. Then one stored value is changed while the server is stopped: (a) the evidence of its support observation becomes unknown, (b) the amount of its first attempt becomes 9.00, (c) that attempt becomes a conflict, (d) after T01 instead, with an empty list, the transaction key of its credited tip becomes that of a new tip, which then arrives and is held | 503 `unavailable` for list, preview and Reject, and no write. In (d) for the new tip, and the credit of T01 stands once |
| K15 | A tip of 600 digits, then a tip with the same transaction | Only the second, (0, 1), with `repeated_payment_reference`. Preview `held`, blockers `repeated_payment` |
