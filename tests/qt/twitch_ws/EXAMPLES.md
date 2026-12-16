# TWITCH-WS (#1347) examples

Contract: `server/include/subathon/server/websocket_client.hpp` (rules and limitations) and
`server/include/subathon/server/detail/websocket_client_loopback.hpp` (test seam). Rows of the
scope draft (scope-33d57004) with advisor decision 1347.1 (Q1-Q9). Sources: R = RFC 6455,
S = the #1347 scope lines 7736844093 and 7737007295 as corrected under 1347.1 Q1 (#1347 comment
7760155204), H = the header.

Fixture: one in-process TLS peer on 127.0.0.1 in the test's own event loop. It answers the
upgrade itself (RFC 6455 4.2.2: `101`, `Upgrade: websocket`, `Connection: Upgrade`,
`Sec-WebSocket-Accept`), records every byte it decrypts, decodes the client's masked frames and
writes its own well-formed unmasked frames. It answers a Close frame with a Close frame
carrying the same status and then closes TCP, and a ping with a pong carrying the same payload.
Its certificate is for IP 127.0.0.1, signed by a test CA that the CTest setup fixture
`twitch-ws.certificates` generates with the openssl CLI under the build tree; the loopback port
trusts that CA only. Other identities: `wrong` (DNS `example.invalid`, test CA) and `rogue`
(IP 127.0.0.1, a second CA). P = the peer's port; ids start at 1. "No upgrade bytes" = the peer
decrypted no byte. "Within T" = the row's bound plus 1000 ms. End values are written
`{close_code, http_status, retry_after}` with `-` for absent. Every row also checks that no event
reached the sink inside `execute` and that every event came on the port's thread.

## Kept behaviour

| Row | Test | Given | Expected | Source |
| --- | --- | --- | --- | --- |
| B1 | `b1-open` | Open{1, `wss://127.0.0.1:P/ws?x=1`} | Opened{1} after execute returned; the peer saw one upgrade request whose request target is `/ws?x=1` | S, H |
| B2 | `b2-text-in` | peer sends text `{"a":1}`, then text `Grüße €😀` (UTF-8) | Text{1, `{"a":1}`}, Text{1, exactly those UTF-8 bytes}, in order | R 5.6, S |
| B3 | `b3-fragmented` | peer sends one 300-byte text as three frames of 100 bytes (text, continuation, continuation with FIN) | one Text{1, the 300 bytes} | R 5.4 |
| B4 | `b4-send` | Send{1, `{"type":"subscribe"}`} | the peer receives exactly one text frame, FIN, with those bytes | S (374.2 Q2) |
| B5 | `b5-binary-in` | peer sends 5 binary bytes, then text `t` | Binary{1}, then Text{1, `t`} | H (#374 Binary) |
| B6 | `b6-server-ping` | peer sends a ping with payload `srv-1` | the peer receives a pong with payload `srv-1` within 1000 ms; the port reports nothing after Opened | R 5.5.2-5.5.3, S (374.3) |
| B7 | `b7-our-ping` | Ping{1} | the peer receives exactly one ping, with an empty payload; it answers, and Pong{1} follows | R 5.5.2, S (374.2 Q2) |
| B8 | `b8-peer-close-code` | peer sends Close 4000 `bye` | Closed{1, {4000, -, -}}; the client answered with a Close frame | R 5.5.1, 7.1.5, S |
| B9 | `b9-tcp-drop` | peer aborts TCP after Opened, no Close frame | Closed{1, {-, -, -}} (no invented 1006) | R 7.1.5, H |
| B10 | `b10-local-close` | Close{1} | the peer receives exactly one Close frame with payload `03 E8` (1000, no reason); after the peer's answer, no further event for 1 within 1000 ms | R 5.5.1, 7.4.1, H |
| B11 | `b11-two-connections` | Open{1, `/c1`} and Open{2, `/c2`}; peer sends `a` on `/c1` and `b` on `/c2`; Close{1}; then Send{2, `c`} | Text{1, `a`}, Text{2, `b`}; no Closed or Failed for 2; the peer receives `c` on `/c2` | S (handoffs of #341, #374) |
| B12 | `b12-size-bound` | peer sends a text of exactly 1048576 bytes on `/one`, and of 1048577 bytes on `/two` (Open{2}) | Text{1, the 1048576 bytes}; Closed{2, {1009, -, -}} and no Text for 2 | H (Q2) |

## Failures before Opened

| Row | Test | Given | Expected | Source |
| --- | --- | --- | --- | --- |
| F1 | `f1-refused` | Open{1} to a loopback port with no listener | Failed{1, {-, -, -}} | H |
| F2 | `f2-untrusted-ca` | the peer presents `rogue` | Failed{1, {-, -, -}}; no upgrade bytes | H |
| F3 | `f3-wrong-name` | the peer presents `wrong` | Failed{1, {-, -, -}}; no upgrade bytes | H |
| F4 | `f4-production-trust` | the production `make_qt_port` against the peer with the test-CA certificate | Failed{1, {-, -, -}}; no upgrade bytes (no test CA in production) | H |
| R1 | `r1-upgrade-429` | the peer answers the upgrade `HTTP/1.1 429 Too Many Requests`, `Retry-After: 7`, `Content-Length: 0` | Failed{1, {-, -, -}} | H, S (Q1) |
| R2 | `r2-upgrade-502` | the peer answers `HTTP/1.1 502 Bad Gateway`, `Content-Length: 0`, `Connection: close`, and closes | Failed{1, {-, -, -}} | H, S (Q1) |
| R3 | `r3-silent-handshake` | a plain TCP peer accepts and sends nothing | Failed{1, {-, -, -}} no earlier than open_deadline_ms and within T; the peer's connection is closed | H (Q4) |

## Refusals, secrets and environment

| Row | Test | Given | Expected | Source |
| --- | --- | --- | --- | --- |
| N1 | `n1-refused-urls` | Open{1..6} with `ws://127.0.0.1:P/`, `https://127.0.0.1:P/`, `wss://u@127.0.0.1:P/`, `wss://127.0.0.1:P/#f`, the empty string, `not a url`; then Open{1, `wss://127.0.0.1:P/`} again | Failed{1}, …, Failed{6}, Failed{1}, each `{-, -, -}`, in order, after execute returned; the peer accepted no connection | H |
| N2 | `n2-unknown-ids` | Open{1}; peer sends Close 4000 and the port reports Closed{1}; then Send, Ping and Close for 1 and for 9 | no further event within 1000 ms; the peer accepted one connection and received nothing but the Close answer | H |
| L1 | `l1-url-secret` | the flows of F1, F2, R1 and B8 with path `/l1-secret-path` and query `?reconnect_token=synthetic-reconnect-token`, under a Qt message handler | their expected events; no captured message contains `synthetic-reconnect-token`, `reconnect_token` or `l1-secret-path` | S (374.3), H |
| C1 | `c1-tls-backend` | `QSslSocket::supportsSsl()`, the active backend, Open{1} to the peer | true, `openssl`; Opened{1}; the peer's negotiated protocol is TLS 1.2 or TLS 1.3 | H (as twitch-001c C1) |

23 rows. All run against in-process loopback peers on 127.0.0.1; none uses a fake port and
none reaches Twitch or StreamElements. Every peer byte is well-formed (1347.1 Q9).
