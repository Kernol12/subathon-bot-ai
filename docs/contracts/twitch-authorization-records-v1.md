# Twitch authorization records (TWA1), revision 1 draft

[TWITCH-001 #333](https://github.com/Kernol12/subathon-bot-ai/issues/333), Tier A, contract stage,
[draft PR #960](https://github.com/Kernol12/subathon-bot-ai/pull/960) (contract r6, advisor decision 333.15).
This file freezes the persisted bytes of the Twitch authorization records. They are stored as values of the
[provider credential repository](server-credential-storage-v1.md) (#270), which encrypts each value and
owns scope, key and record framing. The [state contract](twitch-authorization-state-v1.md) owns the service
behaviour that writes these records.
Synthetic values only.

## Scope and slots

Each record is one #270 value with scope `{installation_ref, twitch, connector_ref, InstallationSubject,
slot}`. There is no other table, migration or plaintext copy.

| Slot | Kind | Holds |
| --- | --- | --- |
| `twitch.application` | `01` | client ID, client secret, application state |
| `twitch.app-token` | `02` | app access token from client credentials |
| `twitch.grant.broadcaster` | `03`, role `01` | broadcaster user grant |
| `twitch.grant.bot` | `03`, role `02` | bot user grant |

## Encoding

Integers are unsigned big-endian. `s16(n)` is a u16 byte count followed by exactly that many bytes. The count
is at most `n`. Each value starts with ASCII `TWA` and the version byte `01`, then the kind byte.

| Kind | Layout after `54 57 41 01` | Max bytes |
| --- | --- | --- |
| `01` application | `01` · state:u8 (`01` validated, `02` unverified) · client_id s16(256) ≥1 · client_secret s16(256) ≥1 | 522 |
| `02` app token | `02` · generation:u64 ≥1 · client_id s16(256) ≥1 · access_token s16(4096) ≥1 · expires_utc_ms:u64 | 4377 |
| `03` grant | `03` · role:u8 · state:u8 · reason:u8 · generation:u64 ≥1 · client_id s16(256) · user_id s16(256) · login s16(256) · access_token s16(4096) · refresh_token s16(4096) · expires_utc_ms:u64 · scope_count:u16 ≤64 · scope_count × s16(128) ≥1 | 17316 |

Grant tags: role `01` broadcaster, `02` bot. State `01` absent, `02` active, `03` reauthorization required,
`04` refresh in flight. Reason `00` none, `01` rejected, `02` application changed, `03` refresh uncertain.
`01` rejected means Twitch refused the token (a documented refresh 401 from any trigger, or an `invalid` validation
with no successful refresh), or a validation returned a 200 that does not match the stored grant.
All maxima are below #270's 65536-byte value bound.

## Grant rules

| State | reason | client_id, user_id, login | tokens | scopes | expires_utc_ms |
| --- | --- | --- | --- | --- | --- |
| `01` absent | `00` | empty | empty | 0 | 0 |
| `02` active | `00` | non-empty | non-empty | sorted, unique | any (0 = unknown) |
| `03` reauthorization required | `01`–`03` | non-empty | empty | 0 | 0 |
| `04` refresh in flight | `00` | non-empty | non-empty | sorted, unique | any (0 = unknown) |

- Scopes are sorted by unsigned bytewise comparison, and duplicates are not allowed.
- State `04` is the write-ahead marker of a refresh. It carries the generation and tokens of the `02` record it
  replaces. The live marker's refresh token is sent exactly once, by the refresh that follows it in the same
  process (state contract §5). A `04` found on load, or one whose send outcome this process cannot prove, is
  never leased or sent to any Twitch endpoint again (no refresh, validation or revocation). On load the role
  is `uncertain`, and the service rewrites the record to state `03`, reason `03`,
  at generation + 1, which erases the tokens at rest (V11). Once that write is confirmed, the role reports
  `reauthorization_required{refresh_uncertain}`. Until then it stays `uncertain` and the write is retried. A
  disconnect of a `04` or `03` record sends no revocation.
- A confirmed replacement's refresh token may be sent by the next refresh, even when its bytes equal the previous
  one.
- Every write compares the exact stored plaintext with the expected record before replacing it, in one writer
  unit ([state contract](twitch-authorization-state-v1.md) §6). A generation alone does not distinguish `02` from
  `04` at g.
- In state `02`, `expires_utc_ms` 0 means unknown, which requires a validation before any lease.

## Generation rules

- A missing record (#270 `CredentialMissing`) counts as generation 0.
- Every committed grant write sets generation to stored + 1, except a write that only sets state `04` on a `02`
  record, or returns a `04` record to `02` with unchanged tokens. Those two writes keep the generation.
- So disconnect, reauthorization-required, application-changed and relink writes all increment. The value never
  decreases across disconnect and relink, and a stale `report_rejected(g)` cannot reach a later grant.
- An app-token write sets generation to stored + 1.
- A write is staged only when the stored generation equals the writer's expected generation. A mismatch is
  stale and keeps the newer record. At generation 2⁶⁴−1 a further write refuses (`store_failed`) and never wraps.

## Decoding

Decoding accepts exactly the layouts above and refuses all of the following:

- another magic or version;
- a kind that does not match the slot, or a grant role that does not match the slot;
- an unknown state, reason or role tag;
- a length over its bound, or a required value that is empty;
- a violated grant rule;
- unsorted or duplicate scopes;
- truncated or trailing bytes.

Every refusal maps to the service's `credential_unreadable`. The stored record is preserved, and the role or
application refuses until #730 provides removal or reset. Encoding is canonical:
`decode(encode(r)) == r`, and `encode(decode(b)) == b` for every accepted `b`.

## Vectors

The values are synthetic. Each vector is the complete plaintext value before #270 encryption, in hex.

| # | Record | Bytes | Length |
| --- | --- | --- | --- |
| V1 | application, validated, `cid-A`, `sec-1` | `54574101 01 01 0005 6369642d41 0005 7365632d31` | 20 |
| V2 | app token, generation 1, `cid-A`, `at-1`, expires 1795300000000 | `54574101 02 0000000000000001 0005 6369642d41 0004 61742d31 000001a200380100` | 34 |
| V3 | bot grant, absent, generation 3 | `54574101 03 02 01 00 0000000000000003 0000 0000 0000 0000 0000 0000000000000000 0000` | 36 |
| V4 | broadcaster grant, active, generation 1, `cid-A`, `u-100`, `caster`, `at-1`, `rt-1`, expires 1795300000000, scopes `chat:read` | `54574101 03 01 02 00 0000000000000001 0005 6369642d41 0005 752d313030 0006 636173746572 0004 61742d31 0004 72742d31 000001a200380100 0001 0009 636861743a72656164` | 71 |

Refusal vectors, each derived from one accepted vector by a single change:

| # | Change | Result |
| --- | --- | --- |
| V5 | V4 with the two scopes `chat:read`, `bot:x` in that order (unsorted) | refused |
| V6 | V3 read from the `twitch.grant.broadcaster` slot (role mismatch) | refused |
| V7 | V1 plus one trailing `00` byte; V1 without its last byte | each refused |
| V8 | V3 with access token `0001 41`; V4 with reason `01` | each refused |
| V9 | V4 with version byte `02`; V4 with state `05` | each refused |
| V10 | V4 with state `04` | accepted; the role is `uncertain` until V11 is confirmed, then `reauthorization_required{refresh_uncertain}` |
| V11 | the canonical rewrite of V10: state `03`, reason `03`, generation 2, identities kept, tokens and scopes empty, expiry 0 (52 bytes): `54574101 03 01 03 03 0000000000000002 0005 6369642d41 0005 752d313030 0006 636173746572 0000 0000 0000000000000000 0000` | accepted |

The codec test asserts V1–V4 byte for byte in both directions, V5–V9 as refusals, and V10 and V11 as accepted (V11 byte for byte).
