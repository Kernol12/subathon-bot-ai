# DEPLOYMENTTEST-007 bundled edge baseline (T1)

Edge tests for #592. They run the pinned official Caddy 2.10.2 release binary
(SHA-256 `4ef1f68c…028e6`, Go `go1.25.0` from its build info) with
`deploy/caddy/caddy.json` in front of `edge_harness.Observer`. The observer is a
test-only loopback backend that records every forwarded head and body byte for byte.
Clients send raw octets over verified TLS 1.3 with ALPN `http/1.1`. The PKI is
disposable, and the synthetic credential is 64 ASCII `0`.

The committed `caddy.json` is a stub: a plain reverse proxy with default logging and
`{env.SUBATHON_EDGE_*}` placeholders, which the Q2 row refuses (ruling 593.2).
DEPLOYMENT-007 (#593) replaces it. The harness passes the `SUBATHON_EDGE_*` declared
inputs to the launcher, including the pingback address, the private dir and the Q5
limit inputs (`edge_harness.DECLARED`).

Oracles cite session-transport-v1 R2 (ST) and account-ingress v1 r2 (AI) by line.
They assert the client-facing outcome and the dispatch. The app's 401/403/431
verdicts belong to SESSIONTEST-010/011. A refusal is status, close and zero dispatch.
It also needs the whole declared body and no byte after a Content-Length frame; Go's
fixed 417/505 must match their stock bodies exactly. Known limit W1 (592.9): a late
byte after a close-delimited ordinary refusal (no Content-Length) is not detected.

| Module | Rows |
| --- | --- |
| `test_edge_forwarding` | P1–P9 positive controls, O01–O13 occurrences, L1–L5 legacy syntax |
| `test_edge_refusals` | C01–C13 Connection nominations, F01–F14 framing, protocol and hop fields |
| `test_edge_limits` (T2) | B1–B6 head/body budgets and timeouts, U1–U8 URL/authority/SNI/peer, G10a/b field syntax |
| `test_edge_logs` (T2) | S1 scanner controls, S2–S5 canaries in every sink, S6 readiness refusal |
| `test_edge_reload` (T2) | R1 restart with a changed peer, R2 failed replacement |
| `test_edge_ready` (#593) | G8a-1–6 loaded-config readiness (one deciding row per gate conjunct, build/evidence/593/tests/fix-r4/gate-table.md), SC3 whole cmdline with argv[0], exec, named sink, Q2 per-install values, Q5 limit facts, build info. A launched negative needs a witness: the gate's refusal of Caddy's own pingback or a logged launcher refusal before exec, with a fanotify exec watch on a private copy of the pinned Caddy proving it never started (593.7, 593.10) |

Rows that pass on the stub are positive controls. In T2 these are:
- B3;
- the U3 sub-cases `user@timer.example` and `tïmer.example`;
- U4, U5, U6 and U8;
- G10a and G10b;
- S1, S2, the S3 refusal paths, S4 and S5b;
- R1 and R2.

Caddy starts through `deploy/caddy/launch CADDY CONFIG`, which is also a stub that
DEPLOYMENT-007 replaces. Readiness is the verdict of `deploy/caddy/ready PID` (a stub
that exits 1) on Caddy's `--pingback` connection, never the listener (593.2 Q1); `Edge.ready`
stays the listener check the T1/T2 rows use. S1-live starts Caddy directly (593.2 Q4). The `/proc` checks (U8, S4, F14) need the launcher to `exec`
Caddy, so that the started PID is Caddy itself. The log rows scan Caddy's stdout/stderr and its whole
disposable work tree for each canary as a raw or percent-decoded whole token, and as
the alignment-stable inner base64 part at all three alignments. The app-side
generation rows (AI I14/I17) stay with SESSION-010 and API-001.

## #1206 tests stage T1 (default OFF)

The rows of `docs/contracts/bundled-edge-upstream-v1.md` (§5 C12 and §6 E01–E17, D1
oracles only) run only with `-DSUBATHON_BUILD_DEPLOYMENT_1206_T1=ON`. CMake then passes
`SUBATHON_DEPLOYMENT_1206_T1=1` to every module (`edge_harness.T1206`) and registers a tenth
module. With the option OFF CMake passes `SUBATHON_DEPLOYMENT_1206_T1=0`, so an inherited
value cannot switch the rows on, and the nine modules, their tests and their assertions are
unchanged; CI's count check and required run stay as they are. The implementation stage
removes the option, the variable and the old expectations they replace:

- `test_edge_profile` V-up-rt: "positive and finite" becomes "`read_timeout` not a member";
  the new V-up-keys compares the transport's key set with `UPSTREAM_KEYS`;
- `test_edge_gate` FACTS gains the C12 rows (E16 through S-pin, and the line order);
- `test_edge_admission` `UpstreamAdmission`: E15, E16's base CONFIG and the E17 key rows on
  the shipped `_facts` (pure, without Caddy);
- `test_edge_upstream` (new, about four minutes): behaviour rows E01–E09 and E13, and E11's
  dispatch count, each on its own edge and a test upstream that keeps connections open,
  delays its answer and records dispatches, connection identity and closures.

Stated limits #1231–#1235 and the #1221 replay limit are asserted nowhere: no client final
status for the timed 200 rows, no E10 or E12, of E11 only its dispatch count (no closure),
and E16's `"0s"` only at `_facts`.

Configure with `-DSUBATHON_BUILD_DEPLOYMENT_007_TESTS=ON
-DSUBATHON_SESSION010_CADDY=<binary>` and run `ctest -L '^deployment-007$'`.
CI's native job runs these nine modules as required-success tests (`.github/workflows/ci.yml`,
"Run required-success DEPLOYMENT-007 bundled Caddy edge tests (#593)"), after a count check
of exactly nine.
