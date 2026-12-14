# SPIKE-003 · Socket.IO feasibility

[#167](https://github.com/Kernol12/subathon-bot-ai/issues/167), revision 1,
[specification v0.45 §14](../../../docs/specification.md#14-integration-capability-baseline).
Public documentation checked 14 December 2026. The C++20 adapter passed both
scripted wire profiles. **Neither service's current deployment was tested.**

## Which profiles to try

- **Streamlabs.** The [Socket API example (S8)](https://dev.streamlabs.com/docs/socket-api)
  loads JavaScript client **2.0.3**, selects WebSocket transport and listens for
  `event`. Choose **Engine.IO 3 / Socket.IO protocol 4** to reproduce this example.
  Those revisions follow from the client version. S8 gives no server version or
  assurance that this is the only or still accepted pair.
- **TipeeeStream.** The [socket guide (S14)](https://api.tipeeestream.com/api-doc/socketio)
  dated 7 August 2019 describes endpoint discovery, a room join after connection
  and `new-event`. It pins neither client nor wire versions and leaves transport
  selection open. The discovery API's version says nothing about the socket.
  Exercise **3 / 4** and **4 / 5** as alternatives. Neither can be selected for
  production from this evidence.

The [Socket.IO protocol history](https://socket.io/docs/v4/socket-io-protocol/#history)
maps JavaScript 2.x to the first pair and 3.x/4.x to the second. The latter
provides a control with different behavior at both layers. As
[S16](https://socket.io/docs/v4/#what-socketio-is-not) explains, transporting
text over WebSocket alone does not implement Socket.IO.

For a future library trial, the [upstream C++ client compatibility table](https://github.com/socketio/socket.io-client-cpp#compatibility-table)
lists C++ client 2.x for servers 1.x/2.x and also 3.x/4.x with `allowEIO3`
enabled. It lists client 3.x for servers 3.x/4.x only. Both rely on WebSocket.
Evaluate 2.x for the S8 profile and 3.x if a modern profile is established.
Server settings and direct WebSocket availability still need verification.
No upstream client was installed, built or qualified here.

## Experiment

[adapter.hpp](adapter.hpp) selects the request target, consumes a single text
frame per call and returns an action, outgoing frame or decoded event.
[probe.cpp](probe.cpp) supplies literal peer frames and expectations based on
[Engine.IO 3](https://raw.githubusercontent.com/socketio/engine.io-protocol/v3/README.md),
[Engine.IO 4](https://socket.io/docs/v4/engine-io-protocol/),
[Socket.IO protocol 4](https://raw.githubusercontent.com/socketio/socket.io-protocol/v4/Readme.md)
and [protocol 5](https://socket.io/docs/v4/socket-io-protocol/).
The client selects `EIO` in the query. An OPEN packet alone cannot identify
the server version. A mismatch here means the given trace failed the selected
profile. There is no negotiation or automatic fallback.

| GoogleTest case | Expected result observed |
| --- | --- |
| StreamlabsExampleProfile | EIO=3, wait for server `40`, client ping `2`, server pong `3`, decode `event` |
| TipeeeStreamCandidateEio3Sio4 | Wait for server `40` before encoding `join-room`, decode `new-event` |
| TipeeeStreamCandidateEio4Sio5 | EIO=4, send `40`, wait for server `40` with socket ID before join, answer server `2` with `3`, decode `new-event` |
| Eio3RejectsServerPing | Reject server ping and stay failed on a subsequent event |
| Eio4RejectsServerPong | Reject unsolicited server pong |
| Sio4RejectsConnectWithPayload | Reject protocol 5 style CONNECT on the legacy profile |
| Sio5RejectsConnectWithoutPayload | Reject bare CONNECT on the modern profile |
| IncompleteOpen | Reject OPEN containing only an ID |
| EventBeforeNamespaceConnect | Reject premature EVENT |
| BareJsonAfterConnect | Reject JSON without Engine.IO MESSAGE and Socket.IO EVENT framing |
| MalformedEvent | Reject truncated JSON after `42` |
| FrameByteLimit | Accept 4,096 bytes and reject 4,097 before JSON parsing |

From the repository root on Linux x86-64 with GCC 16.2.1, Qt Core 6.12.1
and GoogleTest 1.18.0, the build succeeded and all 12 cases passed locally
with zero skips. This standalone experiment has no product build target.

```sh
export TMPDIR="$PWD/build/SPIKE-003/author/tmp"
mkdir -p "$TMPDIR"
nice -n 10 c++ -std=c++20 -g1 -Wall -Wextra -Wpedantic -pthread \
  integrations/spikes/socket_io/probe.cpp $(pkg-config --cflags --libs Qt6Core gtest_main) \
  -o build/SPIKE-003/author/probe &&
nice -n 10 build/SPIKE-003/author/probe
```

The probe assumes direct WebSocket framing, an empty upgrades list, positive
heartbeat values and, for the modern example, a positive `maxPayload`. A test
tick drives the legacy ping. The frame cap is local. Only the default namespace
and text events with one object argument are in scope. The empty join object
and sample arguments test framing only. No provider data, account, network,
authentication, clocks, retries, polling, binary frames or acknowledgements
were exercised. Discard or separately review this code before reuse.

## What remains open

- [#361 Streamlabs](https://github.com/Kernol12/subathon-bot-ai/issues/361)
  has a documented starting profile and offline mismatch cases. Confirm current
  handshake and library compatibility, authorization and reconnect behavior.
  Resolve the donation discriminator (S8's sample checks absent/falsy `for`,
  its table lists `streamlabs`), source time, stable receipt identity, malformed
  and duplicate deliveries and reconciliation with verified REST records.
  A live report alone cannot establish verified payment.
- [#384 TipeeeStream](https://github.com/Kernol12/subathon-bot-ai/issues/384)
  has a comparison harness. Establish current discovery, transport, wire pair,
  authorization and room behavior before choosing the adapter. Obtain safe
  socket/history examples and check identifiers, timestamps, overlap, gaps,
  confirmation and refund meaning before deriving provider expectations.

Neither result establishes recovery completeness or changes other prerequisites.
Keep live work separately owner-authorized.
