# Bundled edge upstream read deadline — proposal v1

DEPLOYMENT #1206 (`mvp`), contract stage C1; identity `subathon.bundled-edge-upstream.v1`.
Authority: owner decision **AK = D, "proxy yes"** (#604 comment 7476664138), advisor 604.3
(#604 comment 7474884844) and board.81 (#1206 comment 7484836389); specification v0.45 §16,
DEP-05; research `build/evidence/604/research-f2/findings.md` (sha256 `f6bc0f9a…`). Base main
`aa6576867b6637bd795ec40deb818e1e64eddcb3`. Tier A. DOCUMENT ONLY: no template, script, test
or runtime change is made here; the tests and implementation stages of #1206 follow.

## 1. Scope and placement

This contract fixes one key of the admitted bundled-edge template `deploy/caddy/caddy.json`
and the readiness check that guards it. No existing contract owns that key:
[session transport v1 R2](session-transport-v1.md) (ST) assigns the exact configuration to
DEPLOYMENT-007 (ST l.157–162) and lists the server timeouts and upstream buffers, not the
upstream timeouts (ST l.254); DEPLOYMENT-007 (#593) kept its case table as build evidence and
its rules in `deploy/caddy/README.md`, with no file under `docs/contracts`. This file changes
no line of ST, [account ingress v1](account-ingress-v1.md) (AI),
[host-auth-continuations v1](host-auth-continuations-v1.md) or
[auth-route transport budget v1](auth-route-transport-budget-v1.md) (M).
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
  A request forwarded on a connection idle for `t` s therefore has about `15 − t` s for its
  first response byte. A failed first read becomes `transportReadFromServerError`
  (GT:2288–2293). A non-replayable request gets the timeout error (GT:716–731), which Caddy
  maps to 504 (RP:481, RP:1368–1375) and writes with no error routes (CS:400, CS:449,
  CL:196–199). A replayable request (GET, HEAD, OPTIONS, TRACE, or an `Idempotency-Key` /
  `X-Idempotency-Key` header, with no body or a `GetBody`; GR:1534–1548) on a reused
  connection is sent again on another connection (GT:808–844, GT:733–739): a second dispatch.

## 3. Decision: option (a), no upstream `read_timeout`

**D1. Template.** The `reverse_proxy` transport of the admitted template has no `read_timeout`
member. Nothing else changes: keep-alive stays at Caddy's default (no `keep_alive` member) and
every other member and value stays as at the base. The edit is exactly `caddy.json` l.48:
old `"max_conns_per_host": 64, "read_timeout": "15s", "write_timeout": "15s",`, new
`"max_conns_per_host": 64, "write_timeout": "15s",`. With that edit and no other byte changed,
the template's sha256 is `eede3b88de4e2767fcd662acc1cfe41d077655b918729e2bd8062a736fc44e24`
(computed from the stated bytes, not from a Caddy run); `TEMPLATE_SHA256` at
`edge_admission.py:35` takes the sha256 of the committed bytes. This is a new admission
(ST l.162; `deploy/caddy/README.md` l.13).

**D2. Readiness check C12** (§5) refuses any loaded upstream transport member outside the
admitted set, so a `read_timeout` or `keep_alive` member cannot reach READY.

**D3. Auth-budget admission record.** For the template of D1, no upstream read deadline exists,
so none armed before Q is written can end Q's first response byte. The only upstream timer
before the response head is `response_header_timeout`, armed after the write completes
(GT:2834–2849), which is after the edge read Q's headers (M §5 K2), so it never ends before
`T_hdr + 15 s`. This is the record M §3 (l.113–120) requires; the D1 template is an
`edge_config` the producer may be registered with once #1206 merges. Registration stays #606.

**Reasons.**
1. (a) removes the cause. With `read_timeout` absent, `ReadTimeout` is 0, and `Read` sets no
   deadline (`if c.readTimeout > 0`, HT:789); HT:790 is the only read-deadline call in HT and
   RP. The wrapper remains for the write timeout (HT:349) and does not affect reads.
2. (b) changes the forwarded request. With `DisableKeepAlives`, Go adds `Connection: close`
   to every forwarded request (GT:2788–2792). ST §1.1 admits only the transformations its
   table enumerates; the one added field is `Via`, counted occurrence by occurrence
   (ST l.171–172). An added `Connection` occurrence would need an ST revision, new
   SESSION-010 counts and a new expected head in every `tests/deployment_007` forwarding row
   (`edge_harness.py` l.42–43, l.586–589). That is a change to a merged contract, outside
   this task.
3. (b) also costs one upstream dial per request (≤ 3 s, HT:216–221) and one application
   accept per request, with no reuse (GT:1052–1054, GT:1148–1151).
4. (a) costs the edge's per-read bound on the upstream response body (§4 rows 8–9).
   The connection count stays bounded (64, `max_conns_per_host`), and the only admitted
   upstream is the application (README l.43), whose own deadlines end a stalled exchange
   (§7 U16).

**Third option, rejected.** Keeping a read timeout longer than `IdleConnTimeout + 15 s`
would rely on the idle timer firing on time (GT:1131–1140, an `AfterFunc`) and on the wall
clock (`idleAt.Round(0)`, GT:1183). Neither is bounded by source, and (a) does not fail.

## 4. What stays bounded

`T_hdr`: the edge has read the client's request headers. `W`: Caddy finished writing the
request to the upstream. B = base template; (a) = D1; (b) = no keep-alive, for comparison.

| # | Phase | B (base) | (a) chosen | (b) |
| --- | --- | --- | --- | --- |
| 1 | Dial | 3 s (`dial_timeout`, HT:216–221) | same | same, every request |
| 2 | Wait for a slot at `max_conns_per_host` 64 | request context only (GT:1540–1556, GT:1562–1589; M K5) | same | same |
| 3 | Write to upstream | 15 s per write (HT:800–810) | same | same |
| 4 | Response head after `W` | 15 s (`response_header_timeout`, GT:2834–2849, GT:2863–2868) → 504 | same | same |
| 5 | First byte, reused connection idle `t` | `≈ W + 15 − t` (§2) | row 4 only | no reuse |
| 6 | First byte, fresh connection | `dial end + 15 s`, and row 4 | row 4 only | `dial end + 15 s` (the dial is made for this request, after `T_hdr`, GT:1607–1626), and row 4 |
| 7 | Stall before the head | as rows 4–5 | row 4: 504 at `W + 15 s` | rows 4, 6 |
| 8 | Gap between body reads after the head | 15 s per read | **none at the edge** | 15 s per read |
| 9 | Body stalled after the head | ends ≤ 15 s after the last byte | ends when the client closes (U10), the upstream closes, or Caddy stops | as B |
| 10 | Idle pooled connection | closed ≤ 15 s idle (GT:2278–2279) | ≤ 2 min (`IdleConnTimeout`, HT:209, GT:1131–1140), ≤ 32 idle (HT:210), or upstream close | none kept |
| 11 | Edge server side | `read_header_timeout` 10 s; `read_timeout` 15 s until the request body ends (U11); `write_timeout` from `T_hdr` (U12); `idle_timeout` 30 s | same | same |
| 12 | Replay of a replayable request (§2) | yes, also on Finding-2 timeouts | yes on other first-read failures of a reused connection (e.g. an upstream close racing reuse) | never (GT:822–831) |

Under (a), connection and storage stay finite (ST l.255): at most 64 upstream connections per
host and 32 idle, and the inbound cap `SUBATHON_EDGE_NOFILE`. A client write that Caddy makes
after `T_hdr + 15 s` still fails on the server write deadline (U12).

## 5. Edge admission changes (DEPLOYMENT-007, #593)

**Template and pin.** D1 as stated. `launch` gains no code. Passing the base template as
CONFIG now refuses `config-unadmitted` (its rendering differs from the admitted one,
`edge_admission.py` l.302–305).

**New check C12 in `ready`** (`_facts`, `edge_admission.py` l.425–449). Admitted upstream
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
  order becomes `… C6, C7, C12, servers, C1-C5, C11, h1` (README l.98–99 updated with it).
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
case table v3 §6, under 593.24 Q9) is replaced for `read_timeout` only by "absent", under owner
AK "proxy yes", which names this option. Advisor 593.25 Q1 concerns the server C1–C5 timeouts
and is untouched.

## 6. Examples

Independent document oracles, not tests. **Defaults:** template D1 unless "B" is named; one
client request at a time over the admitted TLS path; the upstream answers with a complete head
`Content-Length: 4` and 4 body bytes and keeps its connection open; the client's request
carries no `Idempotency-Key` or `X-Idempotency-Key` header; "head at `W + x`" means the
head and body are sent `x` s after `W`; "idle `t`" means the previous exchange on the same
upstream connection ended `t` s before this request is forwarded. Outcomes: client status,
dispatches seen by the upstream, and same or new upstream connection. Equality with a timer
(exactly 15 s) is never an oracle; margins are ≥ 0.8 s.

| ID | Case | D1 oracle | B oracle (base) | Source |
| --- | --- | --- | --- | --- |
| E01 | Pooled, idle 0, POST, head at `W + 14` | 200; 1 dispatch; same connection | same (control) | §2; row 4 |
| E02 | Pooled, idle 14, POST, head at `W + 2` | 200; 1 dispatch; same connection | 504 at about `W + 1`; 1 dispatch; connection closed | §2; HT:789 |
| E03 | Pooled, idle 14, GET, head at `W + 2` | 200; 1 dispatch; same connection | 200 after a replay: 2 dispatches of the same request, the second on a new connection | GT:808–844; GR:1534–1548; RP:662–663 (a bodyless request is sent with `Body = nil`) |
| E04 | Pooled, idle 14, POST, head at `W + 0.2` | 200; 1 dispatch | same (control) | §2 |
| E05 | Pooled, idle 15, POST, head at `W + 14` | 200; 1 dispatch; same connection | not an oracle (closure races reuse) | HT:209; GT:1180–1197 |
| E06 | Pooled, idle 29, POST, head at `W + 14` (B: the pooled connection's 15 s idle read has timed out, so B dials a new connection) | 200; 1 dispatch; same connection | 200; 1 dispatch; new connection (idle read timed out at 15 s) | GT:2278–2279 |
| E07 | Fresh connection, POST, head at `W + 14` | 200; 1 dispatch | same | row 6 |
| E08 | Fresh connection, POST, head at `W + 16` | 504, not before `W + 14`; 1 dispatch; upstream connection closed by the edge | 504; 1 dispatch | GT:2863–2868; RP:1372–1375 |
| E09 | Pooled, idle 14, POST; upstream reads the request and never answers | 504, not before `W + 14`; 1 dispatch; connection closed by the edge | 504 at about `W + 1` | rows 4, 7 |
| E10 | Fresh connection; head `Content-Length: 8` and 4 body bytes at `W + 1`, then silence; client stays connected | upstream connection still open at `W + 20` (no edge read deadline) | upstream connection closed by the edge by `W + 17` | rows 8–9 |
| E11 | As E10, client closes its connection at `W + 5` | the edge then closes the upstream connection; 1 dispatch, no replay; no duration is contracted | as D1 or earlier | U10 |
| E12 | Fresh connection; head with `Content-Length: 3` at `W + 1`; body bytes at `W + 2`, `W + 19`, `W + 20` | the edge does not close the upstream connection during the 17 s gap; the client outcome is not an oracle (U13) | upstream connection closed by the edge by `W + 18` | rows 8, 11 |
| E13 | AUTH `sign_in` POST, pooled idle 14, a test upstream standing in for the host answers at `W + 3` | the host's status reaches the client; 1 dispatch | 504 at about `W + 1`; the upstream's answer is lost at the edge ([lost answers](auth-route-lost-answers-v1.md)) | D3; M §3 |
| E14 | Producer registration (M §3) | D1 template id: registrable by #606 | base `fe400a33…`: unknown, unavailable (M TB09 (i)) | D3 |
| E15 | `launch` with the D1 `caddy.json`, then `ready` | READY (exit 0) | — | §5 |
| E16 | S-pin template changes, each alone: add `"read_timeout": "15s"`; add `"read_timeout": "0s"`; add `"keep_alive": {"enabled": false}`. Separately: base `caddy.json` as CONFIG | `ready: refused: C12` each; base CONFIG: `launch: refused: config-unadmitted` | — | §5 |
| E17 | Shipped `_facts` on a tree whose transport keys are: exactly `UPSTREAM_KEYS`; each 9-key subset; each near-miss key of §5 added; two proxies, the second with `read_timeout`; `read_timeout` with the number 0; a proxy without `transport` | `C12` absent for the first two; present for the rest; for a proxy without `transport`: `C12` absent, `C6` present | — | §5 |

## 7. Capabilities relied on

| # | Behaviour | Status and source |
| --- | --- | --- |
| U1 | Caddy sets an upstream read deadline only when `read_timeout > 0` | Observed: HT:788–798 |
| U2 | The connection wrapper exists only when a read or write timeout is positive | Observed: HT:347–356 |
| U3 | Go's HTTP transport sets no connection deadline itself | Observed: no `Set*Deadline` in GT |
| U4 | An idle pooled connection holds a pending `Peek(1)` read | Observed: GT:1944, GT:2273–2283 |
| U5 | `response_header_timeout` is armed after the request write and closes the connection with a timeout error | Observed: GT:2834–2849, GT:2863–2868, GT:2713–2722 |
| U6 | Caddy answers a timeout error with 504, written directly without error routes | Observed: RP:481, RP:1368–1375; CL:196–199; CS:400, CS:449 |
| U7 | Keep-alive defaults with no `keep_alive` member: 2 min idle, 32 idle per host | Observed: HT:206–212, HT:444–449; GT:1131–1140 |
| U8 | No keep-alive adds `Connection: close` and never reuses | Observed: GT:2788–2792, GT:1052–1054, GT:1148–1151 |
| U9 | Replay rule for a failed request on a reused connection; a bodyless forwarded request has `Body = nil` | Observed: GT:716–740, GT:808–844; GR:1534–1548; RP:662–663 |
| U10 | A client close cancels the upstream exchange and closes its connection | Observed: GS:687–699, GS:701–737, GS:769–775; CS:877–892 (values only); `requestbody.go`, `headers/headers.go`, `routes.go` pass the request on unchanged; RP:1275–1277, RP:865; GT:646, GT:2395–2411, GT:2871–2881 |
| U11 | The server `read_timeout` stops applying when the request body ends: the background read clears the deadline | Observed: GS:1012–1032, GS:1085–1087, GS:687–699, GS:2095–2099 |
| U12 | The server write deadline is `T_hdr + write_timeout`, cleared after the handler | Observed: GS:1029–1032, GS:2117; CA:459–463 |
| U13 | For a response with `Content-Length` and no `flush_interval`, Caddy's body copy has no timer and writes to the client only when upstream bytes arrive | Observed: SG:235–256, SG:275–313, SG:317–360; what Go's response buffering sends to the client then is not traced, so no client oracle depends on it |
| U14 | `stream_timeout` does not apply to ordinary responses | Observed: used only in the switched-protocol copy (SG:60, SG:207–230; RP:144–146); not configured |
| U15 | Whether the forwarded request carries `GetBody` (replay of a POST with a body) | Unknown |
| U16 | The application ends its own stalled exchanges | Contracted: finite accept, idle, request and output anchors, no immortal peer (`api-host-listeners-v1.md` l.271–274); observed 5000 ms each in the shipped composition (`api_host_drogon.cpp` l.545–548, order `bounded_http.hpp` l.79). Not a safety input of this contract |
| U17 | Caddy's JSON key matching (exact or case-folded) | Unknown; C12's exact allowlist does not need it |
| U18 | The admitted binary is built from the pinned sources | Contracted: `THIRD_PARTY_NOTICES.md` l.24–29; `edge_admission.py:34` |
| U19 | Timer outcome at exact equality | Unknown; never an oracle |

Totals: 2 contracted (U16, U18), 14 observed (U1–U14), 3 unknown (U15, U17, U19).

## 8. Limits, observations and gates

- Unchanged: the slot wait behind `max_conns_per_host` (M K5, K7) and the delay before the
  host's first byte, both accepted under AK.
- Pre-existing, not fixed here: Go's replay of a replayable request (U9, §4 row 12). D1 removes
  its Finding-2 trigger; an upstream close racing reuse remains one.
- Reading relied on: ST l.254 'no … retries' as read by #593 (V-no-retries: no
  `load_balancing`), which does not cover Go's transport replay. Whether it should is the
  question of #1221 (advisor 1206.2); (b) would remove the replay but conflicts with ST §1.1.
- Stated limit (advisor 1206.2; follow-up #1221): Go's transport replay is not excluded. On a
  reused upstream connection, Go 1.25.0 re-sends a request on a new connection when nothing
  was written and the body can be rewound, or after a first-byte read failure or a closed
  idle connection when the request is replayable (transport.go `shouldRetryRequest`
  l.808–852). It never does so on a fresh connection (l.822–830). Replayable means no body
  or a `GetBody`, and a GET, HEAD, OPTIONS or TRACE method or a client-supplied
  `Idempotency-Key` or `X-Idempotency-Key` header (request.go `isReplayable` l.1535–1547).
  The application may then receive such a request twice. Whether Caddy's proxied request
  carries `GetBody` under `request_buffers` 0 is unknown (U15), so a request with a body is
  not claimed replay-free. No test derived from this contract asserts that replay is absent.
  The dispatch counts and E11's "no replay" in §6 are not such assertions. E03's B cell asserts
  a replay; its second dispatch is on a fresh connection and is not re-sent (l.822–830). Every
  other case has no trigger above (a fresh connection, l.822–830; or a reused connection that
  the upstream keeps open, on which no write fails and no first-byte read fails; E09's POST is
  not replayable and is not retried, l.837) or sends a request that is not replayable under the
  §6 defaults (the B cells of E02, E09 and E13).
- For M, without editing it: U11 traces M K10 (the server `read_timeout` no longer applies
  after the body); U9 traces Go's replay rule for M K9. A login POST with a body is replayed
  only with `GetBody` (U15, unknown) and a client-sent `Idempotency-Key` or
  `X-Idempotency-Key` header, so K9 stays unknown. M l.170 describes the base template; for
  the D1 template id, D3 replaces it.
- No change under `tools/` or `.github/`. Tests and implementation are separate tier A stages
  of #1206; the tests stage writes the case table from §5–§6. #606 then registers the
  producer, and #585 keeps its own gates. Full release scope, all seven integrations, the
  three rate providers and the alternative proxy (#1068) stay required.
