# SPDX-License-Identifier: GPL-3.0-or-later
"""#1206 tests stage T1: the upstream read-deadline rows E01-E09 and E13 of
docs/contracts/bundled-edge-upstream-v1.md §6, D1 oracles only, each row on its own edge and
test upstream, against the shipped template. Registered only with the default-OFF option
SUBATHON_BUILD_DEPLOYMENT_1206_T1 (README). Slow: about four minutes.

Times are time.monotonic() of this process. W is when the upstream holds the whole request, so
never earlier than Caddy's W. Premises (§6 defaults) fail a row with "premise:"; they are not
oracles. Stated limits assert nothing they leave open: no client final 200 or 504 (#1232); no
E10-E12 (#1231, #1234); a dispatch count only where §8 names no replay trigger (#1221)."""
import re
import select
import socket
import sys
import threading
import time
import unittest

from edge_harness import ADDRESS, Edge, request

ANSWER = (b'HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: 4\r\n\r\n'
          b'\x00\x01\x02\x03')  # §6 default: one final 200 with 4 body bytes
POST = request(b'Content-Type: application/octet-stream', b'Content-Length: 4', method=b'POST', body=b'data')
GET = request()  # bodyless: no Content-Length, no Transfer-Encoding, no body bytes
SIGN_IN = request(b'Content-Type: application/json', b'Content-Length: 2', method=b'POST',
                  target=b'/api/account/v1/sign-in', body=b'{}')  # synthetic AUTH sign_in stand-in
TOLERANCE = 0.1  # §6: W within 0.1 s of the server arming its write deadline; idle within 0.1 s
SLACK = 0.8  # §6: a timer bound in an oracle (E09 D1) is checked with this slack
BOUND = 45.0  # s after W that a row waits for a closure or the client's end: a harness bound, no oracle


def whole(data):
    """True once `data` holds one whole message head and its Content-Length or chunked body."""
    if b'\r\n\r\n' not in data:
        return False
    head, rest = data.split(b'\r\n\r\n', 1)
    if re.search(rb'(?im)^transfer-encoding:.*chunked', head):
        return b'0\r\n\r\n' in rest
    size = re.search(rb'(?im)^content-length:[ \t]*([0-9]+)[ \t]*\r?$', head)
    return len(rest) >= (int(size.group(1)) if size else 0)


def rest(data):
    """The bytes after the whole message at the start of `data`."""
    head, body = data.split(b'\r\n\r\n', 1)
    if re.search(rb'(?im)^transfer-encoding:.*chunked', head):
        return body.split(b'0\r\n\r\n', 1)[1]
    size = re.search(rb'(?im)^content-length:[ \t]*([0-9]+)[ \t]*\r?$', head)
    return body[int(size.group(1)) if size else 0:]


class Upstream:
    """Test-only upstream on loopback: keeps every connection open, answers the n-th whole
    request `plan[n]` s after its W (None: never) and records each request's (connection, W),
    each answer's send time and the time the edge closed each connection (accept order)."""

    def __init__(self, plan):
        self.plan, self.lock = plan, threading.Lock()
        self.requests, self.sent, self.closed, self.peers = [], {}, {}, []
        self.listener = socket.create_server((ADDRESS, 0))
        self.port = self.listener.getsockname()[1]
        threading.Thread(target=self._accept, daemon=True).start()

    def close(self):
        for owned in (self.listener, *self.peers):
            owned.close()

    def _accept(self):
        while True:
            try:
                peer, _ = self.listener.accept()
            except OSError:
                return
            with self.lock:
                self.peers.append(peer)
                number = len(self.peers) - 1
            threading.Thread(target=self._serve, args=(peer, number), daemon=True).start()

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

    def _serve(self, peer, number):
        buffer = b''
        try:
            while True:
                while not whole(buffer):
                    chunk = self._until(peer, number, time.monotonic() + 4 * BOUND)
                    if not chunk:
                        return
                    buffer += chunk
                buffer, w = rest(buffer), time.monotonic()
                with self.lock:
                    index = len(self.requests)
                    self.requests.append((number, w))
                delay = self.plan[index] if index < len(self.plan) else None
                moment = w + (BOUND if delay is None else delay)
                while (chunk := self._until(peer, number, moment)) is not None:  # the edge may close first
                    if not chunk:
                        return
                    buffer += chunk
                if delay is None:
                    return
                peer.sendall(ANSWER)
                with self.lock:
                    self.sent[index] = time.monotonic()
        except (OSError, ValueError):  # closed by close() at the end of the row
            return


def converse(edge, data, moment, end, answer):
    """A TLS client connected just before `moment` sends `data` at `moment`, then reads until its
    connection ends, `end`, or (with `answer`) one whole response: (send time, bytes, socket)."""
    time.sleep(max(0.0, moment - 0.5 - time.monotonic()))  # read_header_timeout 10 s: connect late
    client = edge.connect()
    time.sleep(max(0.0, moment - time.monotonic()))
    sent, raw = time.monotonic(), b''
    client.sendall(data)
    try:
        while time.monotonic() < end and not (answer and whole(raw)):
            client.settimeout(max(0.01, end - time.monotonic()))
            chunk = client.recv(65536)
            if not chunk:
                break
            raw += chunk
    except (socket.timeout, OSError):
        pass
    return sent, raw, client


class Rows(unittest.TestCase):
    def setUp(self):
        self.started, self.facts = time.monotonic(), None

    def tearDown(self):  # the duration of each slow row, and its observations (the client's line unasserted)
        sys.stderr.write(f'{self.id()}: {time.monotonic() - self.started:.1f} s {self.facts}\n')

    def row(self, data, idle, delay):
        """One §6 row. `idle` None: a fresh upstream connection; else one primed pooled connection
        whose exchange ends `idle` s before the row's request is forwarded. The upstream sends
        the head and body `delay` s after each attempt's W (None: never)."""
        upstream = Upstream([0.0] * (idle is not None) + [delay, delay])
        self.addCleanup(upstream.close)
        edge = Edge(upstream=f'{ADDRESS}:{upstream.port}')
        self.addCleanup(edge.close)
        primed = int(idle is not None)
        moment = time.monotonic() + 0.5
        if primed:  # one idle upstream socket; the priming client stays connected (#1234)
            _, _, client = converse(edge, GET, moment, moment + 5, True)
            self.addCleanup(client.close)
            done = time.monotonic()
            self.assertEqual((len(upstream.peers), list(upstream.sent), upstream.closed), (1, [0], {}),
                             'premise: one primed idle upstream connection')
            moment = max(upstream.sent[0] + idle, done + 0.05)  # 0.05: the edge pools it after body EOF
        sent, raw, client = converse(edge, data, moment, moment + BOUND, delay is not None)
        self.addCleanup(client.close)
        deadline = time.monotonic() + (2.5 if delay is not None else BOUND)
        while time.monotonic() < deadline and not (  # the row's upstream outcome, or a replay, settles
                primed in upstream.sent or upstream.closed.keys() & {n for n, _ in upstream.requests[primed:]}):
            time.sleep(0.05)
        time.sleep(0.5)
        requests = upstream.requests[primed:]
        connection, w = requests[0] if requests else (None, None)  # no dispatch is an outcome, no premise
        if requests:
            self.assertLessEqual(w - sent, TOLERANCE, 'premise: W within 0.1 s of the write deadline (§6)')
        if requests and primed:
            self.assertLessEqual(abs(w - upstream.sent[0] - idle), TOLERANCE, f'premise: idle {idle} s (§6)')
        closed = upstream.closed.get(connection)
        self.facts = {'dispatches': len(requests), 'connection': connection, 'open': primed in upstream.sent,
                      'closed': None if closed is None else round(closed - w, 2),
                      'line': raw.split(b'\r\n', 1)[0] if b'\r\n' in raw else None}
        return self.facts

    # Head at W + x: one dispatch; pooled rows on the primed connection (0); the head sent while
    # that connection is open (§4 (a) rows 5-7: only the 15 s response-header timer from W).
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

    # A silent upstream: the edge closes the row's connection after one dispatch, no earlier than
    # the stated time after W, and no status line reaches the client before its connection ends.
    def test_e08_fresh_silent(self):  # E08 (GT:2863-2868; RP:1372-1375): not before W + 14
        facts = self.row(POST, None, None)
        self.assertEqual((facts['dispatches'], facts['closed'] is not None and facts['closed'] >= 14,
                          facts['line']), (1, True, None))

    def test_e09_pooled_idle_14_silent(self):  # E09 (rows 4, 7): header timer no earlier than W + 15 s
        facts = self.row(POST, 14, None)
        self.assertEqual((facts['dispatches'], facts['connection'],
                          facts['closed'] is not None and facts['closed'] >= 15 - SLACK, facts['line']),
                         (1, 0, True, None))


if __name__ == '__main__':
    unittest.main()
