# DEPLOYMENTTEST-007 bundled edge baseline (T1)

Edge tests for #592. They run the pinned official Caddy 2.10.2 release binary
(SHA-256 `4ef1f68c…028e6`, Go `go1.25.0` from its build info) with
`deploy/caddy/Caddyfile` in front of `edge_harness.Observer`. The observer is a
test-only loopback backend that records every forwarded head and body byte for byte.
Clients send raw octets over verified TLS 1.3 with ALPN `http/1.1`. The PKI is
disposable, and the synthetic credential is 64 ASCII `0`.

The committed Caddyfile is a stub: a plain reverse proxy with default logging.
DEPLOYMENT-007 (#593) replaces it. The harness sets the `SUBATHON_EDGE_*`
placeholders listed in its header.

Oracles cite session-transport-v1 R2 (ST) and account-ingress v1 r2 (AI) by line.
They assert the client-facing outcome and the dispatch. The app's 401/403/431
verdicts belong to SESSIONTEST-010/011. A refusal is status, close and zero dispatch.

| Module | Rows |
| --- | --- |
| `test_edge_forwarding` | P1–P9 positive controls, O01–O13 occurrences, L1–L5 legacy syntax |
| `test_edge_refusals` | C01–C13 Connection nominations, F01–F14 framing, protocol and hop fields |

Configure with `-DSUBATHON_BUILD_DEPLOYMENT_007_TESTS=ON
-DSUBATHON_SESSION010_CADDY=<binary>` and run `ctest -L '^deployment-007$'`.
The suite stays labelled `intentional-red` and outside CI until #593 enrols it.
