# HTTP API — owner setup v1, revision 2

CONTRACT-006b ([#974](https://github.com/Kernol12/subathon-bot-ai/issues/974)), class
careful, contract only, narrowed under #1303 (l.41, S2) and advisor decision 974.1.
Revision 2 (#1414, advisor decision 1414.2): l.36, l.54, §5's first row and S06 follow
http-api-v1 §1 (l.42–44) until #1339.
Identity `subathon.http-api.owner-setup.v1`, a family of the api.v1 package
([manifest](../../schemas/http/api-v1/manifest.json),
[OpenAPI document](../../schemas/http/api-v1/api.json)). Authority: specification v0.45
§10 (l.351, "only while no owner exists"; l.684), AUTH-08. This authored contract supplies
no implementation, running route, supported server version or capability.

Imports, all unchanged:

- [HTTP API v1](http-api-v1.md): path rules (§1), envelope and failure table (§4), the
  public-route rule of §4.1 (`security: []`, no account is resolved) and the capability
  registry (§6), which lists this family's entry.
- [Reference HTTP v1 R2](reference-http-v1.md): §1 POST representation rules and §4 limit
  rows and phases 1–4, with the scan substitutions of §2 below.
- [Identity enrollment v1](identity-enrollment-v1.md) (IE): the M1 `initial_owner` domain,
  code formats V1–V5, username and password rules U1–U6, owner-exists rule O1–O2.
- [Guarded enrollment and recovery v1](guarded-enrollment-recovery-v1.md) (GE): network
  admission G2, settlement T3–T4, finite work and secret owners (§5).
- [Host-auth rebase part 2](host-auth-continuations-v1-rebase-part-2.md): the guarded
  two-pass decoder port and the host reservation port (#1266).

This family adds a wire binding only. It changes no domain type, refusal, rule or default.
IE N3 (`identity-enrollment-v1.md:23`) gives #974 M1's HTTP body and owner-exists answer;
[#1280](https://github.com/Kernol12/subathon-bot-ai/issues/1280) registers the route,
implements its decoder from this contract and binds the real secret output port; #1306
composes the program.

**Cut to the after-mvp follow-up [#1406](https://github.com/Kernol12/subathon-bot-ai/issues/1406)**
(S2; 974.1): invitations (create, list, revoke, accept) and invitation registration, initial
roles and delegation (AUTH-07), invitation expiry and the invitation token, a distinct
owner-exists refusal (974.1 Q1-B), a public owner-exists read (Q1-C), a distinct 403
"setup refused" (Q2-B) and the http-api-v1 trim. No route is registered for them; an
unlisted path is 404 (http-api-v1 §1); until #1339 the listener's fixed 400 and close.

## 1. Route, security and capability

| Method and exact external path | Access and result |
| --- | --- |
| POST `/api/v1/owner-setup` | Public. Redeems the console-issued single-use setup code and creates the initial owner (IE M1 `initial_owner`, §3) |

- Security: `security: []`. The route never resolves an account, reads no credential and
  mints no session (IE E4, GE ER01). The public request guard applies as on every public
  POST: an `X-Subathon-CSRF` other than one value `1`, or a present Origin that is not the
  configured origin, is 403/not_authorized; an incidental credential is not adopted
  (reference-http-v1 l.160–167 and §4 phase 4; http-api-v1 A13).
- Not a §5 command: no `operation_id`, no `expected_revision`, no stored result. A retry
  after a lost answer is a new request and is refused, because the code is consumed
  (auth-route-lost-answers-v1 l.23; GE T4).
- Capability `api.owner-setup.v1` (http-api-v1 §6). A server advertises it only after this
  family's implementation is accepted and while it is enabled. Disabled: 503/unavailable.
- Other methods: 405/invalid_primitive with `Allow: POST`; until #1339 the listener's
  fixed 400 and close (http-api-v1 §1). HEAD and OPTIONS are not handlers. No
  Set-Cookie, CORS permission or redirect is produced.

## 2. Request: OwnerSetupRequest

The body is a closed JSON object with exactly three string members. Any other member, a
`trusted` flag, actor, role, account or invitation member included, is 400/invalid_primitive
(GE G4).

| Member | Schema (types and bounds only, 974.1 Q3) | Rule applied later, at its shipped refusal point |
| --- | --- | --- |
| `setup_code` | String, ≤256 decoded bytes | IE V5: 26 symbols of the Crockford alphabet after folding to upper case (F01, F02), checked by the M1 dispatcher before any digest |
| `username` | String, ≤512 decoded bytes | IE U1/U2: 3–32 bytes of `a`–`z`, `0`–`9`, `.`, `_`, `-` after folding, applied by #1387's P6/P7 producers (IE U5) |
| `password` | String, ≤1024 decoded bytes | IE U3: at least 8 characters, applied by M1's policy seam (IE U5, U6) |

**Password bytes (974.1 Q6).** The password is the bytes of the decoded UTF-8 JSON string,
exactly as received after JSON decoding (wire-primitives-v1 l.27–28). No normalization,
trimming or re-encoding follows; these bytes reach U3 and `create_password_hash` unchanged.
The login body ([#973](https://github.com/Kernol12/subathon-bot-ai/issues/973)) cites this
rule. Invalid UTF-8 and lone surrogate escapes are 400/invalid_encoding before any member is
read (reference-http-v1 l.272), so IE E11b's "8 bytes 0x80" row cannot be sent over JSON; it
stays a pure-rule row.

**JSON scan row of this route (974.1 B5).** The route's 4096-byte raw body is its own and is
not inherited from another route (GE §5, `guarded-enrollment-recovery-v1.md:228`;
rebase part 2 l.179). The reference "JSON request scan" row (`reference-http-v1.md:219`)
applies unchanged except for these members:

| Member | Raw quoted token, including quotes and escapes | Decoded value | Source of the decoded bound |
| --- | --- | --- | --- |
| `password` | ≤3074 bytes (3 × 1024 + 2) | ≤1024 bytes | Host reservation `AuthLimits::password_bytes` (`api_host.hpp:111`; rebase part 2 l.126); GE L0, §5 "Job input" |
| `setup_code` | ≤1024 bytes (reference row) | ≤256 bytes | Code/token allocation "at most 256" (rebase part 2 l.169; GE §5 "Job input") |
| `username` | ≤1024 bytes (reference row) | ≤512 bytes (reference row) | The decoder owns the username bound (rebase part 2 l.135, l.171); the host's selection bound is 4096 (host-auth-continuations-v1 l.358) |

- **What the password bound admits.** JSON escapes cost at most 3 raw bytes per decoded
  byte for every form except a `\u` escape of a one-byte character: an unescaped byte is 1,
  a two-character escape (`\"`, `\\`, `\/`, `\b`, `\f`, `\n`, `\r`, `\t`) is 2, `\uXXXX`
  of a two- or three-byte character is 6 for 2 or 3, and a surrogate pair is 12 for 4. So
  every password of at most 1024 decoded bytes fits 3074 bytes in every form that does not
  `\u`-escape a one-byte character, among them the raw UTF-8 form and the `\u`-escaped
  non-ASCII form of ASCII-only encoders.
- **Escape forms it refuses, and why.** A token over 3074 bytes is 413/resource_limit at the
  first excess. Only `\u` escapes of one-byte characters (U+0000–U+007F, 6 raw bytes per
  decoded byte) can cause that. JSON requires them for the C0 controls other than the five
  above. The shortest form of a password of at most 1024 bytes with m such controls has at
  most 2 × (1024 − m) + 6 × m + 2 bytes, so every password with m ≤ 256 fits
  (2050 + 4 × 256 = 3074). Only a password with more than 256 of them can have no form that
  fits; it is refused in every form. No bound could admit every form: 1024 such controls
  need 6146 bytes, more than the 4096-byte body. A client sends the shortest form.
- Every U1-accepted username (≤32 ASCII bytes, at most 6 × 32 + 2 = 194 raw) and every
  V5-accepted code (26 ASCII bytes, at most 158 raw) fits in every form. A username or code
  over its decoded bound is 413/resource_limit at the scan, before the host.
- JSON Schema counts characters, not bytes: the schema's `maxLength` (256, 512, 1024) is the
  character ceiling these byte bounds imply. The byte bounds above are the decoder's (#1280).
- Pass 1 of the decoder checks the syntax and the decoded lengths; pass 2 writes the
  password and the code straight into the host's guarded job allocations and yields the
  username as bounded nonsecret metadata (rebase part 2 steps 2–4, "Second secret").

## 3. Processing and success

Order: reference §4 phases 1–3 (route, method, representation, correlation); phase 4 (the
scan of §2, encoding, JSON syntax and duplicate keys, closed schema, then the public guard);
capability enabled; then the guarded original through `try_begin_guarded` (GE G2) and the M1
pipeline (IE E1–E5). Nothing reads protected state before the host admits the original.

The success answer follows a normal commit (IE E4; GE T3): the secret output port delivers
the 8 recovery codes once (IE E5) and `finish_auth(success, "enrolled")` ends the original.
The route then answers:

- 200 with `OwnerSetupResult` `{"recovery_codes":[...]}`: exactly 8 distinct codes, each 26
  symbols of the Crockford alphabet (IE V3, V4; GE L0), in the order the port delivered them.
  The 8 selectors are distinct (V4), so the codes are.
- The K1 headers (`Cache-Control: no-store`, `X-Content-Type-Options: nosniff`) and the
  correlation echo of reference §1. No Set-Cookie, session, account reference, username or
  password echo. The whole response, framing included, fits the 4096-byte final output
  owner (GE §5): the body is 252 bytes.
- The client shows the codes once and does not store them. It then signs in with the chosen
  username and password (#973); this route returns no session.

## 4. Refusals and unavailability (974.1 Q1, Q2)

Every refusal and every unavailability after phase 4 is **503 `UnavailableFailure`, code
`unavailable`** (http-api-v1 §4, 503 row). The causes cannot be told apart, on purpose:
the route is no oracle on whether an owner exists, whether a code was ever issued or why
it failed. The client label names no cause: "Setup not possible: check the code, or issue a
new one on the server console."

| Shipped outcome | HTTP |
| --- | --- |
| Selection refusal (`identity_enrollment.cpp:525`, `:529`): owner exists (IE O1, O2), bootstrap closed, no current code, digest mismatch, no stage UTC or expired (`now >= expiry`), username key exists, credential or recovery set exists; the original ends `unavailable` with no reply (`:589`) | 503/unavailable |
| V5 refusal of the folded code (`identity_enrollment.cpp:495`); U1 refusal by P6/P7; U3 or output-reservation refusal (`:574`) | 503/unavailable |
| Commit refusal `finish_auth(refusal, "refused")` (`identity_enrollment.cpp:587`) | 503/unavailable |
| Host admission: `busy` (permit held by a login or console issuance, GE ER16), `stopping`, `resource_limit` for full records or allocation after the scan passed, production network admission `unavailable` (GE G2 interim), null `candidate_keys` | 503/unavailable |
| Secret output in its production binding (IE E5, E13); route or M1 not composed (#1306); capability disabled | 503/unavailable |
| Commit, then the answer is lost (GE T4) | No 200 reaches the client. The commit stands and the codes are not shown again; a retry is refused as above |

After a lost answer the owner signs in with the chosen credentials and replaces the codes
under fresh authentication, or uses console owner recovery
(auth-route-lost-answers-v1 l.23). "Owner exists" in #1303 l.41 means this refusal (Q1 = A):
the desktop does not ask whether an owner exists; it offers setup and login.

## 5. Failures before the host

| Observation | HTTP |
| --- | --- |
| Phases 1–3: unknown path, method, Accept, Content-Type or Encoding, correlation shape | http-api-v1 §4: 404/405/406/415/400; until #1339 an unknown path or method gets the listener's fixed 400 and close (http-api-v1 §1) |
| Header bounds; body over 4096 bytes; a token or decoded value over §2's bounds; any other reference scan bound | 431 or 413/resource_limit at the first excess, never a fitting prefix |
| Invalid UTF-8, BOM or lone surrogate | 400/invalid_encoding |
| JSON syntax, duplicate decoded key, trailing value | 400/invalid_json |
| Missing or extra member; a member that is not a string (number, null, array, object) | 400/invalid_primitive |
| Public guard: `X-Subathon-CSRF` present and not exactly one OWS-trimmed `1`; Origin present and not the configured origin | 403/not_authorized |

`401`, `409`, `422` and `outcome_unknown` are not responses of this route. No failure body
carries state or echoes the request.

## 6. Obligations on #1280 and composition (not satisfied by this contract)

- **H1 route and decoder.** #1280 registers POST `/api/v1/owner-setup` with trusted purpose
  `initial_owner` and implements the two-pass decoder from §2: exactly the three members,
  the scan bounds and the closed schema, so that §5's rows hold.
- **H2 mapping.** #1280 maps every outcome of §4 to 503/unavailable and serializes the
  delivered codes as §3's body. A selection refusal ends with no reply today
  (`identity_enrollment.cpp:589`); the route answers it 503 rather than closing.
- **H3 secret output.** #1280 binds the real secret output port (IE E5). Until then the
  route answers every well-formed request 503 (IE E13).
- **H4 capability.** The registry row in http-api-v1 §6 (this PR), the code registry entry
  (#1280) and enabling it at composition (#1306). Until all three hold, no server
  advertises `api.owner-setup.v1`.
- **H5 producers.** The P8 owner fact, the P6/P7 username rule and the real P15 are
  #1401's (IE N2). Until they ship, M1 admission is unavailable and the route answers 503.

## 7. Examples (acceptance oracles)

Hand-authored and synthetic. "Wire" means this contract's schema or K1 fixes the result.
"→1280" means the result is an obligation on #1280's route (§6); the shipped host outcome
is the one §4 names. Code `0123456789abcdefghjkmnpqrs` is a valid lower-case setup code
(26 symbols of the alphabet; F01). Recovery codes are shown as 26 × `0` … 26 × `7`.

| ID | Request or condition | Required result |
| --- | --- | --- |
| S01 | No owner; current code, not expired; `{"setup_code":"0123456789abcdefghjkmnpqrs","username":"streamer","password":"aaaaaaaa"}` | 200 `{"recovery_codes":[8 codes]}` with the K1 headers; no Set-Cookie (IE E01, F01; GE T3) (→1280) |
| S02 | Response with 7 or 9 codes, a 25-symbol code, a lower-case or `I` code, a repeated code or an extra member | Invalid (schema) |
| S03 | Request missing `password`, or with an extra `trusted` member | 400/invalid_primitive (wire) |
| S04 | Duplicate decoded key | 400/invalid_json (wire) |
| S05 | JSON number as `setup_code`, or `null` as `username` | 400/invalid_primitive (wire) |
| S06 | GET `/api/v1/owner-setup` | 405/invalid_primitive, `Allow: POST` (wire); until #1339 the listener's fixed 400 and close (→1280) |
| S07 | S01's body with `X-Subathon-CSRF: 2` | 403/not_authorized (wire) |
| S08 | Password of 1025 decoded bytes (1025 × `a`, or 512 × `é` + `a`); `setup_code` of 257 bytes; `username` of 513 bytes | 413/resource_limit at the scan, before any job (GE ER15) (→1280) |
| S09 | Code at `now = expiry` | 503/unavailable (IE E02; GE ER02) (→1280) |
| S10 | Wrong code, or c1 after replacement by c2 | 503/unavailable (IE E03, E04) (→1280) |
| S11 | Owner exists; or S01's request again after S01 | 503/unavailable, the same answer as S10 (IE E05, E06, O2) (→1280) |
| S12 | 25 symbols, or `I`, `L`, `O` or `U` in the code | 503/unavailable; the schema accepts it (Q3) (IE V5, F02) (→1280) |
| S13 | Password `ééééééé` (7 characters, 14 bytes) | 503/unavailable (IE U3, E11b) (→1280) |
| S14 | Username `ab` | 503/unavailable; the schema accepts it (IE U1, E07a; producer #1401) (→1280) |
| S15 | A login or console issuance holds the permit | 503/unavailable (`busy`; IE C07; GE ER16) (→1280) |
| S16 | Secret output in its production binding, or M1 not composed | 503/unavailable (IE E13, X1) (→1280) |
| S17 | S01 commits, the answer is lost, then S01's request again | 503/unavailable; no codes again (GE T4) (→1280) |
| S18 | POST `/api/v1/invitations` | Unregistered: 404/invalid_primitive (http-api-v1 §1); until #1339 the listener's fixed 400 and close |
| S19 | (a) Password 512 × `é` sent as 512 `é` escapes (a 3074-byte token); (b) password 1024 × U+0001 (6146 bytes in its only form) | (a) Passes the scan; U3 accepts it (512 characters, 1024 bytes). (b) 413/resource_limit at the scan (→1280) |

Values: S01's body is 87 bytes. S13 counts characters as U3 does (bytes outside 0x80–0xBF).
S19's first token is 2 + 512 × 6 = 3074 bytes. Every S-row request also carries
`Content-Type: application/json`.

The bodies of S01, its success answer and a refusal are the package examples
`owner-setup-*.json`. Schema-only cases: the three members at their maximum characters
valid and one over invalid; empty strings valid (U4 refuses them later); a non-string,
missing or extra member invalid; the result with 8 codes valid, and with 7, 9, a repeated,
short, lower-case or out-of-alphabet code, or an extra member invalid.

## 8. What this revision does not establish

No running route, implementation, capability, client conformance or platform result
follows from this document or a passing schema check. The cut items stay required release
scope in #1406. All seven integrations, all three exchange-rate providers and the full
release scope remain required.
