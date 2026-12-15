# TIPEEESTREAM-001 · Offline comparison

[Issue #384](https://github.com/Kernol12/subathon-bot-ai/issues/384) ·
[EPIC-016 design r2](https://github.com/Kernol12/subathon-bot-ai/issues/383#issuecomment-7718052390) ·
[Specification v0.45 §§3, 14, 18–19](../../../docs/specification.md)

## Evidence boundary

Public pages checked 15 December 2026. The [socket guide](https://api.tipeeestream.com/api-doc/socketio)
(updated 7 August 2019) describes host and port discovery, connection with an API
key, a room join after connect and a `new-event` listener. Its donation example
has an `event` object, nested amount and currency, a display amount and a separate
dotted amount key. The [events reference](https://api.tipeeestream.com/api-doc/events)
lists type, offset, limit, sort, order and time bounds. Its `events` array illustrates
a subscription. The examples concern different events. Shared field names alone
cannot establish a common identity.

Neither page establishes current Engine.IO or Socket.IO revisions, payment units,
settlement, or the meaning of deletion for reversals. An API path version cannot
select a wire profile. **Confirmation and refund linkage remain unknown**, even
when both candidate identifiers recur. No provider-specific expected results,
deduplication rule or credit decision follow from these fixtures.

## Experiment

The [#167 probe](../socket_io/README.md) supplies the framing rules and protocol
references. For each hypothesis the client selects the Engine.IO query version.
The scripted peer supplies one text frame at a time. A fresh adapter models a
reconnect. The empty room object checks ordering and framing only. All data in
[probe.cpp](probe.cpp) is synthetic. No provider requests, credentials, real
payloads, transport, storage or payment actions are involved.

| Scripted input | Expected and observed locally |
| --- | --- |
| Engine.IO 3 / Socket.IO 4 | After OPEN wait for server `40`, client ping `2`, server pong `3`, encode `join-room`, decode `new-event` |
| Engine.IO 4 / Socket.IO 5 | After OPEN send `40`, wait for `40` with socket ID, answer server `2` with `3`, join and decode |
| Swap CONNECT shapes or heartbeat direction | Reject each mismatch. No profile negotiation |
| Truncated EVENT or array argument | Reject the frame and the subsequent valid event on that connection |
| Reconnect and filter `events` for donations, limit 1 | Both sessions deliver `7/seven`. Offsets 0 and 1 return IDs 7 and 6. Prepending 8 makes offset 1 repeat 7 |
| Compare `id` and `ref` separately within one provider, account and event type | Different account or type is out of scope. `7/other` and `8/seven` contradict one candidate each. Null, empty and absent candidates stay missing |
| Creation, insertion and deletion | Keep `01:00:00+0100`, `01:00:03+0100`, history `00:00:00Z` and next-day deletion distinct as supplied. Missing times stay absent. No arrival clock or source-time choice |
| Amount and currency | Integer `12` and text `"12.00"` retain different types. Numeric `12.00` reserializes as `12` through Qt. Missing currency stays absent |
| Matching candidates with deletion | Nested `"12.000001"` USD, dotted `"13.00"`, display `"12.00"` and history in EUR remain separate. The field inventories supply neither settlement evidence nor an original payment link |

The fake uses fixed, hand-ordered arrays of at most four rows and small integer
IDs. The adapter caps frames at 4,096 bytes and assumes direct framing and the
default namespace. It cannot preserve arbitrary decimal spelling. The raw literals
are the reference for precision. No money conversion or arithmetic runs here.

## Reproduce from the repository root

Linux x86-64, GCC 16.2.1, C++20, Qt Core 6.12.1, GoogleTest 1.18.0,
CMake and CTest 4.5.1, clang-format 23.1.7. **10 passed, zero skipped** locally.

```sh
src=integrations/spikes/tipeeestream
out="$PWD/build/TIPEEESTREAM-001/author"
export TMPDIR="$out/tmp"
mkdir -p "$TMPDIR"
nice -n 10 cmake -S "$src" -B "$out/verified" -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-Wall -Wextra -Wpedantic" &&
nice -n 10 cmake --build "$out/verified" -j 4 &&
nice -n 10 ctest --test-dir "$out/verified" -j 1 -L '^tipeeestream-001$' \
  --no-tests=error --output-on-failure &&
nice -n 10 clang-format --dry-run --Werror "$src/probe.cpp"
```

## Remaining evidence

Keep both unsupported #384 criteria, merge and [#386](https://github.com/Kernol12/subathon-bot-ai/issues/386)
held under [384.s1](https://github.com/Kernol12/subathon-bot-ai/issues/384#issuecomment-7717923270).
Require separate authorization and review before relying on current evidence.

- Capture sanitized discovery, accepted transport, wire revisions, authentication,
  join, heartbeat and reconnect traces with a versioned compatible client.
- Pair socket and history observations of the same activity across retries,
  accounts and event types. Establish identifier scope, stability and reuse,
  timestamp roles, ordering, boundary inclusion, late visibility, page drift and
  coverage across a first-connection cut and gaps. Overlap alone proves no coverage.
- Establish authoritative amount fields, units, precision and currency from
  lossless inputs. Verify payment transitions against independently identified
  payments and link each full or partial refund to its exact original, with a
  stable reversal ID, time and amount. Deletion alone cannot establish a refund.

This standalone spike qualifies no production client or recovery policy. It has
no product build or CI registration.
