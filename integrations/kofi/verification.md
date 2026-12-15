# Ko-fi webhook comparison · #378

The [Ko-fi webhook page][K] (owner-redacted text, 15 Dec 2026) settles the
verification mechanism and retry identity under [378.s5][S]. This comparison
implements [378.s4][P]. The page describes HTTPS delivery by POST. Return 200
only after proof of a matching durable receipt or retry. A non-200 response
can cause another delivery with the same message ID.

## Comparison with the official text

The middle column reports what the page establishes. The last column separates
our acceptance policy from the earlier [APIs.io model][A]. Each warning applies
only to the unresolved claim in that row.

| ID | Official text or visible example | Disposition |
| --- | --- | --- |
| K1 | The receiving instructions specify `application/x-www-form-urlencoded`. | Confirmed. Locally accept the bare media type case-insensitively. |
| K2 | The form field `data` contains JSON. Examples show object members. | Locally require one field and one object. Exclusivity of the field is **unverified, third-party, not confirmed by Ko-fi** ([APIs.io][A], 2026-12-14). |
| K3 | Every request carries a plaintext token. The examples show the string field `verification_token`. | Confirmed mechanism. Require an exact match with the token for the trusted server scope before intake. No payment confirmation follows. |
| K4 | Retry instructions reuse `message_id`. Examples show a string. | Require a nonempty opaque ID scoped by API-006. Universal presence and uniqueness are **unverified, third-party, not confirmed by Ko-fi** ([APIs.io][A], 2026-12-14). |
| K5 | Examples show `timestamp` as a UTC string. | Preserve accepted source milliseconds with unreliable quality. Mandatory presence and payment-time meaning are **unverified, third-party, not confirmed by Ko-fi** ([APIs.io][A], 2026-12-14). |
| K6 | Prose lists Tip, Subscription, Commission and Shop Order. The single-tip example uses Donation. | Accept both tip labels. Preserve each exact `type` as a receipt fact, so changing it conflicts for the same scoped ID. Mandatory presence and a closed provider enumeration are **unverified, third-party, not confirmed by Ko-fi** ([APIs.io][A], 2026-12-14). |
| K7 | Examples show `amount` as a string. | Preserve exact spelling. Requiredness and a general decimal grammar are **unverified, third-party, not confirmed by Ko-fi** ([APIs.io][A], 2026-12-14). |
| K8 | Examples show a string `currency`. | Preserve spelling. Requiredness and ISO 4217 registration are **unverified, third-party, not confirmed by Ko-fi** ([APIs.io][A], 2026-12-14). |
| K9 | Examples show a string `kofi_transaction_id`. | Keep only a reported payment reference. Requiredness, uniqueness and reliable transaction linkage are **unverified, third-party, not confirmed by Ko-fi** ([APIs.io][A], 2026-12-14). |
| K10 | The page requires hiding the message when `is_public` is false. Examples show booleans. | Preserve the reported flag, leave absence unknown and discard all messages. Optionality is **unverified, third-party, not confirmed by Ko-fi** ([APIs.io][A], 2026-12-14). No flag grants publication permission. |

## Local policy and limits

- Use a server-selected scope and compare decoded bytes without trimming or
  case folding. Reject unavailable configuration, missing or ambiguous input,
  duplicate decoded names at any depth and mismatches before intake.
- Require a literal form key and strict escapes. Allow ASCII letters, digits
  and `*-._~` in the encoded value. Decode plus as space. Limit the body to
  256 KiB and UTF-8 JSON to depth 16, 4096 values, 512 entries per collection
  and 256 bytes per key. Ignore unrelated fields.
- Require K3–K9 strings with 1–4096 bytes and no NUL. Accept UTC timestamps
  ending in Z with zero or three fractional digits, unsigned decimal notation
  without exponents within the shared parser limits and three uppercase ASCII
  currency letters. These are conservative input checks.
- The subscription flags describe monthly and first payments respectively
  ([page][K], lines 50–53). Preserve the subscription category without deriving
  a tier or renewal history. The page describes shop item details (lines 54–56),
  but the shop example cuts off before them. Every example has an unseen tail.
  Infer nothing from these omissions. Keep shop and commission types distinct.
- No message, name, token or raw payload enters the receipt. Payment evidence
  stays unknown. Without verified overlap evidence the item remains audit-only.

## Remaining gates

Side merge requires the corrections, both acceptance criteria, independent
re-review, refreshed checks on the exact merge candidate and the ordinary
merge gates. #380 awaits that verified merge. The offline component does not
activate a listener. Transport review, registration, production composition,
#381 and #382 remain separate.

[K]: https://ko-fi.com/manage/webhooks
[A]: https://apis.io/asyncapis/ko-fi/ko-fi-asyncapi/
[S]: https://github.com/Kernol12/subathon-bot-ai/issues/378#issuecomment-7726799486
[P]: https://github.com/Kernol12/subathon-bot-ai/issues/378#issuecomment-7716140415
