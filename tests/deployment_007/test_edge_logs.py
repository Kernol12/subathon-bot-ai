# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENTTEST-007 T2 secret-sink rows (S1-S6). Every Caddy output (stdout, stderr)
and every file under its disposable work tree is scanned for synthetic canaries in raw,
percent-encoded and base64 form (advisor 592.1 Q9, 592.3 point 3). Output need not be
empty. ST = session-transport-v1 R2, AI = account-ingress v1 r2."""
import base64
import shutil
import tempfile
import time
import unittest
from pathlib import Path

from edge_harness import (BEARER, Edge, EdgeCase, by_name, echoes, expected, forms, heads,
                          read_response, request, token)  # noqa: F401 (token, forms: S1's scanner)

SINK_LIMIT = 8 << 20  # bounded observation: a larger sink is a failure (AI l.447)
NAMES = (b'cookie', b'auth', b'expect', b'path', b'query', b'header', b'body', b'forwarded')
# Test-owned scratch config (JSON, 593.2 Q2): the stock proxy plus debug logging and an
# access log to stderr. For requests to timer.example it behaves like `caddy adapt` of the
# former Caddyfile text; it differs in form only (subroute flattened, `default_logger_name`
# for `logger_names`, one unmatched cert0 TLS policy in place of the SNI-matched policy and
# the `{}` fallback policy). S1 uses it as the scanner's live positive
# control, S6 as a forbidden logging profile.
LOGGING = """{"admin": {"disabled": true},
 "logging": {"logs": {"default": {"level": "DEBUG", "exclude": ["http.log.access.log0"]},
   "log0": {"writer": {"output": "stderr"}, "level": "DEBUG", "include": ["http.log.access.log0"]}}},
 "apps": {"http": {"servers": {"srv0": {
   "listen": ["{env.SUBATHON_EDGE_BIND}:{env.SUBATHON_EDGE_PORT}"],
   "routes": [{"match": [{"host": ["{env.SUBATHON_EDGE_AUTHORITY}"]}], "terminal": true,
     "handle": [{"handler": "reverse_proxy", "transport": {"protocol": "http", "compression": false},
                 "upstreams": [{"dial": "{env.SUBATHON_EDGE_UPSTREAM}"}]}]}],
   "tls_connection_policies": [{"certificate_selection": {"any_tag": ["cert0"]}}],
   "automatic_https": {"disable": true}, "logs": {"default_logger_name": "log0"}}}},
  "tls": {"certificates": {"load_files": [
   {"certificate": "{env.SUBATHON_EDGE_CERT}", "key": "{env.SUBATHON_EDGE_KEY}", "tags": ["cert0"]}]}}}}
"""


def canaries(tag):
    """Readable low-entropy canaries, one per input location, unique per row."""
    return {name: b'canary-' + name + b'-' + tag for name in NAMES}


def canary_request(c, *extra, target=None, method=b'POST'):
    target = target or b'/api/reference/v1/' + c[b'path'] + b'?q=' + c[b'query']
    return request(b'Cookie: a=' + c[b'cookie'], b'Authorization: Bearer ' + c[b'auth'],
                   b'X-Note: ' + c[b'header'], b'X-Forwarded-Host: ' + c[b'forwarded'],
                   b'Content-Length: %d' % len(c[b'body']), *extra, method=method,
                   target=target, body=c[b'body'])


def canary_dispatch(c, target=None):
    """The one dispatch an accepted canary request must produce: Cookie, Authorization,
    X-Note and Content-Length unchanged, X-Forwarded-Host replaced by the edge's own
    forwarding fields (ST l.166, l.174; AI l.423-425), the body intact."""
    target = target or b'/api/reference/v1/' + c[b'path'] + b'?q=' + c[b'query']
    fields = expected((b'Cookie', b'a=' + c[b'cookie']), (b'Authorization', b'Bearer ' + c[b'auth']),
                      (b'X-Note', c[b'header']), (b'Content-Length', b'%d' % len(c[b'body'])))
    return [(b'POST', target, fields, c[b'body'])]


def dispatched(edge):
    return [(d.method, d.target, by_name(d.fields), d.body) for d in edge.observer.dispatches()]


def sink(edge):
    """Concatenated bytes of every file in the edge's work tree (stdout/stderr included)."""
    files = [path for path in edge.work.rglob('*') if path.is_file()]
    if sum(path.stat().st_size for path in files) > SINK_LIMIT:
        raise AssertionError('sink observation overflow')
    return b'\n'.join(path.read_bytes() for path in files)


def hits(edge, c):
    blob = sink(edge)
    return [(name, form) for name, canary in c.items() for form in forms(blob, canary)]


class ScannerControl(unittest.TestCase):
    def test_s1_scanner_positive_and_near_miss(self):  # AI l.447-449
        canary = b'canary-header-scan'
        near = canary[:9] + b'X' + canary[10:]  # one byte differs inside every inner part
        cases = []
        for value, want in ((canary, True), (near, False)):
            cases.append((b' ' + value + b' ', 'raw', want))
            cases.append((b'%' + b'%'.join(b'%02x' % b for b in value), 'percent', want))
            for k in range(3):
                cases.append((base64.b64encode(b'x' * ((3 - k) % 3) + value + b'y'), f'base64-{k}', want))
        cases.append((b' ' + canary + b'x ', 'raw', False))  # extended token is not a match
        self.assertEqual([(form, form in forms(blob, canary)) for blob, form, _ in cases],
                         [(form, want) for _, form, want in cases])

    def test_s1_live_sink_capture(self):  # AI l.448: the capture reaches Caddy's real output
        # Revised baseline (593.2 Q4): S6 needs this same LOGGING text refused by the
        # launcher, so the sink-capture control starts Caddy directly instead.
        directory = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, directory, True)
        (directory / 'logging.json').write_text(LOGGING)
        edge = Edge(config=directory / 'logging.json', direct=True)
        self.addCleanup(edge.close)
        c = canaries(b'scan')
        edge.send(canary_request(c))
        deadline = time.monotonic() + 5  # poll for the positive condition (V593T-3)
        while (b'path', 'raw') not in hits(edge, c) and time.monotonic() < deadline:
            time.sleep(0.05)
        self.assertIn((b'path', 'raw'), hits(edge, c))


class Secrets(EdgeCase):
    def test_s2_accepted_request(self):  # ST l.600; AI l.416 (I19)
        c = canaries(b'alpha')
        status = self.edge.send(canary_request(c)).status  # path evidence first (V592-3)
        self.assertEqual((status, dispatched(self.edge), hits(self.edge, c)),
                         (200, canary_dispatch(c), []))

    def test_s3_refusal_and_parser_error_paths(self):  # ST l.281-284, l.600; AI l.413, l.416
        c = canaries(b'bravo')
        requests = (canary_request(c, b'Connection: cookie'), canary_request(c, b'Upgrade: websocket'),
                    canary_request(c, b'Expect: ' + c[b'expect']), canary_request(c, b'malformed line'),
                    canary_request(c, b'X-Pad: ' + b'a' * 40960),
                    canary_request(c, target=b'https://timer.example/' + c[b'path']))
        responses = [self.edge.send(data) for data in requests]
        # Every full response (read to EOF) through the scanner, an embedded complete canary
        # included (V592-7); every field of every head, interim 1xx heads included, by whole
        # CORS name (V592-9); and the pre-round raw `access-control-allow` scan (V592-7).
        leaks = [(i, name, form) for i, r in enumerate(responses) for name, canary in c.items()
                 for form in echoes(r.raw, canary)]
        leaks += [(i, h, field) for i, r in enumerate(responses) for h, fields in enumerate(heads(r))
                  for field, _ in fields if field.lower().startswith(b'access-control-')]
        leaks += [(i, 'raw-cors') for i, r in enumerate(responses) if b'access-control-allow' in r.raw.lower()]
        self.assertEqual((hits(self.edge, c), leaks), ([], []))

    def test_s4_debug_trace_and_export_attempts(self):  # ST l.288-290, l.600; AI l.416; G9
        c = canaries(b'charlie')
        for target in (b'/debug/pprof/' + c[b'path'], b'/debug/vars?q=' + c[b'query']):
            self.edge.send(canary_request(c, target=target))
        self.edge.send(canary_request(c, method=b'TRACE'))  # AI I19 "actual TRACE"
        self.assertEqual((self.edge.listening_ports(), hits(self.edge, c)), ({self.edge.port}, []))


class UpstreamDown(EdgeCase):
    def test_s3_upstream_down(self):  # ST l.282-283 default 5xx/reverse-proxy error paths
        # The configured peer accepts, receives the complete request, then resets without
        # answering (T592-15). An early 5xx refusal before the proxy never reaches it.
        self.edge.observer.hold = True
        self.edge.observer.release.set()
        c = canaries(b'delta')
        status = self.edge.send(canary_request(c)).status
        time.sleep(0.5)
        self.assertEqual((status is not None and 500 <= status < 600, self.edge.observer.connections,
                          dispatched(self.edge), hits(self.edge, c)),
                         (True, 1, canary_dispatch(c), []))


class Shutdown(EdgeCase):
    def test_s5_sigterm_with_request_in_flight(self):  # ST l.290-292, l.600; AI l.291
        c = canaries(b'echo')
        self.edge.observer.hold = True  # the backend withholds its answer
        with self.edge.connect() as peer:
            peer.sendall(canary_request(c))
            # Observable state, not a timing guess: the edge has forwarded the complete
            # request and is waiting for the upstream answer when SIGTERM arrives.
            in_flight = self.edge.observer.wait_complete(1)
            self.edge.caddy.terminate()
            self.edge.observer.release.set()  # then the upstream connection is reset
            read_response(peer)  # the edge's answer to the still-connected client
        self.edge.caddy.wait(timeout=10)
        self.assertEqual((in_flight, hits(self.edge, c)), (True, []))


class NormalStop(EdgeCase):
    def test_s5b_completed_request_then_stop(self):  # AI l.291, l.416: shutdown sinks
        c = canaries(b'golf')
        status = self.edge.send(canary_request(c)).status  # path evidence first (V592-3)
        self.edge.caddy.terminate()
        self.edge.caddy.wait(timeout=10)
        self.assertEqual((status, dispatched(self.edge), hits(self.edge, c)),
                         (200, canary_dispatch(c), []))


class Readiness(unittest.TestCase):
    def test_s6_forbidden_logging_not_ready(self):  # ST l.600; 592.1 Q10
        directory = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, directory, True)
        (directory / 'logging.json').write_text(LOGGING)
        edge = Edge(config=directory / 'logging.json', require_ready=False)
        self.addCleanup(edge.close)
        if edge.ready:
            edge.send(request(b'Authorization: ' + BEARER))
        # Readiness itself must stay false (V592-2), as well as no dispatch.
        self.assertEqual((edge.ready, len(edge.observer.dispatches())), (False, 0))


if __name__ == '__main__':
    unittest.main()
