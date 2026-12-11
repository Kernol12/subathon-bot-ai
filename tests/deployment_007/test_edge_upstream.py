# SPDX-License-Identifier: GPL-3.0-or-later
"""#1206 tests stage T1: the upstream read-deadline rows E01-E09, E11 and E13 of
docs/contracts/bundled-edge-upstream-v1.md §6, D1 oracles only, each row on its own edge and
test upstream, against the shipped template. The tenth deployment-007 module (README). Slow:
about four minutes.

Times are time.monotonic() of this process. W is when the upstream holds the whole request, so
never earlier than Caddy's W. Premises (§6 defaults, the fixture's own timing) fail a row with
"fixture premise:"; they are not oracles, and a premise gates only the facts it qualifies: a row
never passes, or reaches an assertion on those facts, with one unmet (an E08/E09 status line
before the client's end, a closure before the open checkpoint and an E11 replay are outcomes,
so the client-end, checkpoint and E11 completion premises are checked after them). A row's
premises and outcomes are read from one snapshot taken at its end; the priming premises read one
taken after the priming send is recorded. Stated limits assert nothing they leave open: no client
final 200 or 504 (#1232); no E10 or E12, and of E11 only its dispatch count, without any closure
(#1231, #1234); a dispatch count only where §8 names no replay trigger (#1221)."""
import fcntl
import os
import re
import select
import socket
import ssl
import struct
import sys
import termios
import threading
import time
import unittest
from pathlib import Path

from edge_harness import ADDRESS, Edge, request, tcp_sockets

BODY = b'\x00\x01\x02\x03'
ANSWER = (b'HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: 4\r\n\r\n'
          + BODY)  # §6 default: one final 200 with 4 body bytes
PARTIAL = (b'HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: 8\r\n\r\n'
           + BODY)  # E11 (as E10): the head with Content-Length 8 and 4 body bytes, then silence
POST = request(b'Content-Type: application/octet-stream', b'Content-Length: 4', method=b'POST', body=b'data')
GET = request()  # bodyless: no Content-Length, no Transfer-Encoding, no body bytes
SIGN_IN = request(b'Content-Type: application/json', b'Content-Length: 2', method=b'POST',
                  target=b'/api/account/v1/sign-in', body=b'{}')  # synthetic AUTH sign_in stand-in
TOLERANCE = 0.1  # §6: W within 0.1 s of the server arming its write deadline; idle within 0.1 s
SLACK = 0.8  # §6: each scripted event at least 0.8 s from its timer; E09 D1's timer bound uses it too
# D1 timers that an upstream send is compared with: the response-header timer (16 s after the
# request write, §3 D1) and the server write deadline (header read + 15 s, the earlier of the
# two). Both start no earlier than the client's send, so a send at most TIMER - SLACK after the
# client's send keeps the margin.
TIMER = 15.0
BOUND = 45.0  # s after W that a row waits for a closure or the client's end: a harness bound, no oracle
SETTLE = 2.5  # E11: s the fixture's handler keeps watching after the client close: a harness bound
RECORD = 2.0  # s a primed row waits for the fixture's record of the priming send: a harness bound
SETTLE_END = 0.5  # s a TLS reset waits for TCP to leave ESTABLISHED: a harness bound below SLACK, no oracle
# The reasons, whole tokens, that OpenSSL gives the edge's end of converse()'s TLS connection:
# RECORD_LAYER_FAILURE (OpenSSL 3.5) and DECRYPTION_FAILED_OR_BAD_RECORD_MAC (OpenSSL 3.0, the CI
# runner; owner item BV, advisor 1206.49). Both are held to the same state and unread conditions.
TLS_RESET = ('RECORD_LAYER_FAILURE', 'DECRYPTION_FAILED_OR_BAD_RECORD_MAC')


def late(offset):
    """The fixture lateness allowed for a scripted event `offset` s after its anchor. §6 l.196-200
    establish anchors within TOLERANCE, and l.202-204 keep each scripted event at least SLACK
    from the timer it is compared with. The D1 timers here (response header, U5; server write
    deadline, U12) start at or after the client's send, which is at least W - TOLERANCE
    (l.196-197), so they expire no earlier than W + TIMER - TOLERANCE. An event at
    W + offset + late keeps SLACK while offset + late <= TIMER - TOLERANCE - SLACK: 0.1 s for a
    head at W + 14, and TOLERANCE, the anchor tolerance itself, for every earlier event."""
    return min(TOLERANCE, TIMER - TOLERANCE - SLACK - offset)


def final(data):
    """(start line, body, bytes after) of the first whole message in `data` that is not an interim
    1xx response head (skipped, never taken for the response); None until its Content-Length or
    chunked body is whole."""
    while b'\r\n\r\n' in data:
        head, body = data.split(b'\r\n\r\n', 1)
        if re.match(rb'HTTP/1\.[01] 1[0-9][0-9](?: |\r|$)', head):
            data = body
            continue
        line = head.split(b'\r\n', 1)[0]
        if re.search(rb'(?im)^transfer-encoding:.*chunked', head):
            return (line, *body.split(b'0\r\n\r\n', 1)) if b'0\r\n\r\n' in body else None
        size = re.search(rb'(?im)^content-length:[ \t]*([0-9]+)[ \t]*\r?$', head)
        size = int(size.group(1)) if size else 0
        return (line, body[:size], body[size:]) if len(body) >= size else None
    return None


def whole(data):
    """True once `data` holds one whole final message (`final`)."""
    return final(data) is not None


def rest(data):
    """The bytes after the whole message at the start of `data`."""
    return final(data)[2]


def queued(pid, local, remote, column):
    """tx_queue (column 0: bytes sent, not yet acknowledged) or rx_queue (column 1: bytes
    received, not yet read by the process) of the established TCP socket (local, remote) that
    `pid` owns, from the /proc tables edge_harness.tcp_sockets reads; None when it has none."""
    if (local, remote) not in tcp_sockets(pid, '01'):
        return None
    for table in ('net/tcp', 'net/tcp6'):
        for line in (Path('/proc') / str(pid) / table).read_text().splitlines()[1:]:
            fields = line.split()
            ports = (int(fields[1].split(':')[1], 16), int(fields[2].split(':')[1], 16))
            if ports == (local, remote) and fields[3] == '01':
                return int(fields[4].split(':')[column], 16)
    return None


def relative(moment, base):
    return None if moment is None or base is None else moment - base


def fionread(owned):
    """Bytes the kernel holds received and not yet read on the socket `owned` (FIONREAD)."""
    return struct.unpack('i', fcntl.ioctl(owned.fileno(), termios.FIONREAD, b'\0' * 4))[0]


def ending(client):
    """(tcpi_state, unread bytes) of the client's socket: 1 ESTABLISHED, 7 CLOSE, 8 CLOSE_WAIT;
    unread counts the kernel receive queue (FIONREAD) and TLS bytes already decrypted. converse()
    takes 7 and 8, the states this never-closing reader reaches only by the edge's end, as the
    identified terminal states."""
    state = client.getsockopt(socket.IPPROTO_TCP, socket.TCP_INFO, 1)[0]
    unread = fionread(client)
    return state, unread + client.pending()


class Upstream:
    """Test-only upstream on loopback: keeps every connection open, answers the n-th whole
    request with `answer` `plan[n]` s after its W (None: never) and records each request's
    (connection, W), each answer's send time, the time the edge closed each connection and the
    time each connection's handler returned (accept order). For a silent request with `check`,
    it records the time at or after W + `check` at which it saw that connection still open.
    With `pid` (the edge) it records when the edge had read every byte of an answer (the edge's
    kernel acknowledged them here, then the edge's socket held none unread). With `hold` (E11),
    a handler that sent its answer waits for `hold`, then watches its connection until SETTLE s
    after `closing`, records any further request on that connection as a dispatch, and returns.
    A handler that ends its observation (the edge's close, its last request, or the end of that
    watch) records the bytes it read and left unparsed; one that aborts records only its return."""

    def __init__(self, plan, answer=ANSWER, check=None, hold=None):
        self.plan, self.answer, self.check, self.hold = plan, answer, check, hold
        self.pid, self.closing, self.lock = None, None, threading.Lock()
        self.requests, self.sent, self.closed, self.peers = [], {}, {}, []
        self.opened, self.consumed, self.returned, self.threads, self.ended = {}, {}, {}, [], {}
        self.listener = socket.create_server((ADDRESS, 0))
        self.port = self.listener.getsockname()[1]
        threading.Thread(target=self._accept, daemon=True).start()

    def close(self):
        for owned in (self.listener, *self.peers):
            owned.close()

    def snapshot(self):
        """One copy of every record, taken under the lock, with the bytes the kernel holds unread on
        each accepted connection and whether a connection waits to be accepted."""
        with self.lock:
            return {'requests': list(self.requests), 'sent': dict(self.sent), 'closed': dict(self.closed),
                    'opened': dict(self.opened), 'consumed': dict(self.consumed),
                    'returned': dict(self.returned), 'peers': len(self.peers), 'ended': dict(self.ended),
                    'unread': [fionread(peer) for peer in self.peers],
                    'waiting': bool(select.select([self.listener], [], [], 0)[0])}

    def _accept(self):
        while True:
            try:
                peer, _ = self.listener.accept()
            except OSError:
                return
            with self.lock:
                self.peers.append(peer)
                number = len(self.peers) - 1
                self.threads.append(threading.Thread(target=self._serve, args=(peer, number), daemon=True))
            self.threads[number].start()

    def _until(self, peer, number, moment):
        """Bytes from `peer` before `moment`; b'' once the edge closed it (recorded); None at `moment`."""
        ready = select.select([peer], [], [], max(0.0, moment - time.monotonic()))[0]
        if not ready:
            return None
        try:
            chunk = peer.recv(65536)
        except ConnectionError:
            chunk = b''
        if not chunk:
            with self.lock:
                self.closed[number] = time.monotonic()
        return chunk

    def _open(self, peer, number, checkpoint):
        """Records `now` when `now` >= `checkpoint` and `peer` is then still open (nothing readable)."""
        now = time.monotonic()
        if now >= checkpoint and not select.select([peer], [], [], 0)[0]:
            with self.lock:
                self.opened[number] = now

    def _end(self, number, buffer):
        """Records that handler `number` ended its observation, with `buffer` read and unparsed."""
        with self.lock:
            self.ended[number] = len(buffer)

    def _consumed(self, peer, index, until):
        pair = (peer.getsockname()[1], peer.getpeername()[1])  # (this upstream's port, the edge's port)
        while time.monotonic() < until:
            if queued(os.getpid(), *pair, 0) == 0 and queued(self.pid, pair[1], pair[0], 1) == 0:
                with self.lock:
                    self.consumed[index] = time.monotonic()
                return
            time.sleep(0.01)

    def _linger(self, peer, number, buffer):
        """E11: after the client close, watch `peer` (a closure is recorded, never required) until
        SETTLE s after that close, recording each further whole request in `buffer` or read from
        `peer` as a dispatch, as `_serve` does; none is answered."""
        until = self.closing + SETTLE
        while True:
            while whole(buffer):
                buffer = rest(buffer)
                with self.lock:
                    self.requests.append((number, time.monotonic()))
            if not (chunk := self._until(peer, number, until)):
                break
            buffer += chunk
        time.sleep(max(0.0, until - time.monotonic()))
        self._end(number, buffer)

    def _serve(self, peer, number):
        buffer = b''
        try:
            while True:
                while not whole(buffer):
                    chunk = self._until(peer, number, time.monotonic() + 4 * BOUND)
                    if not chunk:
                        return self._end(number, buffer)
                    buffer += chunk
                buffer, w = rest(buffer), time.monotonic()
                with self.lock:
                    index = len(self.requests)
                    self.requests.append((number, w))
                delay = self.plan[index] if index < len(self.plan) else None
                moment = w + (BOUND if delay is None else delay)
                checks = (w + self.check,) if delay is None and self.check is not None else ()
                for until in (*checks, moment):
                    while (chunk := self._until(peer, number, until)) is not None:  # the edge may close first
                        if not chunk:
                            return self._end(number, buffer)
                        buffer += chunk
                    if until != moment:
                        self._open(peer, number, until)
                if delay is None:
                    return self._end(number, buffer)
                peer.sendall(self.answer)
                with self.lock:
                    self.sent[index] = time.monotonic()
                if self.hold is not None:
                    self._consumed(peer, index, time.monotonic() + SETTLE)
                    if self.hold.wait(BOUND):
                        self._linger(peer, number, buffer)
                    return
        except (OSError, ValueError):  # closed by close() at the end of the row
            return
        finally:
            with self.lock:
                self.returned[number] = time.monotonic()


def converse(edge, data, moment, span, answer):
    """A TLS client connected just before `moment` sends `data` at `moment`, then reads until its
    connection ends, `span` s after its actual send, or (with `answer`) one whole final response:
    (send time, bytes, socket, why the read stopped, when). Why: 'complete' (one whole final
    response), 'timeout' (the span passed), 'eof' (the edge closed the connection), 'reset' (recv
    saw the edge's reset), 'tls-reset: ...' (an SSLError whose reason is in TLS_RESET, in an identified
    terminal state, CLOSE or CLOSE_WAIT, with no byte unread: the edge ended the connection and
    the client read everything before its end; this side never closes it while reading) or
    'error: ...' (anything else, including an aborted connection, a broken pipe, and that TLS
    error in another state or with bytes unread, which silent() fails as a fixture premise). On
    such an SSLError in ESTABLISHED the TCP state is re-read every 0.01 s for at most
    SETTLE_END s, since the kernel may not yet have left it; the last reading classifies, and the
    wait is in the reason."""
    time.sleep(max(0.0, moment - 0.5 - time.monotonic()))  # read_header_timeout 10 s: connect late
    client = edge.connect()
    time.sleep(max(0.0, moment - time.monotonic()))
    sent, raw = time.monotonic(), b''
    client.sendall(data)
    end = sent + span
    try:
        while time.monotonic() < end and not (answer and whole(raw)):
            client.settimeout(max(0.01, end - time.monotonic()))
            chunk = client.recv(65536)
            if not chunk:
                why = 'eof'
                break
            raw += chunk
        else:
            why = 'complete' if answer and whole(raw) else 'timeout'
    except socket.timeout:
        why = 'timeout'
    except ConnectionResetError:
        why = 'reset'
    except ssl.SSLError as error:  # OpenSSL 3.5 and 3.0 name the edge's reset differently (TLS_RESET)
        first, (state, unread) = time.monotonic(), ending(client)
        while error.reason in TLS_RESET and state == 1 and time.monotonic() - first < SETTLE_END:
            time.sleep(0.01)
            state, unread = ending(client)
        terminal = error.reason in TLS_RESET and state in (7, 8) and not unread
        why = (f"{'tls-reset' if terminal else 'error'}: {error!r} (TCP state {state}, {unread} unread, "
               f'after {time.monotonic() - first:.3f} s)')
    except OSError as error:
        why = f'error: {error!r}'
    return sent, raw, client, why, time.monotonic()


class Rows(unittest.TestCase):
    def setUp(self):
        self.started, self.facts = time.monotonic(), None

    def tearDown(self):  # the duration of each slow row and its observations (the client's line is
        # asserted only in the silent rows E08 and E09; `slack`: TIMER - SLACK minus the send delay
        # after the client's send; `late`: the send's lateness after W + delay)
        sys.stderr.write(f'{self.id()}: {time.monotonic() - self.started:.1f} s {self.facts}\n')

    def premise(self, ok, what):
        """Fails the row as a fixture failure, never as an outcome, when `ok` is false."""
        if not ok:
            self.fail(f'fixture premise: {what}')

    def row(self, data, idle, delay, check=None, answer=ANSWER, close=None):
        """One §6 row. `idle` None: a fresh upstream connection; else one primed pooled connection
        whose exchange ends `idle` s before the row's request is forwarded. The upstream sends
        `answer` `delay` s after each attempt's W (None: never; then `check` is the open checkpoint
        after W). With `close`, the client closes its connection at the recorded W + `close`."""
        hold = None if close is None else threading.Event()
        upstream = Upstream([0.0] * (idle is not None) + [delay, delay], answer, check, hold)
        self.addCleanup(upstream.close)
        edge = Edge(upstream=f'{ADDRESS}:{upstream.port}')
        self.addCleanup(edge.close)
        upstream.pid = edge.caddy.pid if close is not None else None
        primed = int(idle is not None)
        moment, starts, done = time.monotonic() + 0.5, {}, None
        if primed:  # one idle upstream socket; the priming client stays connected (#1234)
            starts[0], raw, client, why, done = converse(edge, GET, moment, 5, True)
            self.addCleanup(client.close)
            first, until = upstream.snapshot(), time.monotonic() + RECORD
            while 0 not in first['sent'] and time.monotonic() < until:  # recorded after sendall() returns
                time.sleep(0.01)
                first = upstream.snapshot()
            self.premise(0 in first['sent'], f'the priming send recorded within {RECORD} s')
            self.premise(first['sent'][0] <= done + TOLERANCE,  # keeps the idle anchor (§6 l.196-199)
                         'the priming send recorded at most 0.1 s after the client saw the exchange end')
            self.premise((why, final(raw), first['peers'], list(first['sent']), first['closed'])
                         == ('complete', (b'HTTP/1.1 200 OK', BODY, b''), 1, [0], {}),
                         'one primed idle upstream connection; its exchange the complete synthetic 200')
            moment = max(first['sent'][0] + idle, done)  # the priming exchange seen complete
        sent, raw, client, why, ended = converse(edge, data, moment, BOUND if close is None else close,
                                                 delay is not None and close is None)
        starts[primed], closing = sent, None
        if close is None:
            self.addCleanup(client.close)
            deadline = time.monotonic() + (2.5 if delay is not None else BOUND)
            while time.monotonic() < deadline:  # until the row's upstream outcome, or a replay, settles
                now = upstream.snapshot()
                if primed in now['sent'] or now['closed'].keys() & {n for n, _ in now['requests'][primed:]}:
                    break
                time.sleep(0.05)
            time.sleep(0.5)
        else:  # E11: the close at the recorded W + close (1206.40), then the count after the handler returned
            recorded = upstream.snapshot()['requests']  # no request yet: no W, so the send anchors the close
            due = (recorded[0][1] if recorded else sent) + close
            quiet = not select.select([client], [], [], max(0.0, due - time.monotonic()))[0]  # still open, silent
            closing = time.monotonic()  # the stamps before and after the close
            client.close()
            shut = time.monotonic()
            upstream.closing = closing
            hold.set()
            if upstream.threads:
                upstream.threads[0].join(BOUND)
        snap = upstream.snapshot()  # every premise and outcome below is read from this snapshot
        requests = snap['requests'][primed:]
        connection, w = requests[0] if requests else (None, None)  # no dispatch is an outcome, no premise
        send, closed = snap['sent'].get(primed), snap['closed'].get(connection)
        opened, consumed = snap['opened'].get(connection), snap['consumed'].get(primed)
        returned = snap['returned'].get(connection)
        self.facts = {'dispatches': len(requests), 'connection': connection, 'open': send is not None,
                      'closed': relative(closed, w), 'open at': relative(opened, w),
                      'slack': None if send is None else TIMER - SLACK - (send - sent),
                      'late': None if send is None else send - w - delay,
                      'line': raw.split(b'\r\n', 1)[0] if b'\r\n' in raw else None, 'end': why,
                      'ended': ended - sent, 'consumed': relative(consumed, sent),
                      'closing': relative(closing, sent), 'returned': relative(returned, sent),
                      'close after W': relative(closing, w)}
        if requests:
            self.premise(w - sent <= TOLERANCE, 'W within 0.1 s of the write deadline (§6)')
        if requests and primed:
            self.premise(max(abs(w - snap['sent'][0] - idle), abs(w - done - idle)) <= TOLERANCE,
                         f'idle {idle} s (§6)')
        events = ([(0, starts[0], snap['requests'][0][1], 0.0)] if primed else []) + (
            [(primed, sent, w, delay)] if requests and delay is not None else [])
        for index, start, anchor, offset in events:  # each scripted send, at its anchor (§6 l.202-204)
            at = snap['sent'].get(index)
            if at is None:  # behavioural only when the edge was seen closing before the scheduled send
                gone = snap['closed'].get(snap['requests'][index][0])
                self.premise(gone is not None and gone < anchor + offset,
                             f'send {index} at W + {offset} missed, with no closure seen before it')
            else:
                self.premise(late(offset) > 0 and 0 <= at - anchor - offset <= late(offset)
                             and at - start <= TIMER - SLACK,
                             f'send {index} at W + {offset}, at most {late(offset):.3f} s late and '
                             f'{SLACK} s before the D1 timers')
        if close is not None:  # E11: an outcome seen at any time; the completion premises do not qualify it
            self.assertLessEqual(len(requests), 1, 'a replay')
        if close is not None and requests:  # E11's close and its completion checkpoint
            self.premise(quiet and closing >= w + close and shut <= w + close + late(close),
                         f'the client closed its open connection at W + {close}, at most {late(close)} s late')
            self.premise(why == 'timeout' and 0 <= closing - sent - close <= late(close),
                         f'the client read ran to its close {close} s after its send, at most {late(close)} s late')
            self.premise(consumed is not None and consumed < closing,
                         'the edge read the whole partial answer before the client closed')
            self.premise(returned is not None and returned >= closing + SETTLE,
                         f"the count is read after the fixture's handler returned, {SETTLE} s after the close")
            # the observation checkpoint: every accepted connection's handler ended its observation (an
            # abort records no end) with nothing unparsed, none holds unread bytes, none waits for accept
            self.premise(sorted(snap['ended']) == list(range(snap['peers'])) and not any(snap['ended'].values())
                         and not any(snap['unread']) and not snap['waiting'],
                         'every accepted upstream connection observed to its end, nothing pending')
        return self.facts

    def silent(self, facts, bound):
        """E08 and E09 D1: no status line before the client connection ends (EOF, a reset, or the
        identified TLS reset: CLOSE or CLOSE_WAIT with nothing unread), and the edge closes the
        upstream connection after it was seen open at W + `bound` or later. A status line, however
        the read ended, and a closure seen before W + `bound` fail the row; any other client end,
        and any other missing checkpoint, is a fixture failure."""
        closed, opened = facts['closed'], facts['open at']
        self.assertIsNone(facts['line'], 'a status line reached the client')  # an outcome, however the read ended
        self.premise(facts['end'].split(':')[0] in ('eof', 'reset', 'tls-reset'),
                     'the client connection ended (EOF, reset or TLS reset)')
        # The checkpoint premise follows: an early closure leaves no checkpoint and is an outcome.
        self.assertFalse(closed is not None and opened is None and closed < bound, f'closed before W + {bound}')
        self.premise(opened is not None and opened >= bound, f'the open checkpoint at W + {bound}')
        self.assertTrue(closed is not None and closed > opened,
                        f'the edge closed the upstream connection after W + {bound}')

    # Head at W + x: one dispatch; pooled rows on the primed connection (0); the head sent while
    # that connection is open (§4 (a) rows 5-7: only the 16 s response-header timer from W).
    def test_e01_pooled_idle_0_head_14(self):  # E01 (§2; row 4): control
        facts = self.row(POST, 0, 14)
        self.assertEqual((facts['dispatches'], facts['connection'], facts['open']), (1, 0, True))

    def test_e02_pooled_idle_14_head_2(self):  # E02 (§2; HT:789)
        facts = self.row(POST, 14, 2)
        self.assertEqual((facts['dispatches'], facts['connection'], facts['open']), (1, 0, True))

    def test_e03_pooled_idle_14_get_head_2(self):  # E03: a replayable GET; kept open, so no trigger (§8)
        facts = self.row(GET, 14, 2)
        self.assertEqual((facts['dispatches'], facts['connection'], facts['open']), (1, 0, True))

    def test_e04_pooled_idle_14_head_01(self):  # E04 (§2): control
        facts = self.row(POST, 14, 0.1)
        self.assertEqual((facts['dispatches'], facts['open']), (1, True))

    def test_e05_pooled_idle_15_head_14(self):  # E05 (HT:209; GT:1180-1197)
        facts = self.row(POST, 15, 14)
        self.assertEqual((facts['dispatches'], facts['connection'], facts['open']), (1, 0, True))

    def test_e06_pooled_idle_29_head_14(self):  # E06 (GT:2278-2279)
        facts = self.row(POST, 29, 14)
        self.assertEqual((facts['dispatches'], facts['connection'], facts['open']), (1, 0, True))

    def test_e07_fresh_head_14(self):  # E07 (row 6): control
        facts = self.row(POST, None, 14)
        self.assertEqual((facts['dispatches'], facts['open']), (1, True))

    def test_e13_sign_in_pooled_idle_14_head_3(self):  # E13 (D3; M §3): the scripted status itself is #1232's
        facts = self.row(SIGN_IN, 14, 3)
        self.assertEqual((facts['dispatches'], facts['open']), (1, True))

    # A silent upstream: one dispatch, then the checks of `silent` (E08: W + 14; E09: the
    # response-header timer, due no earlier than W + 15 s (§6 E09), with the 0.8 s slack). The
    # client outcome follows source order (§6).
    def test_e08_fresh_silent(self):  # E08 (GT:2863-2868; RP:1372-1375): not before W + 14
        facts = self.row(POST, None, None, check=14)
        self.assertEqual(facts['dispatches'], 1)
        self.silent(facts, 14)

    def test_e09_pooled_idle_14_silent(self):  # E09 (rows 4, 7): header timer no earlier than W + 15 s
        facts = self.row(POST, 14, None, check=15 - SLACK)
        self.assertEqual((facts['dispatches'], facts['connection']), (1, 0))
        self.silent(facts, 15 - SLACK)

    # E11, its dispatch count only: a fresh connection never replays (GT:822-830, advisor 1206.6).
    # Completion: the fixture read the whole request and wrote the whole partial answer, the edge
    # read every byte of it, the client closed its open connection at the recorded W + 5 (stamps
    # before and after the close, 1206.40), and the fixture's handler returned SETTLE s later; the
    # count is read from the snapshot taken after that, once every accepted connection's handler
    # ended its observation (no abort) with no request bytes pending (row premises). A replay is an
    # outcome seen at any time: `row` asserts it before the completion premises, which do not qualify it.
    # No closure, closure time or client status is asserted (#1231, #1234; §6 E11 contracts no duration).
    def test_e11_fresh_get_partial_client_close(self):  # E11 (U10): the client closes at W + 5
        facts = self.row(GET, None, 1, answer=PARTIAL, close=5)
        self.assertEqual((facts['dispatches'], facts['connection']), (1, 0))


if __name__ == '__main__':
    unittest.main()
