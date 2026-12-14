# Bundled edge upstream read deadline — proposal v1

DEPLOYMENT #1206 (`mvp`), contract stage C1; identity `subathon.bundled-edge-upstream.v1`.
Authority: owner decision **AK = D, "proxy yes"** (#604 comment 7476664138), which leaves the
choice between (a) and (b) to this contract (§5), advisor 604.3
(#604 comment 7474884844) and board.81 (#1206 comment 7484836389); specification v0.45 §16,
DEP-05; research `build/evidence/604/research-f2/findings.md` (sha256 `f6bc0f9a…`). Base main
`aa6576867b6637bd795ec40deb818e1e64eddcb3`. Tier A. DOCUMENT ONLY: no template, script, test
or runtime change is made here; the tests and implementation stages of #1206 follow.

## 1. Scope and placement

This contract fixes two keys of the admitted bundled-edge template `deploy/caddy/caddy.json`,
the upstream `read_timeout` and `response_header_timeout`, and the readiness check that
guards them. No existing contract owns those keys:
[session transport v1 R2](session-transport-v1.md) (ST) assigns the exact configuration to
DEPLOYMENT-007 (ST l.157–162) and lists the server timeouts and upstream buffers, not the
upstream timeouts (ST l.254); DEPLOYMENT-007 (#593) kept its case table as build evidence and
its rules in `deploy/caddy/README.md`, with no file under `docs/contracts`. The correction also
updates [auth-route transport budget v1](auth-route-transport-budget-v1.md) (M). ST,
[account ingress v1](account-ingress-v1.md) (AI), and
[host-auth-continuations v1](host-auth-continuations-v1.md) retain their existing text.
The Caddy configuration inside `tests/session_010/edge_capture_driver.py`
l.136–188 (`edge_config`; transport l.164–168) is a
SESSION-010 test fixture, not an admitted profile, and stays unchanged.

**Sources.** Every upstream claim cites a pinned file by line. Caddy at
`551f793700fe1550845c824470b623fd1aa03d36` (v2.10.2, the admitted binary's `vcs.revision`,
`THIRD_PARTY_NOTICES.md` l.24–29): `HT` = `modules/caddyhttp/reverseproxy/httptransport.go`,
`RP` = `…/reverseproxy/reverseproxy.go`, `SG` = `…/reverseproxy/streaming.go`, `CS` =
`modules/caddyhttp/server.go`, `CL` = `modules/caddyhttp/logging.go`, `CA` =
`modules/caddyhttp/app.go`. Go at
`6e676ab2b809d46623acb5988248d95d1eb7939c` (tag go1.25.0, the binary's toolchain): `GT` =
`src/net/http/transport.go`, `GS` = `src/net/http/server.go`, `GR` = `src/net/http/request.go`,
`GN` = `src/net/net.go`. URLs and sha256 of the fetched bytes:
`build/evidence/1206/c1-author/sources.txt`.

## 2. The defect (Finding 2), with lines

- `caddy.json` l.48 sets the upstream transport `"read_timeout": "15s"`. Caddy wraps every
  dialed TCP connection when a read or write timeout is positive (HT:347–356), and its `Read`
  sets `now + read_timeout` before every read (HT:788–798). Keep-alive is on: there is no
  `keep_alive` member, so Caddy's defaults apply (HT:206–212) and `DisableKeepAlives` stays
  false (HT:444–446).
- Go starts the read loop when the connection is dialed (GT:1944). Between responses the loop
  blocks in `pc.br.Peek(1)` (GT:2273–2283), which reads through the wrapped connection
  (GT:2115–2126), so an idle pooled connection holds one read whose deadline was set when it
  went idle. Go's transport sets no deadline of its own (no `Set*Deadline` call in GT). A
  deadline set before a Read applies to "any currently-blocked Read call" (GN:170–172).
- Reuse checks only `isBroken` and `IdleConnTimeout` (GT:1180–1197); nothing re-arms the read.
  Let `P` be the start of the pending wrapped socket read. In B its deadline is `P + 15 s`,
  leaving `P + 15 s − W` after the write if the read is still pending. On a fresh connection,
  the first-response `P` is the initial `Peek` socket read after dialing (GT:1940–1946,
  2273–2283). A failed first read becomes `transportReadFromServerError` (GT:2288–2293). After
  bytes have been written upstream, Go returns this timeout for a non-replayable request
  (GT:716–731, 832–844, 2218–2223). Caddy selects 504 for this timeout and calls `WriteHeader`
  (RP:481, RP:1368–1375; CS:449), with no error routes (CS:400, CL:196–199). Once Go enforces
  the downstream HTTP/1.1 write deadline, the socket cannot send the selected status
  (GS:1029–1032, 1700–1710, 2116–2117; GN:149–160). A replayable request (GET, HEAD, OPTIONS,
  TRACE, or an `Idempotency-Key` / `X-Idempotency-Key` header, with no body or a `GetBody`;
  GR:1534–1548) on a reused connection can be sent again on another connection, subject to
  cancellation, rewind and connection acquisition (GT:665–696, 733–741, 785–844). See §8 for
  the separate nothing-written retry.

## 3. Decision: option (a), no upstream `read_timeout`

**D1. Template.** The `reverse_proxy` transport of the admitted template has no `read_timeout`
member, and its `response_header_timeout` is 16 s, 1 s above the server `write_timeout` (§6).
Nothing else changes: keep-alive stays at Caddy's default (no `keep_alive` member) and every
other member and value stays as at the base. The edit is exactly two lines of `caddy.json`.
l.46: old `"dial_timeout": "3s", "response_header_timeout": "15s",`, new
`"dial_timeout": "3s", "response_header_timeout": "16s",`. l.48: old
`"max_conns_per_host": 64, "read_timeout": "15s", "write_timeout": "15s",`, new
`"max_conns_per_host": 64, "write_timeout": "15s",`. With those edits and no other byte
changed, the template's sha256 is
`e0f06e6e1d0a49bb9bc1564d576063ebf91a7f91c7a1a5f0c82ac19a3188fcad`
(computed from the stated bytes, not from a Caddy run); `TEMPLATE_SHA256` at
`edge_admission.py:35` takes the sha256 of the committed bytes. This is a new admission
(ST l.162; `deploy/caddy/README.md` l.13).

**D2. Readiness check C12** (§5) refuses any loaded upstream transport member outside the
admitted set, so a `read_timeout` or `keep_alive` member cannot reach READY.

**D3. Auth-budget admission record.** D1 arms no upstream socket read deadline. The 16 s
response-header timer begins after the successful upstream write notification, which follows
the server arming its downstream write deadline (GT:2600–2621, 2834–2849; GS:1029–1032,
2031, 2108–2109; M §5 K2), so its expiry is due no earlier than `T_hdr + 16 s`, at least 1 s
after the configured server write deadline `T_hdr + 15 s` (§6). Dial, slot wait and upstream
write retain the separate behavior in §4. This proves M §3's first-byte admission condition
(l.113–120). The D1 template identity is eligible for registration by #606 after #1206's
implementation and new admission merge, subject to M §3's remaining requirements. The base
identity remains unavailable.

**Reasons.**
1. (a) removes the cause. With `read_timeout` absent, `ReadTimeout` is 0, and `Read` sets no
   deadline (`if c.readTimeout > 0`, HT:789); HT:790 is the only read-deadline call in HT and
   RP. The wrapper remains for the write timeout (HT:349) and does not affect reads.
2. (b) changes the forwarded request. With `DisableKeepAlives`, Go adds `Connection: close` to
   every forwarded request (GT:2788–2792). ST §1.1 admits only the transformations its table
   enumerates; the one added field is `Via`, counted occurrence by occurrence (ST l.171–172).
   An added `Connection` occurrence would need an ST revision, new SESSION-010 counts and a new
   expected head in every `tests/deployment_007` forwarding row (`edge_harness.py` l.42–43,
   l.591–594). That is a change to a merged contract, outside this task.
3. (b) also costs one upstream dial per request (`dial_timeout` configured to 3 s, HT:216–221)
   and one application accept per request, with no reuse (GT:1052–1054, GT:1148–1151).
4. (a) costs the edge's per-read bound on the upstream response body (§4 rows 8–9). The
   connection count stays bounded (64, `max_conns_per_host`), and the only admitted upstream is
   the application (README l.43), whose own deadlines end a stalled exchange (§7 U16).

**Third option, rejected.** Keeping a read timeout longer than `IdleConnTimeout + 15 s`
would rely on the idle timer firing on time (GT:1131–1140, an `AfterFunc`) and on the wall
clock (`idleAt.Round(0)`, GT:1183). Neither is bounded by source, and (a) depends on neither
property.

## 4. What stays bounded

`T_hdr`: the time Go samples to arm the server write deadline when `readRequest` returns. `W`:
Caddy finished writing the request to the upstream. B = base template; (a) = D1; (b) = no
keep-alive, for comparison.

| # | Phase | B (base) | (a) chosen | (b) |
| --- | --- | --- | --- | --- |
| 1 | Dial | 3 s (`dial_timeout`, HT:216–221) | same | same, every request |
| 2 | Wait for a slot at `max_conns_per_host` 64 | request context only (GT:1540–1556, GT:1562–1589; M K5) | same | same |
| 3 | Write to upstream | 15 s per write (HT:800–810) | same | same |
| 4 | Response head after `W` | 15 s from receipt of the successful write notification (`response_header_timeout`, GT:2834–2849); when Go handles the header timer's expiry, Go closes the upstream and Caddy selects 504 (GT:2863–2868; RP:1368–1375) | as B with 16 s (D1; HT:384): it expires at least 1 s after the configured server write deadline `T_hdr + 15 s` (§6) | as B |
| 5 | First byte, reused connection idle `t` | `P + 15 s`, leaving `P + 15 s − W` after the write (§2) | row 4 only | no reuse |
| 6 | First byte, fresh connection | `P + 15 s`, P the initial `Peek` read after dialing (§2), and row 4 | row 4 only | `P + 15 s`, P after the dial made for this request after `T_hdr` (GT:1607–1626), and row 4 |
| 7 | Stall before the head | row 4 and the applicable row 5 or 6 | row 4 | rows 4 and 6 |
| 8 | Gap between body reads after the head | 15 s per read | **none at the edge** | 15 s per read |
| 9 | Body stalled after the head | a blocked upstream body read has a 15 s deadline from that read's start (HT:788–798) | no upstream body-read deadline. A downstream write error can end the copy when a write is attempted. A silent upstream can hold the read until request cancellation (U10), upstream closure or process exit. Graceful shutdown alone supplies no cutoff (CA:119–125, 685–715; GS:3159–3165) | as B |
| 10 | Idle pooled connection | the pending idle read has a 15 s deadline and Go closes when it handles the failure (GT:2278–2279) | the idle timer is configured for 2 min (`IdleConnTimeout`, HT:209) and Go also rejects aged entries at reuse; at most 32 retained idle per host (HT:210; GT:1115–1117, 1131–1140, 1165–1197); or upstream close | no idle pooling |
| 11 | Edge server side | `read_header_timeout` 10 s; `read_timeout` 15 s until successful request-body EOF, or handler entry with no request body remaining (U11); `write_timeout` from `T_hdr` (U12); `idle_timeout` 30 s | same | same |
| 12 | Replay of a replayable request (§2, §8) | yes, also on Finding-2 timeouts | yes on other first-read failures of a reused connection (e.g. an upstream close racing reuse) | never (GT:822–831) |

Under (a), connection and storage stay finite (ST l.255): at most 64 upstream connections per
host and 32 idle, and the inbound cap `SUBATHON_EDGE_NOFILE`. A downstream write attempted
after Go enforces the server write deadline fails (U12, U20).

## 5. Edge admission changes (DEPLOYMENT-007, #593)

**Template and pin.** D1 as stated. `launch` gains no code. Passing the base template as
CONFIG now refuses `config-unadmitted` (its rendering differs from the admitted one,
`edge_admission.py` l.307–310).

**New check C12 in `ready`** (`_facts`, `edge_admission.py` l.430–450). Admitted upstream
transport members, `UPSTREAM_KEYS`, exactly these ten JSON keys: `protocol`, `versions`,
`compression`, `dial_timeout`, `response_header_timeout`, `read_buffer_size`,
`write_buffer_size`, `max_conns_per_host`, `write_timeout`, `max_response_header_size`.

- C12 holds when, for every `reverse_proxy` handler in the loaded copy, every key of its
  `transport` object is in `UPSTREAM_KEYS`. Keys compare as whole JSON strings: exact
  code-point equality, no case folding, no trimming. A missing `transport` counts as no keys.
  With no `reverse_proxy` handler C12 holds, and C6 alone refuses (one leaf per input).
- It accepts: the admitted set; any subset of it (a missing `max_conns_per_host` is C6's
  refusal, not C12's).
- It refuses: `read_timeout` with any value (`"15s"`, `"0s"`, `0`); `keep_alive` with any
  value, including `{"enabled": false}`; any near-miss key such as `Read_Timeout`,
  `READ_TIMEOUT`, `read_timeout ` (trailing space), `read-timeout`, `readtimeout`; any other
  key; and a second `reverse_proxy` whose transport has such a key while the first is clean.
- Order: C12 is placed directly after `C7` in the `checks` dict, so the fixed failure line
  order becomes `… C6, C7, C12, servers, C1-C5, C11, h1` (README l.122–123 updated with it).
- Unchanged: C6, C7, C1–C5 (the server `read_timeout` 15 s stays), K1–K6, A1, V1, L1–L3.

**Tests the next stage writes or revises** (rows in §6):
- `test_edge_profile.py` `V-up-rt` (l.65–68, l.76) asserts "positive and finite"; it becomes
  "`read_timeout` not a member of the transport". A new `V-up-keys` asserts the transport's
  key set equals `UPSTREAM_KEYS`. `V-up-rht` and `V-up-wt` are unchanged.
- `test_edge_gate.py` FACTS (l.220–244) gains the C12 rows of E16 through S-pin; `F-C6-none`
  and `F-servers` keep their lines.
- Unit rows on the shipped `_facts` (pure, as the `ancestor_ok` rows, `test_edge_admission.py`
  l.314–333) cover the E17 near-miss keys without starting Caddy, because whether Caddy loads
  such a key is not traced (U17).
- Behaviour rows E01–E13 need a test-only upstream that keeps connections open, delays its
  answer and records dispatches and connection identity. Rows with idle ≥ 14 s are slow.

**Ruling touched.** The case-table reading "the other three transport timeouts positive and
finite (ST l.255 finite work; Go's 0 is no timeout)" (`test_edge_profile.py` l.8–9, #593
case table v3 §6, under 593.24 Q9) is replaced for `read_timeout` only by "absent". Owner AK
authorized the proxy task: "Its own contract chooses between no upstream `read_timeout` on
pooled connections and no upstream keep-alive" (#604 comment 7476664138). The #1206 brief and
board.81 authorize this contract's choice, (a), which replaces the upstream `read_timeout`
predicate with absence. Advisor 593.25 Q1 concerns the server C1–C5 timeouts and is untouched.

## 6. Examples

Independent document oracles, not tests. **Defaults:** template D1 unless "B" is named; one
client request at a time over the admitted TLS path. Each row starts with an isolated HTTP/1.1
TLS client and upstream. A pooled row primes exactly one idle upstream socket. The fixture
fully writes each request, keeps the upstream open and has no unrelated I/O failure. The
upstream sends one final 200 with `Content-Type: application/octet-stream`, the stated
`Content-Length` and the stated body (by default `Content-Length: 4` and 4 body bytes), unless
the row overrides it. The client's request carries no `Idempotency-Key` or
`X-Idempotency-Key` header; "head at `W + x`" means the head and body are sent `x` s after
`W`; "idle `t`" means the previous exchange on the same upstream connection ended `t` s before
this request is forwarded. `W` is per attempt. For E01–E09 and E13, establish the first `W`
within 0.1 s of the server arming its write deadline. For a pooled B row, establish the pending
first-response read's `P` within 0.1 s of `W − idle`. For a fresh B connection, establish its
initial `Peek` read's `P` within 0.1 s of `W`. Each E10–E12 body read has its own `P`.
Establish the next body read's `P` within 0.1 s of the preceding scripted bytes. The client
reads promptly. Outcomes: client status, dispatches seen by the upstream, and same or new
upstream connection. Exact timer equality has no oracle: each scripted event is at least 0.8 s
from the timer it is compared with, and a timer bound in an oracle (E09 D1) is checked with
that slack. For E08 and E09 D1, the configured response-header timer is due at least 1 s after
the configured server write deadline: the server arms its write deadline `T_hdr + 15 s` before
the handler dials or writes upstream (GS:1029–1032, 2031, 2108–2109), the header timer starts
only on the successful upstream write notification (GT:2600–2621, 2834–2849; HT:384; D3), and
Caddy calls `WriteHeader(504)` only after Go handles that timer's expiry (GT:2863–2868; RP:481,
1368–1375; CS:449; GS:1700–1710, 2116). The no-final-status oracle also depends on U20. The AY
probe checks whether a 504 reaches the client (1206.24).

| ID | Case | D1 oracle | B oracle (base) | Source |
| --- | --- | --- | --- | --- |
| E01 | Pooled, idle 0, POST, head at `W + 14` | 200; 1 dispatch; same connection | same (control) | §2; row 4 |
| E02 | Pooled, idle 14, POST, head at `W + 2` | 200; 1 dispatch; same connection | 504 (the read deadline at `P + 15 s` selects it); 1 dispatch; connection closed | §2; HT:789 |
| E03 | Bodyless GET. The only pooled socket has been idle for 14 s. The upstream reads the complete request on each attempt and sends the scripted head and body 2 s after that attempt's W. In B, no other idle socket is available, so Go dials a fresh connection for the second dispatch. That write completes within 0.2 s of the first-read failure. | 200; 1 dispatch; same connection | 200 after a replay: 2 dispatches of the same request, the second on a new connection | GT:808–844; GR:1534–1548; RP:662–663 (a bodyless request is sent with `Body = nil`) |
| E04 | Pooled, idle 14, POST, head at `W + 0.1` | 200; 1 dispatch | same (control) | §2 |
| E05 | Pooled, idle 15, POST, head at `W + 14` | 200; 1 dispatch; same connection | not an oracle (closure races reuse) | HT:209; GT:1180–1197 |
| E06 | Pooled, idle 29, POST, head at `W + 14` (B: the pooled connection's 15 s idle read has timed out, so B dials a new connection) | 200; 1 dispatch; same connection | 200; 1 dispatch; new connection (idle read timed out before reuse under its configured 15 s deadline) | GT:2278–2279 |
| E07 | Fresh connection, POST, head at `W + 14` | 200; 1 dispatch | same | row 6 |
| E08 | Fresh connection, POST. The upstream reads the complete request and sends no response. | Fresh upstream connection closed by the edge after one dispatch, not before `W + 14`. The client receives no final HTTP status: no status line is received before the client connection ends | The edge closes the fresh upstream connection after one dispatch when it handles an applicable timeout. Client status: unknown (U21). | GT:2863–2868; RP:1372–1375; §2 |
| E09 | Pooled, idle 14, POST; upstream reads the request and never answers | Reused upstream connection closed by the edge after one dispatch; the response-header timer expires no earlier than `W + 15 s`. The client receives no final HTTP status: no status line is received before the client connection ends | 504 (the read deadline at `P + 15 s` selects it) | rows 4, 7; §2 |
| E10 | Fresh connection, bodyless GET. The client stays connected. Head `Content-Length: 8` and 4 body bytes at `W + 1`, then silence | upstream connection still open at `W + 20` (no edge read deadline) | The stalled body read has a configured deadline of `P + 15 s`. The edge closes the upstream connection after handling the read timeout. | rows 8–9 |
| E11 | As E10, using a bodyless GET with no pipelined successor. The server has no request body remaining at handler entry (GS:2095–2099, 2298–2307). The client closes its connection at `W + 5`. | the edge then closes the upstream connection; 1 dispatch, no replay; no duration is contracted | The edge closes the upstream connection after handling the observed client disconnect or the stalled body-read timeout. One dispatch, no replay, and no closure duration is contracted. | U10 |
| E12 | Fresh connection, bodyless GET. The client stays connected. Head with `Content-Length: 3` at `W + 1`; body bytes at `W + 2`, `W + 19`, `W + 20` | the edge does not close the upstream connection during the 17 s gap; the client outcome is not an oracle (U13) | If the pending body read returns a timeout from its `P + 15 s` deadline, the edge closes the upstream connection after handling that error. Whether the late bytes arrive before enforcement is unknown. | rows 8, 11 |
| E13 | AUTH `sign_in` POST, pooled idle 14, a test upstream standing in for the host answers at `W + 3` | The test upstream's scripted status reaches the client; one dispatch | 504 (the read deadline at `P + 15 s` selects it); the upstream's answer is lost at the edge ([lost answers](auth-route-lost-answers-v1.md)) | D3; M §3 |
| E14 | Producer registration (M §3) | D1 template identity: eligible for registration by #606 after #1206's implementation and new admission merge, subject to M §3's remaining requirements | base `fe400a33…`: unknown; remains unavailable (M TB09 (i)) | D3 |
| E15 | `launch` with the D1 `caddy.json`, then `ready` | READY (exit 0) | — | §5 |
| E16 | S-pin template changes, each alone: add `"read_timeout": "15s"`; add `"read_timeout": "0s"`; add `"keep_alive": {"enabled": false}`. Separately: base `caddy.json` as CONFIG | `ready: refused: C12` each; base CONFIG: `launch: refused: config-unadmitted` | — | §5 |
| E17 | Shipped `_facts` on a tree whose transport keys are: exactly `UPSTREAM_KEYS`; each 9-key subset; each near-miss key of §5 added; two proxies, the second with `read_timeout`; `read_timeout` with the number 0; a proxy without `transport` | `C12` absent for the first two; present for the next three; for a proxy without `transport`: `C12` absent, `C6` present | — | §5 |

## 7. Capabilities relied on

| # | Behaviour | Status and source |
| --- | --- | --- |
| U1 | Caddy sets an upstream read deadline only when `read_timeout > 0` | Observed: HT:788–798 |
| U2 | The connection wrapper exists only when a read or write timeout is positive | Observed: HT:347–356 |
| U3 | Go's HTTP transport sets no connection deadline itself | Observed: no `Set*Deadline` in GT |
| U4 | An idle pooled connection holds a pending `Peek(1)` read | Observed: GT:1944, GT:2273–2283 |
| U5 | `response_header_timeout` is armed after the request write and, when Go handles the header timer's expiry, closes the connection with a timeout error | Observed: GT:2834–2849, GT:2863–2868, GT:2713–2722 |
| U6 | Caddy selects 504 for a timeout error and calls `WriteHeader`, without error routes. Once Go enforces the downstream HTTP/1.1 write deadline, the socket cannot send the selected status | Observed: RP:481, RP:1368–1375; CL:196–199; CS:400, CS:449; GS:1029–1032, 1700–1710, 2116–2117; GN:149–160 |
| U7 | Keep-alive defaults with no `keep_alive` member: 2 min idle, 32 idle per host | Observed: HT:206–212, HT:444–449; GT:1131–1140 |
| U8 | No keep-alive adds `Connection: close` and never reuses | Observed: GT:2788–2792, GT:1052–1054, GT:1148–1151 |
| U9 | Replay and nothing-written retry rule for a failed request on a reused connection, sent on another connection from the pool or by dialing; a bodyless forwarded request has `Body = nil` | Observed: GT:685–696, GT:716–740, GT:808–852, GT:1514–1516, GT:2213–2229, GT:2288–2294; GR:1534–1548; RP:662–663 |
| U10 | After successful request-body EOF, or from handler entry when the server has no request body remaining, an observed downstream disconnect cancels the upstream exchange and closes its connection, with no propagation-time guarantee | Observed: GS:687–699, GS:701–737, GS:769–775, GS:2095–2099, 2287–2307; CS:877–892 (values only); `requestbody.go:67–105`, `headers/headers.go:86–110` and `routes.go:319–332` preserve the request context on this path; RP:1275–1277, RP:865; GT:646, GT:2154–2160, GT:2395–2411, GT:2871–2881, GT:2914–2928 |
| U11 | After successful request-body EOF, or from handler entry when the server has no request body remaining, the server `read_timeout` stops applying: the background read clears the deadline | Observed: GS:1012–1032, GS:1085–1087, GS:687–699, GS:2095–2099, 2298–2307 |
| U12 | The server write deadline is `T_hdr + write_timeout`, cleared after the handler; once Go enforces it, it bounds downstream socket writes (U20), and its expiry alone does not cancel a handler blocked on an upstream read | Observed: GS:1029–1032, GS:2117; CA:459–463; GS:4058–4070 |
| U13 | For ordinary, non-SSE, known-length HTTP/1.1 responses with `flush_interval` unset, the body copy initiates no flush timer and passes bytes to the downstream response writer as it reads them | Observed: SG:235–256, SG:275–313, SG:317–360; GS:1700–1710; what Go's response buffering sends to the client then is not traced: §6 makes no wire-status or body-delivery assertion for E10–E12 |
| U14 | `stream_timeout` does not apply to ordinary responses | Observed: used only in the switched-protocol copy (SG:60, SG:207–230; RP:144–146); not configured |
| U15 | Whether the forwarded request carries `GetBody` (replay of a POST with a body) | Unknown |
| U16 | The application ends its own stalled exchanges | Contracted: finite accept, idle, request and output anchors, no immortal peer (`api-host-listeners-v1.md` l.271–274); observed 5000 ms each in the shipped composition (`api_host_drogon.cpp` l.545–548, order `bounded_http.hpp` l.79). Not a safety input of this contract |
| U17 | Caddy's JSON key matching (exact or case-folded) | Unknown; C12's exact allowlist does not need it |
| U18 | The admitted binary is built from the pinned sources | Contracted: `THIRD_PARTY_NOTICES.md` l.24–29; `edge_admission.py:34` |
| U19 | Timer outcome at exact equality | Unknown; never an oracle |
| U20 | Go has enforced the server write deadline by the time a downstream socket write is attempted at least 1 s after the configured deadline (E08, E09 D1) | Unknown by source: the pinned files give no upper bound on runtime handling delay. The AY probe checks for a client-visible 504 in E08 and E09 D1 (1206.24) |
| U21 | Whether a final status reaches the client in E08 B, where the first upstream cutoff may be due just after the configured downstream write deadline (§4 rows 4 and 6). | Unknown by source: the pinned files do not order their handling (advisor 1206.21); not measured; no test asserts it (B is not admitted once D1 is, §5) |

Totals: 2 contracted (U16, U18), 14 observed (U1–U14), 5 unknown (U15, U17, U19, U20, U21).

## 8. Limits, observations and gates

- Unchanged: the slot wait behind `max_conns_per_host` (M K5, K7) and the delay before the
  host's first byte, both accepted under AK.
- Pre-existing, not fixed here: Go's replay of a replayable request (U9, §4 row 12). D1 removes
  its Finding-2 trigger; an upstream close racing reuse remains one.
- Reading relied on: ST l.254 'no … retries' as read by #593 (V-no-retries: no
  `load_balancing`), which does not cover Go's transport replay. Whether it should is the
  question of #1221 (advisor 1206.2); (b) would remove the replay but conflicts with ST §1.1.
- Stated limit (advisor 1206.2; follow-up #1221): Go's transport replay is not excluded. On
  this HTTP/1.1 transport, after `nothingWrittenError` on a reused connection, before any
  `isReplayable` check (l.832–837), Go 1.25.0 can retry if the outgoing body length is zero or
  `GetBody` is available. After a write, a reused connection can trigger replay on
  `transportReadFromServerError` or `errServerClosedIdle` if the request is replayable
  (transport.go `shouldRetryRequest` l.808–852; GT:2213–2229, 2288–2294). Go obtains another
  connection from the pool or by dialing (GT:685–696, 733–740, 1514–1516). An attempt on a
  fresh connection is never retried (l.822–830). Replayable means no body
  or a `GetBody`, and a GET, HEAD, OPTIONS or TRACE method or a client-supplied
  `Idempotency-Key` or `X-Idempotency-Key` header (request.go `isReplayable` l.1535–1547).
  The application can receive the request more than once. Whether Caddy's proxied request
  carries `GetBody` under `request_buffers` 0 is unknown (U15), so a request with a body is
  not claimed replay-free. No test derived from this contract asserts that replay is absent.
  The dispatch counts and E11's "no replay" in §6 are not such assertions. E03's B cell asserts
  a replay; its second dispatch is on a fresh connection and is not re-sent (l.822–830). Every
  other §6 cell that asserts a dispatch count or no replay has no trigger above (a fresh
  connection, l.822–830; or a reused connection that
  the upstream keeps open, on which no write fails and no first-byte read fails; E09's fully
  written POST is not replayable and is not retried, l.837) or sends a fully written request
  that is not replayable under the §6 defaults (the B cells of E02, E09 and E13).
- For M's other edge capabilities: U11 traces M K10 (the server `read_timeout` no longer
  applies after successful body EOF); U9 traces Go's replay rule for M K9. After bytes have
  been written upstream, a login POST with a body is replayed
  only with `GetBody` (U15, unknown) and a client-sent `Idempotency-Key` or
  `X-Idempotency-Key` header, so K9 stays unknown. M l.170–171 describe the base template;
  for the D1 template id, D3 replaces them.
- No change under `tools/`; under `.github/` only the routine enrolment of the new test module in its existing
  CI job, and any change the owner decides. Tests and implementation are separate tier A stages of #1206; the
  tests stage writes the case table from §5–§6. #606 may then register the producer with the D1 identity,
  after #1206's implementation and new admission merge (D3), and #585 keeps its own gates. Full release scope,
  all seven integrations, the three rate providers and the alternative proxy (#1068) stay required.
