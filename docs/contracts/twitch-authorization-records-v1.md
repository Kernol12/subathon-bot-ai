# Twitch authorization records (TWA1), revision 1 draft

[TWITCH-001 #333](https://github.com/Kernol12/subathon-bot-ai/issues/333) slice 1, Tier A, contract stage,
[draft PR #960](https://github.com/Kernol12/subathon-bot-ai/pull/960) (contract r11, advisor decisions 333.15, 333.21
and 333.22; clarifications in [twitch-authorization-clarifications-v1.md](twitch-authorization-clarifications-v1.md)).

- **Scope.** This file freezes the persisted bytes of the Twitch application and grant records.
- **Storage.** The records are values of the [provider credential repository](server-credential-storage-v1.md)
  (#270), which encrypts each value and owns scope, key and record framing.
- **Behaviour.** The [state contract](twitch-authorization-state-v1.md) owns the service behaviour that writes these
  records.
- **App token (#965, TWITCH-001b).** Kind `02` in slot `twitch.app-token`; its behaviour is in
  [twitch-authorization-app-token-sign-in-v1.md](twitch-authorization-app-token-sign-in-v1.md).
- **Values.** Synthetic only.

## Scope and slots

Each record is one #270 value with scope `{installation_ref, twitch, connector_ref, InstallationSubject, slot}`.
There is no other table, migration or plaintext copy.

| Slot | Kind | Holds |
| --- | --- | --- |
| `twitch.application` | `01` | client ID, client secret, application state |
| `twitch.app-token` | `02` | app access token from client credentials (#965) |
| `twitch.grant.broadcaster` | `03`, role `01` | broadcaster user grant |
| `twitch.grant.bot` | `03`, role `02` | bot user grant |

## Encoding

Integers are unsigned big-endian. `s16(n)` is a u16 byte count followed by exactly that many bytes, at most `n`.
Each value starts with ASCII `TWA` and the version byte `01`, then the kind byte.

| Kind | Layout after `54 57 41 01` | Max bytes |
| --- | --- | --- |
| `01` application | `01` · state:u8 (`01` validated) · client_id s16(256) ≥1 · client_secret s16(256) ≥1 | 522 |
| `02` app token | `02` · generation:u64 ≥1 · application_digest:32 bytes · access_token s16(4096) ≥1 · expires_utc_ms:u64 ≥1 | 4151 |
| `03` grant | `03` · role:u8 · state:u8 · reason:u8 · generation:u64 ≥1 · client_id s16(256) · user_id s16(256) · login s16(256) · access_token s16(4096) · refresh_token s16(4096) · expires_utc_ms:u64 · scope_count:u16 ≤64 · scope_count × s16(128) ≥1 | 17316 |

**Tags.**
- Application state: `01` validated. Other values are refused; #965 adds none.
- App token (965.2 C2 = B): `application_digest` is SHA-256 of the complete plaintext kind `01` value as stored
  (`TWA` through `client_secret`), inside #270's per-value encryption like the secret. It binds the client ID and
  secret, so kind `02` stores neither. There is no state byte: a missing slot means no app token. The expiry is
  always a confirmed one.
- Grant role: `01` broadcaster, `02` bot.
- Grant state: `01` absent, `02` active, `03` reauthorization required, `04` refresh in flight. Other values,
  including `05` (removed by 333.22; V13), are refused.
- Reason: `00` none, `01` rejected, `02` application changed, `03` refresh uncertain. `01` rejected means one of:
  - a documented refresh 401 from any trigger;
  - an `invalid` validation with no successful refresh;
  - a 200 validation that does not match the stored grant, outside the state contract §6's refresh-result row.

All maxima are below #270's 65536-byte value bound.

## Grant rules

| State | reason | client_id, user_id, login | tokens | scopes | expires_utc_ms |
| --- | --- | --- | --- | --- | --- |
| `01` absent | `00` | empty | empty | 0 | 0 |
| `02` active | `00` | non-empty | non-empty | sorted, unique | any (0 = unknown) |
| `03` reauthorization required | `01`–`03` | non-empty | empty | 0 | 0 |
| `04` refresh in flight | `00` | non-empty | non-empty | sorted, unique | any (0 = unknown) |

- **Scopes** are sorted by unsigned bytewise comparison, and duplicates are not allowed.
- **State `04`** is the write-ahead marker of a refresh. It carries the generation and tokens of the `02` record it
  replaces. Every refresh in this revision is an ordinary refresh.
  - **This process's own marker.** Its refresh token is sent at most once, only after the marker's commit. After
    a proven `not_sent` in an ordinary refresh, the marker is cleared back to `02` with the same tokens and
    generation (state contract §6).
  - **A `04` found on load** is never leased or sent to any Twitch endpoint (no refresh, validation or
    revocation). The role is `uncertain`, and the service rewrites the record to `03`, reason `03`, at
    generation + 1, which erases the tokens at rest (V11). Once that commits, the role is
    `reauthorization_required{refresh_uncertain}`.
  - A disconnect of a `03` or `04` record sends no revocation.
  - A credential change (333.22) instead rewrites a stored `04` to `03`, reason `02`, at generation + 1, also
    erasing the tokens unsent; a still-queued V11 rewrite then fails its guard (state contract §4).
- **Next refresh token.** A confirmed replacement's refresh token may be sent by the next refresh, even when its
  bytes equal the previous one.
- **Guards.** Every write compares the exact stored plaintext of each guarded slot with its guard before writing,
  in one writer unit (state contract §3). A generation alone does not distinguish `02` from `04` at g.
- **Unknown expiry.** In state `02`, `expires_utc_ms` 0 means unknown, which requires a validation before
  any lease.

## Generation rules

- A missing record (#270 `CredentialMissing`) counts as generation 0. These rules apply to kind `02` as well:
  every committed app-token write increments. A kind `02` write is at max(stored, the owner's ended watermark in
  this process) + 1.
- Every committed grant write sets generation to stored + 1, except a write that only changes the state between
  `02` and `04` with unchanged tokens (marker set or clear). Those keep the generation.
- So disconnect, reauthorization-required, application-changed, refresh-result and relink writes all increment.
  The value never decreases across disconnect and relink, and a stale `report_rejected(g)` cannot reach a later
  grant.
- At generation 2⁶⁴−1, a further incrementing write refuses (`store_failed`) and never wraps.

## Decoding

Decoding accepts exactly the layouts above and refuses all of the following:

- another magic or version;
- any kind not defined here;
- a kind that does not match the slot, or a grant role that does not match the slot;
- an unknown state, reason or role tag;
- a length over its bound, or a required value that is empty;
- a violated grant rule;
- unsorted or duplicate scopes;
- truncated or trailing bytes.

Every refusal maps to the service's `credential_unreadable` (C333-UNREAD). The stored record is preserved, and the role or
application refuses until #730 provides removal or reset. Encoding is canonical: `decode(encode(r)) == r`, and
`encode(decode(b)) == b` for every accepted `b`.

## Vectors

The values are synthetic. Each vector is the complete plaintext value before #270 encryption, in hex. V2 (the
app-token vector) returns under #965 with the new kind `02` layout (digest, no state byte, no client ID). V12 (state `05`) was removed by 333.22; no vector V1–V11 ever
used state `05`. The numbers and bytes of V1 and V3–V11 are unchanged; V9's kind `02` case is a slot mismatch.

| # | Record | Bytes | Length |
| --- | --- | --- | --- |
| V1 | application, validated, `cid-A`, `sec-1` | `54574101 01 01 0005 6369642d41 0005 7365632d31` | 20 |
| V2 | app token, generation 1, digest of V1 (`ad1d80ed593179f97f7b42cf67ee501b99fb363294995b8a09b75af0b4c43239`), `app-1`, expires 1795300000000 | `54574101 02 0000000000000001 ad1d80ed593179f97f7b42cf67ee501b99fb363294995b8a09b75af0b4c43239 0005 6170702d31 000001a200380100` | 60 |
| V3 | bot grant, absent, generation 3 | `54574101 03 02 01 00 0000000000000003 0000 0000 0000 0000 0000 0000000000000000 0000` | 36 |
| V4 | broadcaster grant, active, generation 1, `cid-A`, `u-100`, `caster`, `at-1`, `rt-1`, expires 1795300000000, scopes `chat:read` | `54574101 03 01 02 00 0000000000000001 0005 6369642d41 0005 752d313030 0006 636173746572 0004 61742d31 0004 72742d31 000001a200380100 0001 0009 636861743a72656164` | 71 |

Refusal and state vectors, each derived from one vector by a single change:

| # | Change | Result |
| --- | --- | --- |
| V5 | V4 with the two scopes `chat:read`, `bot:x` in that order (unsorted) | refused |
| V6 | V3 read from the `twitch.grant.broadcaster` slot (role mismatch) | refused |
| V7 | V1 plus one trailing `00` byte; V1 without its last byte | each refused |
| V8 | V3 with access token `0001 41`; V4 with reason `01` | each refused |
| V9 | V4 with version byte `02`; V4 with state `06`; V1 with application state `02`; any value with kind `02` read from a grant or application slot | each refused |
| V10 | V4 with state `04` | accepted; the role is `uncertain` until V11 is confirmed, then `reauthorization_required{refresh_uncertain}` |
| V11 | the canonical rewrite of V10: state `03`, reason `03`, generation 2, identities kept, tokens and scopes empty, expiry 0 (52 bytes): `54574101 03 01 03 03 0000000000000002 0005 6369642d41 0005 752d313030 0006 636173746572 0000 0000 0000000000000000 0000` | accepted |
| V13 | V4 with state `05` (the removed rotation state; V9 unchanged) | refused |
| V14 | the renewal of V2 after the secret change to `sec-2`: generation 2, digest of V1 with `sec-2` (`b850168a36fef40567e7fd0b19c45ac43962fee1dff82e8448770970703d1fb2`), `app-2` (60 bytes): `54574101 02 0000000000000002 b850168a36fef40567e7fd0b19c45ac43962fee1dff82e8448770970703d1fb2 0005 6170702d32 000001a200380100` | accepted; V2 loaded beside that application decodes, and its digest mismatch means no usable app token |
| V15 | V2 with generation 0; V2 with an empty access token (`0000`); V2 with expiry 0; V2 without its last byte; V2 read from the `twitch.application` slot | each refused |

The codec test asserts V1, V2, V3, V4 and V14 byte for byte in both directions, V5–V9, V13 and V15 as refusals, and
V10 and V11 as accepted (V11 byte for byte).
