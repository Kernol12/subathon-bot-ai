# HTTP API — login and logout v1, revision 1

CONTRACT-006a ([#973](https://github.com/Kernol12/subathon-bot-ai/issues/973)), class
careful. Identity `subathon.http-api.login.v1` in the api.v1
[manifest](../../schemas/http/api-v1/manifest.json) and
[OpenAPI document](../../schemas/http/api-v1/api.json). Authority comes from
specification v0.45 §10, AUTH-01/05/11/12 and decisions 973.1 and 973.3.
This contract defines wire shapes and outcomes. It supplies no running endpoint.

The MVP covers desktop local login and logout. Under #1303 l.15, 42, 44–45, browser
cookie issuance and deletion and remembered sessions return 503/unavailable, and fresh
re-authentication is not served. Their acceptance criteria stay in #973's after-MVP
hardening follow-up, including the owner decision on cookie output (1290.2).
Twitch sign-in belongs to #977.

## 1. Routes and envelope

| Method and exact external path | Access | Success |
| --- | --- | --- |
| POST `/api/v1/login` | Public pre-session guard, `security: []`, trusted purpose `sign_in` | 200 LoginResult |
| POST `/api/v1/logout` | Protected, DesktopAccountSession or BrowserAccountSession under [HTTP API v1](http-api-v1.md) (H) §4.1. Only desktop is enabled | 200 LogoutResult |
| POST `/api/v1/reauthenticate` | Not served until #1445 (1573.5) | None |

H §§1, 4 and 6 apply. Advertise `api.login.v1` only after the desktop implementation
is accepted and while enabled. Negotiation grants no authority. These routes have
no §5 operation ID, expected revision, stored result or retry guarantee.
The trusted host selects the route and purpose (973.3 Q5, `api_host_auth.hpp:83`).

Apply [Reference HTTP](reference-http-v1.md) (RH) §4 phases 1–3 first, in order.
Until #1445 `/api/v1/reauthenticate` answers 400 like every unknown path. There is no
MVP body schema, dispatcher, session change or freshness signal for that route
(585.2 Q8, `session_lifecycle.hpp:63`). For login and logout run the bounded
phase 4 scan and closed body checks of §2 before the route guard. No account
lookup or effect precedes the guard.

Use K1 for every application reply (H §4, RH l.94–109). Send uncompressed UTF-8
JSON without BOM, `Content-Type: application/json`, `Cache-Control: no-store`
and `X-Content-Type-Options: nosniff`. Echo an admitted correlation exactly in
`X-Subathon-Correlation-Id` on success and in the failure body's `correlation_id`
on failure. Otherwise omit the success header and use null on failure.
§4 below gives the fixed host-admission reply. No cookie output, credential
header, CORS permission or redirect. Preflight headers, framing and failures
under [session transport](session-transport-v1.md) (ST) l.482–497. Close if
the bounded reply cannot be produced safely.

## 2. Request bodies and guards

LoginRequest is a closed JSON object. LogoutRequest is exactly the empty
object `{}`. Both require a JSON body (RH l.82–92).

| Login member | Shape | Meaning |
| --- | --- | --- |
| `username` | Required string, ≤512 decoded UTF-8 bytes | Original selection. [Identity enrollment](identity-enrollment-v1.md) (IE) l.70–74 applies U1 and ASCII folding U2 at directory lookup |
| `password` | Required string, ≤1024 decoded UTF-8 bytes | Exactly the bytes after JSON decoding, without trimming, normalization or re-encoding ([owner setup](http-api-owner-setup-v1.md) l.72–78, 974.1 Q6) |
| `remember` | Optional boolean | Absent or false selects normal retention. True requests the unavailable 30-day form (973.3 Q3) |

Use RH l.217–220, 269–275 including the 4096-byte body ceiling. Only the login
password changes the scan row. Its quoted token including escapes may use 3074
bytes and its decoded value 1024 bytes (owner setup l.80–90, `api_host.hpp:111`).
The username retains the 1024-byte quoted limit. Check the first excess before
reserving a job. Pass 1 checks syntax and lengths on borrowed input. Pass 2
writes the password directly into guarded job storage
([host-auth rebase part 2](host-auth-continuations-v1-rebase-part-2.md), RB2
l.128–144, 187–196). JSON Schema counts characters. Its ceilings of 512 and
1024 leave byte checks to the decoder. Empty strings pass shape validation.
Login adds no enrollment strength check.

- Desktop login requires both Origin and `X-Subathon-CSRF` absent. A stray
  Authorization field or account cookie does not authenticate, replace or
  revoke a session. Syntax and resource checks still apply. The browser form
  has exactly one marker `1` and one matching configured Origin. It is
  unavailable. Other Origin/marker combinations fail the guard (973.3 Q4,
  ST l.347–366, [host-auth](host-auth-continuations-v1.md) l.278, HC40).
- Logout uses H §4.1. Check multiplicity and form, then Origin/CSRF before
  token crypto. A desktop client sends one `Authorization: Bearer` field with
  the complete token and neither Origin nor marker. Never fall back between
  forms. The guarded cookie path is unavailable and deletes nothing.
  At execution recheck the same ingress policy and resolve the original digest
  against current facts (ST l.406–434). Self-logout requires neither a
  separate permission nor freshness ([session lifecycle](session-lifecycle-v1.md),
  LC l.373–381, 456–464).

## 3. Success, disclosure and lost answers

**LoginResult** is exactly one member, `session_token`. The compact UTF-8 body
is exactly 84 bytes, including braces and quotes, with no trailing newline.
The synthetic example uses 64 zeroes.

```json
{"session_token":"0000000000000000000000000000000000000000000000000000000000000000"}
```

The whole value is 64 lowercase hexadecimal characters (ST l.331–340).
After actual accepted login and normal committed issuance, publish it once
through the private emitter in the same owner turn, only while the publication
gates and independent clock check pass. Keep it out of `OwnedReply`
([host-auth rebase](host-auth-continuations-v1-rebase.md), RB l.255–270,
LC l.573–593, `session_lifecycle.hpp:166–176`). The 84-byte body budget is
separate from the header budget (ST l.473–488). Use the existing public
profile's 200 and header rows 1, 2 (JSON), 3 and, when applicable, 5
([bounded HTTP foundation](bounded-http-foundation-v1.md), BF l.1029, 1041–1051,
1058). No account, session reference, expiry or other metadata (973.3 Q8).

A password occurs only in LoginRequest and never in a reply. No request body,
URL, other response or error carries a session token. Keep secrets out of
diagnostics and logs, wipe bounded copies after use and store only the digest
on the server. Desktop storage follows ST l.475–481. No browser access to the
secret body ([local login authority](local-login-authority-v1.md), LA l.243,
579–585, specification l.359).

Local handoff cannot confirm receipt. On `delivery_unknown` claim no success
and never emit again. Loss after commit leaves the session valid until expiry
or revocation. A fresh login creates a separate session. The client can revoke
the orphan from its session list (LC l.429–436, 579–585, 598–606,
[lost answers](auth-route-lost-answers-v1.md) l.21).

**LogoutResult** is exactly `{}`. Commit revocation of only the requesting
current session before the 200. Other sessions and the running subathon are
unchanged. Discard the desktop token after acknowledgement. An unknown or
failing write gives no acknowledgement and the client keeps the token.
HTTP API v1 §5 says when that is a 503 and when the connection closes.
A retry after committed logout fails as a non-current session and the client
may discard that token (LC l.456–464, 470–472, 593–596).

## 4. Refusals

Use H §4's closed CommonFailure (≤1024 UTF-8 bytes). The first applicable
failure wins. No request echo, message, credential, account detail or internal
cause is disclosed. Neither 409, 422 nor `outcome_unknown` is a family result.

| Observation | HTTP and code | Source |
| --- | --- | --- |
| Unknown ingress or trusted limits | 503/unavailable or safe close | RH l.245–254 |
| Header, cookie-count, complete semantic request or transport projection over limit | 431/resource_limit | RH l.254–265, H §4.1 |
| Body over 4096 bytes after header preflight, before aggregate check, or first scan excess including §2 token and byte limits | 413/resource_limit | RH l.254–259, 269–271, RB2 l.134, 187 |
| Invalid field or cookie syntax, query, conditional or correlation | 400/invalid_primitive | RH l.261–268 |
| Unknown path or unsupported method (including GET, HEAD and OPTIONS) | 404 or 405/invalid_primitive respectively. H §1 supplies the POST method rule and interim fixed 400 and close until #1339 | H l.37–45 |
| Unsupported Content-Type or Content-Encoding, unacceptable Accept | 415 or 406/invalid_primitive respectively | RH l.82–91 |
| Invalid UTF-8, BOM or lone surrogate | 400/invalid_encoding | RH l.272 |
| JSON syntax, duplicate decoded key or trailing value | 400/invalid_json | RH l.272–274 |
| Wrong body type, extra or missing required member, wrong member type | 400/invalid_primitive | RH l.274–275, §2 |
| Login guard mismatch, including only one of marker and Origin | 403/not_authorized | 973.3 Q4, ST l.347–366 |
| Wrong password, unknown username, absent local credential, disabled access or stale acceptance with unchanged facts | 403/not_authorized | RB l.195–198 (RC13), 585.2 Q2, DS A, 973.3 Q1 |
| Username fails U1 (directory read failure) | 503/unavailable | IE l.70–74, LA l.486–489 |
| Busy permit, stopping, records full or allocation failure after scan, missing dispatcher, lifecycle or emitter, disabled capability | 503/unavailable | RB2 l.131–139, BF l.1063–1078, LA l.590–596 |
| Changed facts at comparison, invalid stored data, unavailable service or clock, cancellation or unknown outcome | 503/unavailable when a reply is possible | RB l.255–261, LA l.590–596 |
| Browser login or guarded cookie logout, remembered login | 503/unavailable | #1303 l.15, 42, 44–45, 973.1, 973.3 Q3–Q4 |
| Logout with missing, malformed, duplicate, mixed, unknown, revoked or expired session credential, including repeated logout | 401/not_authorized | H §4.1 |
| Logout Origin/CSRF failure | 403/not_authorized | H §4.1, ST l.412–415 |
| Changed policy, unavailable crypto, supplier or writer, invalid stored facts, unknown revocation outcome | 503/unavailable when a reply is possible | H §4.1, ST l.426–428, LC l.593–596 |

All local denials and unchanged-fact stale refusals use the one public byte
string `not_authorized` (`local_login.hpp:40–43`). For the same correlation the
403 bodies are byte-identical. With no correlation the body is
`{"code":"not_authorized","correlation_id":null}`. There is no login 401.
On AUTH host admission refusal, including continuation unavailability, BF
correction 22 (l.1071–1078) fixes one 503 and close, no correlation header,
body `{"code":"unavailable","correlation_id":null}`. Close without output
if reservation, fill or commit fails.

## 5. Implementation obligations

- #1280 registers the routes, implements the two-pass login decoder and
  response mapping, binds the native emitter and wires protected logout to
  `LogoutAccountSession` (RB2 l.236–241, 973.3 Q6–Q7). The secret reply carrier
  needs owner review there before any merged host header change. Logout
  is outside the AUTH deadline producer (lost answers l.35–37).
- #1429 owns program composition. #264 owns protected access under H §4.1.
  #1127 owns the erasure checks required before enablement (RB2 l.238–239).
- #1290 supplies BF correction 22. #604 and #606 own the
  [transport budget](auth-route-transport-budget-v1.md) and edge anchors.
  #600 owns the host continuation and completion gates. #585 owns acceptance
  and the refusal set. #262 owns issuance, revocation and the emitter port.

## 6. Synthetic cases

| ID | Input or condition | Required result |
| --- | --- | --- |
| L01–L05 | `{"username":"streamer","password":"aaaaaaaa"}` with matching credentials, then wrong password, absent user, unchanged-fact stale or disabled access | 200 as §3 for the match, identical 403 for each denial |
| L06–L10 | `ab`, folded `Streamer`, missing password, extra `trusted`, or `remember: true` | 503, same account as L01, 400, 400, 503 respectively |
| L11–L17 | Duplicate key, numeric username, 1024 or 1025 password bytes, 512 or 513 username bytes, oversized body, encoding error | §4. 512 × `é` fits the password scan. One more ASCII byte fails it even though the schema accepts 513 characters |
| L18–L22 | Wrong, paired or partial browser fields, incidental credential, busy permit | 403, 503, 403, L01 without adopting the credential, 503 and close |
| L23–L24 | Lost answer or uncertain delivery | §3, no repeat emission |
| O01–O10 | Current desktop logout, credential or guard failure, cookie path, unknown write or invalid body | 200 `{}` only after revocation, otherwise §4 |
| R01 | Re-authentication after phases 1–3 | 503, no session change |
| L25, O11, R02 | GET on each path | H §1 method refusal |
| X01–X08 | Closed objects, whole token, synthetic examples and empty strings | §§2–4. Examples bind to the four family bodies and NotAuthorizedFailure |

Schema checks cover decoded values only. Runtime ordering, byte bounds, erasure,
authority, persistence and delivery require separate evidence.
