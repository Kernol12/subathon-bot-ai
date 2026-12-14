# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENT-007 (#593) fix round 1, caddy.json values (case table v3 §6; R593I-4; advisor
593.24 item 9, 593.25 Q1). Reading R593-Q1: K6 requires the loaded copy to equal the shipped
template, so a changed limit can only arrive through a reviewed template change. These rows
pin the template to its sources: the EXACT ST l.254 server values, buffers and response-header
cap; ST l.250-252 protocol and body values; the SC Q5 TLS and storage facts; 64 for
`max_conns_per_host` (593.24 item 5); `dial_timeout` as a declared template pin (removal or 0
gives Caddy's 3 s default, httptransport.go l.216-217); the response-header and write transport
timeouts positive and finite (ST l.255 finite work; Go's 0 is no timeout); no upstream
`read_timeout` and the transport keys exactly `UPSTREAM_KEYS` (#1206, bundled-edge-upstream-v1
§5). Four rows check behaviour.
Expected values are typed from those sources, never taken from a run."""
import json
import os
import re
import socket
import threading
import unittest

from edge_harness import (ADDRESS, BEARER, CONFIG, TARGET, UPSTREAM_KEYS, Edge, EdgeCase, expected,
                          read_response, request)
from edge_seams import handlers, server

AUTH = b'Authorization: ' + BEARER
UNITS = {'h': 3600, 'm': 60, 's': 1, 'ms': 0.001}


def seconds(text):
    """A Go duration string as seconds, or None when it is not one."""
    parts = re.findall(r'(\d+)(ms|h|m|s)', text or '')
    if not parts or ''.join(n + u for n, u in parts) != text:
        return None
    return sum(int(n) * UNITS[u] for n, u in parts)


def tracing(node, path=()):
    """Paths of every handler object named `tracing` anywhere in a JSON tree."""
    found = [path] if isinstance(node, dict) and node.get('handler') == 'tracing' else []
    items = node.items() if isinstance(node, dict) else enumerate(node) if isinstance(node, list) else ()
    for key, value in items:
        found += tracing(value, (*path, key))
    return found


class Template(unittest.TestCase):
    def test_v_values(self):  # V-* static cells, one entry each
        tree = json.loads(CONFIG.read_text())
        account = server(tree)
        proxy = handlers(tree, 'reverse_proxy')[0][1]
        transport = proxy.get('transport', {})
        tls = tree['apps']['tls']
        found = {
            'V-rht': account.get('read_header_timeout'), 'V-rt': account.get('read_timeout'),
            'V-wt': account.get('write_timeout'), 'V-it': account.get('idle_timeout'),
            'V-maxhdr': account.get('max_header_bytes'),
            'V-body': [h for _, h in handlers(tree, 'request_body')],  # also no `set` (body replacement)
            'V-rbuf': transport.get('read_buffer_size'), 'V-wbuf': transport.get('write_buffer_size'),
            'V-resphdr': transport.get('max_response_header_size'), 'V-versions': transport.get('versions'),
            'V-compression': transport.get('compression'),
            'V-buffers-absent': sorted({'request_buffers', 'response_buffers'} & set(proxy)),
            'V-no-body-replace': sorted({'rewrite', 'handle_response'} & set(proxy)),
            'V-no-retries': 'load_balancing' in proxy, 'V-no-dynamic': 'dynamic_upstreams' in proxy,
            'V-no-tracing': tracing(tree), 'V-dial': transport.get('dial_timeout'),
            'V-maxconns': transport.get('max_conns_per_host'), 'V-tickets': tls.get('session_tickets'),
            'V-ocsp': tls.get('disable_ocsp_stapling'),
            'V-storage': os.path.normpath(tree['storage']['root']).startswith('{env.SUBATHON_EDGE_PRIVATE}/'),
            'V-xfwd': [h.get('request', {}).get('delete') for _, h in handlers(tree, 'headers')]}
        for name, key in (('V-up-rht', 'response_header_timeout'), ('V-up-wt', 'write_timeout')):
            value = seconds(transport.get(key))
            found[name] = value is not None and value > 0
        wanted = {
            'V-rht': '10s', 'V-rt': '15s', 'V-wt': '15s', 'V-it': '30s', 'V-maxhdr': 32768,
            'V-body': [{'handler': 'request_body', 'max_size': 4096}], 'V-rbuf': 4096, 'V-wbuf': 4096,
            'V-resphdr': 2048, 'V-versions': ['1.1'], 'V-compression': False, 'V-buffers-absent': [],
            'V-no-body-replace': [], 'V-no-retries': False, 'V-no-dynamic': False, 'V-no-tracing': [],
            'V-dial': '3s', 'V-maxconns': 64, 'V-tickets': {'disabled': True}, 'V-ocsp': True,
            'V-storage': True, 'V-xfwd': [['Forwarded', 'X-Forwarded-*']],
            'V-up-rht': True, 'V-up-wt': True}
        # #1206 (bundled-edge-upstream-v1 §5): V-up-rt "absent" replaces "positive and finite"
        found.update({'V-up-rt': 'read_timeout' in transport, 'V-up-keys': sorted(transport)})
        wanted.update({'V-up-rt': False, 'V-up-keys': sorted(UPSTREAM_KEYS)})  # whole JSON keys
        self.assertEqual(found, wanted)


class Behaviour(EdgeCase):
    def test_v_versions(self):  # V-versions (ST l.250): the upstream sees HTTP/1.1 and no h2 preface
        status = self.edge.send(request(AUTH)).status
        records = self.edge.observer.dispatches()
        self.assertEqual((status, [(r.method, r.version) for r in records]), (200, [(b'GET', b'HTTP/1.1')]))

    def test_v_xfwd(self):  # V-xfwd: every Forwarded / X-Forwarded-* is replaced (AI l.423-424)
        data = request(AUTH, b'Forwarded: for=203.0.113.9', b'X-Forwarded-For: 203.0.113.9',
                       b'X-Forwarded-Host: evil.example', b'X-Forwarded-Proto: http', b'X-Forwarded-Port: 444',
                       b'X-Forwarded-Server: evil.example', b'X-Forwarded-Prefix: /evil', b'X-Forwarded-Foo: 1')
        self.assertEqual(self.forward(data), (200, [expected((b'Authorization', BEARER))]))

    def test_v_tickets(self):  # V-tickets (SC Q5): no TLS 1.3 session resumption
        context = self.edge.context()  # one context for both connections, so the session can be offered
        raw = socket.create_connection((ADDRESS, self.edge.port), timeout=5)
        with context.wrap_socket(raw, server_hostname='timer.example') as first:
            first.sendall(request(AUTH))
            status = read_response(first).status
            session = first.session
            ticket = session is not None and session.has_ticket
        raw = socket.create_connection((ADDRESS, self.edge.port), timeout=5)
        with context.wrap_socket(raw, server_hostname='timer.example', session=session) as second:
            second.sendall(request(AUTH))
            read_response(second)
            reused = second.session_reused
        self.assertEqual((status, ticket, reused), (200, False, False))


class Heads:
    """Test-only upstream answering each request with a 200 whose head carries an X-Pad field
    of `pads[target]` bytes, then closing."""

    def __init__(self, pads):
        self.pads, self.listener = pads, socket.create_server((ADDRESS, 0))
        self.port = self.listener.getsockname()[1]
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        while True:
            try:
                peer, _ = self.listener.accept()
            except OSError:
                return
            with peer:
                data = b''
                while b'\r\n\r\n' not in data:
                    chunk = peer.recv(65536)
                    if not chunk:
                        break
                    data += chunk
                target = data.split(b' ', 2)[1] if data.count(b' ') >= 2 else b''
                pad = b'a' * self.pads.get(target, 0)
                try:
                    peer.sendall(b'HTTP/1.1 200 OK\r\nX-Pad: ' + pad + b'\r\nContent-Length: 4\r\n'
                                 b'Connection: close\r\n\r\ndiag')
                except OSError:
                    pass

    def close(self):
        self.listener.close()


class ResponseHeadCap(unittest.TestCase):
    def test_v_resphdr(self):  # V-resphdr (ST l.254 max_response_header_size 2048), wide margin
        small, large = TARGET + b'-small', TARGET + b'-large'
        upstream = Heads({small: 1500, large: 3000})
        self.addCleanup(upstream.close)
        edge = Edge(upstream=f'{ADDRESS}:{upstream.port}')
        self.addCleanup(edge.close)
        statuses = [edge.send(request(AUTH, target=t)).status for t in (small, large)]
        self.assertEqual(statuses, [200, 502])


if __name__ == '__main__':
    unittest.main()
