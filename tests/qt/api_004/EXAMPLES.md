# API-004 (#284) examples

Final rows of contract draft 33601eb7 under advisor decision 284.1 (D2 cut: H02 and H03
dropped, S04 takes its D2-cut result). `E` is the enabled set given to `make_profile`; origin
`https://subathon.example`. Header sets, in the fixed order of bounded-http-foundation §5:

- J (JSON): `Cache-Control: no-store`, `Content-Type: application/json`,
  `X-Content-Type-Options: nosniff`.
- J+U: J, then `X-Subathon-Upgrade: compatible-client-or-server`.
- J+C: J, then `X-Subathon-Correlation-Id: 0a1b`.
- P (page): `Cache-Control: no-store`, `Content-Type: text/html; charset=utf-8`,
  `X-Content-Type-Options: nosniff`.
- Listener 400: `HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n`
  (66 bytes), then close.

Unless a row says otherwise: E {}, serving, offer `["api.v1"]`, required `[]`, no Origin, no
marker, no correlation, and `F(code)` is `{"code":"<code>","correlation_id":null}`.

| ID | Source | Input or condition | Required result |
| --- | --- | --- | --- |
| N01 | A01 | E {}, offer ["api.v1"], required [] | 200 J, `{"selected_version":"api.v1","capabilities":[]}` |
| N02 | §6 | E {api.timer-editorial.v1} | 200 J, `{"selected_version":"api.v1","capabilities":["api.timer-editorial.v1"]}` |
| N03 | §6, D6 | E {api.milestone-progress.v1, api.timer-editorial.v1} | 200 J, capabilities `["api.timer-editorial.v1","api.milestone-progress.v1"]` (registry order) |
| N04 | A02 | offer ["example.v9","api.v1","reference.v1"] | 200 J, as N01 |
| N05 | A03 | offer ["reference.v1"] | 409 J+U, F(incompatible_version) |
| N06 | A05 | offer ["example.v9"], required ["example.unregistered.v1"] | 409 J+U, F(incompatible_version) (version before capability) |
| N07 | A06 | `serving` false | 409 J+U, F(incompatible_version) |
| N08 | A04 | required ["example.unregistered.v1"] | 422 J+U, F(unsupported_capability) |
| N09 | §6 | E {}, required ["api.milestone-progress.v1"] (registered, not enabled) | 422 J+U, F(unsupported_capability) |
| N10 | §6 | E {api.timer-editorial.v1}, required ["api.timer-editorial.v1"] | 200 J, as N02 |
| N11 | §6 | `make_profile` with E {"example.unregistered.v1"} | ProfileFailure::unregistered; no Profile exists |
| N12 | §6 | `make_profile` with E {"api.timer-editorial.v1","api.timer-editorial.v1"} | ProfileFailure::duplicate |
| N13 | A10 | body `{"supported_versions":["api.v1"],"supported_versions":["api.v1"],"required_capabilities":[]}` | 400 J, F(invalid_json) |
| N14 | A11 | (a) extra member `"x":1`; (b) no `required_capabilities`; (c) `"supported_versions":[1]` | 400 J, F(invalid_primitive), each |
| N15 | A12 | (a) 4097-byte body; (b) 17 offered versions | 413 J, F(resource_limit), each |
| N16 | ref §4 ph.4 | body bytes `7B FF 7D` | 400 J, F(invalid_encoding) |
| N17 | A13 | `X-Subathon-CSRF: 2` / `X-Subathon-CSRF: 1` | 403 J, F(not_authorized) / 200 J as N01 |
| N18 | ref §3 | `Origin: https://other.example` / `Origin: https://subathon.example` / no Origin | 403 J, F(not_authorized) / 200 J as N01 / 200 J as N01 |
| N19 | A17 | correlation `0a1b`: (a) offer ["reference.v1"]; (b) valid offer | (a) 409 J+U, `{"code":"incompatible_version","correlation_id":"0a1b"}`; (b) 200 J+C, body as N01 |
| N20 | ref §1 | correlation `0A1B` | 400 J, F(invalid_primitive) |
| N21 | ref §1 | (a) `Content-Type: text/plain`; (b) `Accept: text/html`; (c) `Content-Encoding: gzip` | (a) 415, (b) 406, (c) 415; J, F(invalid_primitive) |
| N22 | ref §3 | `Authorization: Bearer example-token` on a valid offer | 200 J as N01; no credential echo, no `Set-Cookie` |
| N23 | ref §4 ph.4 | invalid JSON and `Origin: https://other.example` together | 400 J, F(invalid_json) (body scan before Origin) |
| H01 | §3, #412 | live POST `/api/v1/negotiate` through the host on loopback, E {} | `HTTP/1.1 200 OK`, `Content-Length: 47`, `Connection: close`, J, N01 body |
| H04 | §3, D3 | as H01 while storage is inactive (installation route not ready) | as H01: the route uses no Qt queue |
| S01 | API-02 | GET `/overlay/timer`, synthetic page P1 built in | 200 P, body P1 byte for byte |
| S02 | API-02 | GET `/overlay/progress`, synthetic page P2 built in | 200 P, body P2 byte for byte |
| S03 | stale | built without overlay output; GET `/overlay/timer` | 503 J, F(unavailable) |
| S04 | ref §1, D2 cut | POST `/overlay/timer` through the host | Listener 400 and close |
| S05 | D11 | GET `/overlay/timer?k=00` through the host | Listener 400 and close; no page bytes |
| S06 | #451 | `built()` of this build | two pages in `targets` order; bytes equal the tracked `web/overlay/output/timer.html` and `progress.html` |
| M01 | API-02 (doc) | `docs/compatibility.md` | one row: desktop 0.1.0, server 0.1.0, api.v1; reviewer-checked, no test |
