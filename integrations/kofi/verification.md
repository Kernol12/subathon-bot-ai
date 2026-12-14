# Ko-fi provisional verification comparison · #378

[Decision 378.s4](https://github.com/Kernol12/subathon-bot-ai/issues/378#issuecomment-7716140415)
keeps the authenticity criterion, merge and #380 on hold. Compare each row with the
owner's redacted official text. Record the evidence and correction per row and remove
the warning only where the official text settles the point. Keep the route inactive.

[Ko-fi's public guide](https://help.ko-fi.com/hc/en-us/articles/360004162298-Does-Ko-fi-have-an-API-or-webhook)
covers POST, the 200 acknowledgement and reuse of the message ID on retries.
The JSON location and representation of that ID still need comparison.

## Points awaiting official evidence

| ID | Check against official text | Evidence read | Status |
| --- | --- | --- | --- |
| K1 | Media type is `application/x-www-form-urlencoded`. | [APIs.io AsyncAPI][A] 2026-12-14 | unverified, third-party, not confirmed by Ko-fi |
| K2 | The form has one `data` value encoding a JSON object. | [APIs.io AsyncAPI][A] 2026-12-14 | unverified, third-party, not confirmed by Ko-fi |
| K3 | Required string `verification_token` must match the configured token. | [APIs.io AsyncAPI][A] 2026-12-14 | unverified, third-party, not confirmed by Ko-fi |
| K4 | Required string `message_id` identifies the message. | [APIs.io AsyncAPI][A] 2026-12-14 | unverified, third-party, not confirmed by Ko-fi |
| K5 | Required date-time string `timestamp` is payment time. | [APIs.io AsyncAPI][A] 2026-12-14 | unverified, third-party, not confirmed by Ko-fi |
| K6 | Required `type` string distinguishes Donation (tip), Subscription (membership), Shop Order and Commission. | [APIs.io AsyncAPI][A] 2026-12-14 | unverified, third-party, not confirmed by Ko-fi |
| K7 | Required `amount` is decimal text. | [APIs.io AsyncAPI][A] 2026-12-14 | unverified, third-party, not confirmed by Ko-fi |
| K8 | Required `currency` is an ISO 4217 string. | [APIs.io AsyncAPI][A] 2026-12-14 | unverified, third-party, not confirmed by Ko-fi |
| K9 | Required string `kofi_transaction_id` identifies the transaction. | [APIs.io AsyncAPI][A] 2026-12-14 | unverified, third-party, not confirmed by Ko-fi |
| K10 | Optional boolean `is_public` concerns the supporter's message. | [APIs.io AsyncAPI][A] 2026-12-14 | unverified, third-party, not confirmed by Ko-fi |

[A]: https://apis.io/asyncapis/ko-fi/ko-fi-asyncapi/

The [APIs.io overview](https://apis.io/apis/ko-fi/ko-fi-webhook/) presents the same
model. [Luzifer](https://luzifer.github.io/twitch-bot/modules/kofi/) and
[Streamer.bot](https://docs.streamer.bot/guide/integrations/ko-fi) describe setup.
These pages were read on 2026-12-14 and supply no independent wire validation.

## Local choices

- Explicit opt-in for synthetic inputs only. A trusted lookup borrows the configured
  bytes for the exact server-selected scope. An absent or empty result fails closed.
  Compare decoded bytes exactly, without trimming or case folding.
- Require a literal form key, no extra pairs, strict percent escapes and UTF-8 JSON.
  Allow literal ASCII letters, digits and `*-._~` in the value. Decode plus as space.
  Accept the bare media type case-insensitively. Reject duplicate decoded names at
  every depth. Ignore unrecognized members. Bound the body at 256 KiB and the JSON
  tree at depth 16, 4096 values, 512 entries per collection and 256 bytes per key.
- Require nonempty strings up to 4096 bytes without NUL. Preserve opaque identifiers
  and decimal spelling. Require unsigned decimal notation without an exponent,
  within the shared exact decimal parser's limits. Accept three
  uppercase ASCII currency letters without claiming registry membership. Accept
  UTC timestamps ending in Z with zero or three fractional digits.
  Unrepresentable inputs get no acknowledgement. Keep time quality unreliable.
- Use the transaction field name as a payment reference namespace. Use no verified
  activity link. Group shop and commission under other payment and reject unknown
  types. Keep missing visibility unknown. A message visibility flag grants no
  permission to publish an identity, amount or payload. Discard all free text.
  Payment evidence stays unknown and the delivery stays audit-only.
