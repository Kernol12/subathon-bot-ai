# WebSocket synchronization v1 — preconditions

Precondition table of [ws.v1](websocket-sync-v1.md) §8, CONTRACT-007
([#159](https://github.com/Kernol12/subathon-bot-ai/issues/159)). These block only
#159's implementation stage. IDs are cited from the contract.

| ID | Precondition | Owner |
| --- | --- | --- |
| H1 | Server-initiated, uncorrelated push lease for queue-built messages | #1020 |
| H2 | One FIFO per connection from the queue to IO, kept on the wire | #1020 |
| H3 | Each connection's commands, including registration and abandon, run in received order | #1020 |
| H4 | Push leases charged against the 128 associations, 8 per connection and 8388608 lease bytes | #1020 |
| H5 | A queue wake facility for the expiry hint of §5 | #1020 |
| H6 | The per-connection admission fence of §5, shared by queue and IO, whose changes wake IO | #1020 |
| H7 | The §5 cutoff as the host promises it (Correction 1 §1.9, §1.17; 1020.1): IO checks D immediately before each kernel handoff; at or after D it discards unsent application output, hands one eligible Close (already started, or the latched cause's) at most once (CX) and aborts on a partly handed-off frame or when no Close is eligible or fully handed off. Limitation: bytes the kernel accepted before D may drain, and there is no OS scheduling promise, so no mechanism stops kernel acceptance after D | #1020 (check, discard, Close states); #1023 (native discard, Close-first and abort at D) |
| F1 | Foundation §6 statuses for `/ws/v1`, or its revised ones | #1021 |
| F2 | Projection of Cookie, Authorization, Origin and `X-Subathon-CSRF` at `/ws/v1` through an owned session-transport ingress source with its own budget | #1021 |
| F3 | At `/ws/v1` an extension offer is declined, not refused: the response omits `Sec-WebSocket-Extensions` (RFC 6455 §9.1); today l.1022–1023 refuse it. Whether browsers send one is unverified; ws.v1 depends on neither | #1021 |
| F4 | An incomplete Upgrade waits for the asynchronous registration result within its native deadline, instead of the synchronous handshake | #1021 |
| B1 | A read-only same-origin current-session status route for browser 4401 recovery, adding no authorization semantics. None exists at `63b210a0` (http-api §1, §8) | #976 (159.11) |
| N1 | Native profile §3 l.79–81 and boundary l.396–398 revised at D: discard admitted unsent application output and hand the Close first, under CX | #1023 |
