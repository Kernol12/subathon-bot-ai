# TWITCH-001c (#1118) examples

Contract: `server/include/subathon/server/twitch_http_adapter.hpp` (rules and limitations) and
`server/include/subathon/server/detail/twitch_http_loopback.hpp` (test seam). Rows of draft
contract-draft-7e4741e4 with its four errata, advisor decision 1118.1 (N10). Synthetic values
only, built at runtime (333.52); no request leaves 127.0.0.1.

Fixture: the loopback peer is a TLS server on 127.0.0.1 with a certificate for the row's host,
signed by a test CA that the CTest setup fixture `twitch-001c.certificates` generates with the
openssl CLI under the build tree. The peer records each accepted connection, each completed
handshake and the raw bytes it received. `<A>` (access token), `<S>` (client secret) and `<R>`
(refresh token) are 40-byte values from a fixed seed. "Peer saw nothing" = zero accepted
connections; "no app bytes" = no completed handshake and no received byte. T = the row's
deadline + 1000 ms. Unless a row says otherwise: deadline 5000 ms, default bounds, and the
request is validate: GET `https://id.twitch.tv/oauth2/validate` with `Authorization: OAuth <A>`,
whose wire form is `GET /oauth2/validate HTTP/1.1` CRLF `Host: id.twitch.tv` CRLF
`Authorization: OAuth <A>` CRLF `Accept-Encoding: identity` CRLF `Connection: close` CRLF CRLF.
"Peer got the request" = one connection, one handshake, exactly that wire form received.
Bounded rows use `max_header_bytes` 128 and `max_body_bytes` 64; header bytes are every
non-body byte (status lines, field lines, the empty lines ending them, chunk-size lines, chunk
CRLFs, trailers).

## Kept behaviour

| Row | Test | Given | Expected |
| --- | --- | --- | --- |
| B1 | `b1-token-post` | POST `https://id.twitch.tv/oauth2/token`, header `Content-Type: application/x-www-form-urlencoded`, body `grant_type=client_credentials&client_id=cid-A&client_secret=<S>`; peer answers `200`, `Content-Length` = the body's size, body `{"access_token":"<A>"}` | peer received exactly `POST /oauth2/token HTTP/1.1` CRLF `Host: id.twitch.tv` CRLF `Content-Type: application/x-www-form-urlencoded` CRLF `Content-Length: 100` CRLF `Accept-Encoding: identity` CRLF `Connection: close` CRLF CRLF body (one connection, one request); result `{200, [("Content-Length", <that size>)], body}` |
| B2 | `b2-validate-get` | validate; peer answers `401` with `Content-Length: 0` | peer got the request (no `Content-Length` line); result `{401, [("Content-Length","0")], ""}` |
| B3 | `b3-helix-create` | #341 `create_request(cheer, "1001", "s-1")` plus `Authorization: Bearer <A>` and `Client-Id: cid-A`, to `api.twitch.tv`; peer answers `202`, `Content-Type: application/json`, `Content-Length`, body `{"data":[{"id":"sub-1","status":"enabled","type":"channel.cheer","version":"1"}]}` | peer received exactly `POST /helix/eventsub/subscriptions HTTP/1.1`, `Host: api.twitch.tv`, `Content-Type: application/json`, `Authorization: Bearer <A>`, `Client-Id: cid-A`, `Content-Length: <n>`, `Accept-Encoding: identity`, `Connection: close`, empty line, then `{"type":"channel.cheer","version":"1","condition":{"broadcaster_user_id":"1001"},"transport":{"method":"websocket","session_id":"s-1"}}`; result `{202, [("Content-Type","application/json"),("Content-Length",<size>)], body}` |
| B4 | `b4-chunked-trailer` | reply `200`, `Transfer-Encoding: chunked`, chunks `5` `hello`, `6;ext=1` ` world`, `1` `!`, last chunk, trailer `X-T: 1` | `{200, [("Transfer-Encoding","chunked")], "hello world!"}`; `X-T` not in the headers |
| B5 | `b5-interim-dropped` | reply `103 Early Hints` with `Link: </s.css>; rel=preload`, then `200`, `Content-Length: 2`, `ok` | `{200, [("Content-Length","2")], "ok"}` |
| B6 | `b6-redirect-returned` | reply `302`, `Location: https://id.twitch.tv/other`, `Content-Length: 0` | `{302, [("Location","https://id.twitch.tv/other"),("Content-Length","0")], ""}`; peer got the request: one connection, one request, nothing sent to `/other` |
| B7 | `b7-error-statuses` | replies `400 Bad Request`, `404 Not Found`, `503 Service Unavailable`, `599 Custom`, each with `Content-Length: 4` and body `e<status>` (separately) | each `{<status>, [("Content-Length","4")], "e<status>"}` |
| B8 | `b8-fields-in-order` | reply `200` with fields `X-A: 1`, `x-a: 2`, `Set-Cookie: c=1`, `Content-Length: 0` | `{200, [("X-A","1"),("x-a","2"),("Set-Cookie","c=1"),("Content-Length","0")], ""}` |
| B9 | `b9-empty-bodies` | reply `204 No Content` with no fields; separately `200` with `Content-Length: 0` | `{204, [], ""}`; `{200, [("Content-Length","0")], ""}` |
| B10 | `b10-consecutive-connections` | two consecutive validate exchanges on one adapter; peer answers `200`, `Content-Length: 2`, `ok` | both `{200, [("Content-Length","2")], "ok"}`; two connections, each exactly the validate wire form (with `Connection: close`) |
| B11 | `b11-concurrent-exchanges` | GET `…/oauth2/validate?n=1` and `…?n=2` at once from two threads; the peer holds both replies until both requests have arrived, then answers `r1` / `r2` by target | `{200, [("Content-Length","2")], "r1"}` and `… "r2"` on the matching threads; two connections |
| B12 | `b12-exact-bounds` | bounds 128/64: a header section of exactly 128 bytes (`Content-Length: 2`, `X-Pad: ` + 81 × `p`, body `ok`); separately a 64-byte body by `Content-Length`; separately by one 64-byte chunk | `{200, [("Content-Length","2"),("X-Pad",<pad>)], "ok"}`; `{200, [("Content-Length","64")], <64 bytes>}`; `{200, [("Transfer-Encoding","chunked")], <64 bytes>}`; peer got the request each time |

## `not_sent` (no request byte handed to the TLS layer)

| Row | Test | Given | Expected |
| --- | --- | --- | --- |
| N1 | `n1-closed-port` | route to a closed loopback port | `not_sent` |
| N2 | `n2-unresolvable-name` | route address `nowhere.invalid` | `not_sent`; peer saw nothing |
| N3 | `n3-untrusted-ca` | peer certificate for `id.twitch.tv` signed by a CA the adapter does not trust | `not_sent`; peer saw no app bytes |
| N4 | `n4-wrong-name` | peer certificate for `example.invalid`, trusted CA | `not_sent`; peer saw no app bytes |
| N5 | `n5-silent-handshake` | peer accepts TCP and never answers the handshake; deadline 500 ms | `not_sent` within T; the peer accepted one connection |
| N6 | `n6-refused-urls` | URL `http://id.twitch.tv/x`; `https://other.invalid/x`; `https://id.twitch.tv:443/x`; `https://u@id.twitch.tv/x`; `https://id.twitch.tv/x#f`; `https://id.twitch.tv` (each separately) | `not_sent` each; peer saw nothing |
| N7 | `n7-refused-headers` | validate plus a header named `Host`, `content-length`, `Transfer-Encoding` or `Connection`; a name `A B`; a value with CR, LF or NUL (each separately) | `not_sent` each; peer saw nothing |
| N8 | `n8-refused-methods` | method `PUT`; `GET` with body `x=1` (each separately) | `not_sent` each; peer saw nothing |
| N9 | `n9-zero-deadline` | validate with `deadline` 0 ms | `not_sent`; peer saw nothing |
| N10 | `n10-alpn-offer` | the peer reads the first TLS record (ClientHello) and closes | `not_sent`; the ALPN extension data is exactly `00 09 08` `http/1.1` (one protocol, `http/1.1`; no `h2`) |

## `outcome_unknown` (a request byte was handed over)

| Row | Test | Given | Expected |
| --- | --- | --- | --- |
| U1 | `u1-silent-after-request` | peer reads the request and never answers; deadline 500 ms | `outcome_unknown` within T; peer got the request |
| U2 | `u2-reset-after-request` | peer resets the connection after reading the request | `outcome_unknown`; peer got the request |
| U3 | `u3-close-before-reply` | peer closes cleanly before any reply byte | `outcome_unknown`; peer got the request |
| U4 | `u4-header-over-bound` | bounds 128/64: a final header section of 129 bytes (`X-Pad` 82 × `p`); separately 129 header bytes via a `103` with `X-Pad` 54 × `q` and a `200` with `Content-Length: 0`; separately via a chunked `ok` and trailer `X-T` 65 × `r` | `outcome_unknown` each; peer got the request |
| U5 | `u5-body-over-bound` | bounds 128/64: `Content-Length: 65` with 65 bytes; chunks of 64 and 1 byte; `Content-Length: 1000` with no body sent | `outcome_unknown` each; peer got the request |
| U6 | `u6-early-end` | then a clean close: `Content-Length: 10` with 5 bytes; inside a chunk (`5` `hel`); after `5` `hello` CRLF, before the last chunk | `outcome_unknown` each; peer got the request |
| U7 | `u7-malformed-replies` | deadline 2000 ms: `HTTP/2 200`; status `99`, `600` or `2x0`; a field line `NoColon`; an obs-fold; `Content-Length` 1 and 2; `Content-Length: 5` with `Transfer-Encoding: chunked`; `Transfer-Encoding: gzip, chunked`; chunk size `zz`; chunk size `10000000000000000` (2^64); a `200` with no framing and a clean close (each separately) | `outcome_unknown` each; peer got the request |

## Erasure (333.48 pattern; heap scan of operator new/delete; window 12 bytes)

The suite replaces every global operator new/delete form and scans each freed block before
release, and every live block after cleanup. "Cleanup" is what the service does: it wipes the
request strings and the result's body and field values over their whole capacity, then destroys
them. Each row passes when no scanned block holds a 12-byte window of a listed synthetic value.

| Row | Test | Given | Expected |
| --- | --- | --- | --- |
| E1 | `e1-body-token` | B1 with `<A>` in the `Content-Length` reply body | the B1 result; no window of `<A>` in any freed or live block |
| E2 | `e2-field-token` | reply `200`, `X-Token: <A>`, `Content-Length: 2`, `ok` | `{200, [("X-Token",<A>),("Content-Length","2")], "ok"}`; same, for `<A>` |
| E3 | `e3-chunk-split-token` | chunked reply `{"access_token":"<A>"}` split after byte 30, inside `<A>` | `{200, [("Transfer-Encoding","chunked")], the joined body}`; same, for `<A>` |
| E4 | `e4-over-bound-token` | `max_body_bytes` 64; `Content-Length: 65` with `<A>` in the first 64 bytes | `outcome_unknown`; peer got a request; same, for `<A>` |
| E5 | `e5-stalled-token` | `Content-Length: 100`; 60 bytes with `<A>` sent, then a stall; deadline 500 ms | `outcome_unknown`; peer got a request; same, for `<A>` |
| E6 | `e6-request-secrets` | POST body `grant_type=refresh_token&refresh_token=<R>&client_id=cid-A&client_secret=<S>`; separately validate with `<A>`; each answered `200`, `Content-Length: 2`, `ok` | `{200, [("Content-Length","2")], "ok"}` each; same, for `<S>` and `<R>`, and for `<A>` |
| E7 | `e7-refused-request-secret` | a POST whose header value holds LF (N7), body carrying `<S>` | `not_sent`; peer saw nothing; same, for `<S>` |
| P1 | `p1-freed-copy-found` | control: an unwiped `std::string` copy of `<A>` freed during the flow | found (the scan bites) |
| P2 | `p2-live-copy-found` | control: a copy of `<A>` still live after cleanup | found |
| P3 | `p3-fragment-window` | control: a 12-byte piece of `<A>` padded with other bytes; an 11-byte piece | found; not found |

## Environment control

| Row | Test | Given | Expected |
| --- | --- | --- | --- |
| C1 | `c1-tls-backend` | `QSslSocket::supportsSsl()` and the active backend | true, and the active backend is `openssl`; every other adapter row first checks `supportsSsl()` and fails visibly without it |
