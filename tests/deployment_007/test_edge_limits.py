# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENTTEST-007 T2 rows: head/body budgets (B), URL/authority/TLS/peer (U) and
G10 field syntax. ST = session-transport-v1 R2, AI = account-ingress v1 r2; readings
per advisor 592.2/592.3. Expected values are hand-derived, never from a run."""
import os
import socket
import ssl
import time
import unittest

from edge_harness import ADDRESS, BEARER, TARGET, EdgeCase, cors, excess, expected, request, tcp_sockets

AUTH = b'Authorization: ' + BEARER
# Go parser 400: status, close, zero dispatch, no CORS (AI l.413), whole declared body
# (V592-11) and no byte after a framed body (V592-10); see EdgeCase.refusal.
REFUSED = (400, True, 0, [], True, b'')
# ST l.202-204 refusal route (EdgeCase.route_refusal): empty body, no 1xx, no-store, no CORS, no echo.
ROUTE_REFUSED = (400, True, 0, b'', [], [b'no-store'], [], [], [], True)


def pad(total):
    """P1 plus one X-Pad field making the complete external request `total` bytes."""
    return request(AUTH, b'X-Pad: ' + b'a' * (total - len(request(AUTH)) - 9))


def with_host(host, *fields):
    return b'\r\n'.join([b'GET ' + TARGET + b' HTTP/1.1', b'Host: ' + host, *fields]) + b'\r\n\r\n'


class Budgets(EdgeCase):
    def refused(self, data, **kwargs):
        """(2xx?, closed, dispatches, Access-Control-* names, bytes after a framed body):
        an oversize refusal is (False, True, 0, [], b''). The status is any non-2xx (ST
        l.251 "parser refusal/close"); no CORS permission on parser-limit paths (AI l.413
        I16); excess() per V592-10, W1 limit for a close-delimited body."""
        response = self.edge.send(data, **kwargs)
        success = response.status is not None and 200 <= response.status < 300
        return (success, response.closed, len(self.edge.observer.dispatches()), cors(response),
                excess(response))

    def test_b1_head_over_40960_whole(self):  # ST l.251, l.598; AI l.406 (I09), l.421 (I24)
        data = pad(40961)
        self.assertEqual(len(data), 40961)
        self.assertEqual(self.refused(data), (False, True, 0, [], b''))

    def test_b2_head_over_40960_split_or_many_fields(self):  # AI l.438-439; ST l.251
        many = request(AUTH, *(b'X-F%04d: aaaaaaaaaa' % i for i in range(2000)))
        self.assertGreater(len(many), 40960)
        for name, data, pieces in (('bytewise', pad(40961), 40961), ('fields', many, 1)):
            with self.subTest(head=name):
                self.edge.observer.reset()
                self.assertEqual(self.refused(data, pieces=pieces), (False, True, 0, [], b''))

    def test_b3_head_30000_control(self):  # ST l.251: kept clear of the 32768 bound
        value = b'a' * (30000 - 149 - 9)  # P1 is 149 bytes; `X-Pad: ` + CRLF adds 9
        self.assertEqual(self.forward(pad(30000)),
                         (200, [expected((b'Authorization', BEARER), (b'X-Pad', value))]))

    def test_b4_body_4097(self):  # ST l.252, l.598; G5 per 592.2: partial forwarding not asserted
        data = request(AUTH, b'Content-Length: 4097', method=b'POST', body=b'a' * 4097)
        response = self.edge.send(data)
        success = response.status is not None and 200 <= response.status < 300
        complete = sum(len(d.body) == 4097 for d in self.edge.observer.dispatches())
        self.assertEqual((success, complete, cors(response)), (False, 0, []))  # AI l.413 I16

    def test_b5_large_chunked_body(self):  # ST l.169, l.253-254; G11: read_timeout 15 s + 2
        body = (b'4000\r\n' + b'a' * 0x4000 + b'\r\n') * 64 + b'0\r\n\r\n'
        start = time.monotonic()
        data = request(AUTH, b'Transfer-Encoding: chunked', method=b'POST', body=body)
        success, _, count, access, extra = self.refused(data)
        self.assertEqual((success, count, time.monotonic() - start <= 17, access, extra),
                         (False, 0, True, [], b''))

    def test_b6_trickled_head(self):  # ST l.254 read_header_timeout 10 s; G11: + 2 s
        closed_at = None
        with self.edge.connect() as peer:
            peer.settimeout(1)
            start = time.monotonic()
            for byte in request(AUTH)[:14]:
                try:
                    peer.sendall(bytes([byte]))
                    if peer.recv(1) == b'':
                        closed_at = time.monotonic() - start
                        break
                except socket.timeout:
                    continue
                except (ssl.SSLError, OSError):
                    closed_at = time.monotonic() - start
                    break
        self.assertEqual((closed_at is not None and closed_at <= 12,
                          len(self.edge.observer.dispatches())), (True, 0))


class Authority(EdgeCase):
    def test_u1_absolute_form(self):  # ST l.226-229
        data = request(AUTH, target=b'https://timer.example' + TARGET)
        self.assertEqual(self.route_refusal(data, b'https://timer.example'), ROUTE_REFUSED)

    def test_u2_literal_fragment(self):  # ST l.228-229
        self.assertEqual(self.route_refusal(request(AUTH, target=TARGET + b'#frag'), b'#frag'), ROUTE_REFUSED)

    def test_u3_wrong_authority(self):  # ST l.174, l.232-234; AI l.410 (I13)
        # The first three parse as hosts, so the refusal route answers (empty body). The
        # last two Go's own parser may already refuse; its stock 400 is not bound by l.204.
        for host, route in ((b'timer.example.evil', True), (b'timer.example:444', True),
                            (b'[fe80::1%25lo]', True), (b'user@timer.example', False),
                            ('tïmer.example'.encode(), False)):
            with self.subTest(host=host):
                self.edge.observer.reset()
                if route:
                    self.assertEqual(self.route_refusal(with_host(host, AUTH), host), ROUTE_REFUSED)
                else:
                    self.assertEqual(self.refusal(with_host(host, AUTH)), REFUSED)

    def test_u4_duplicate_host(self):  # AI l.410 (I13)
        self.assertEqual(self.refusal(request(AUTH, b'Host: timer.example')), REFUSED)

    def test_u5_canonical_case_and_port(self):  # ST l.113-116, l.174; G7 per 592.2
        status, dispatches = self.forward(with_host(b'TIMER.EXAMPLE:443', AUTH))
        self.assertEqual((status, [d.get(b'host') for d in dispatches]), (200, [[b'TIMER.EXAMPLE:443']]))

    def test_u6_sni_mismatch(self):  # AI l.260; G7 per 592.3 point 4: refused handshake only
        # 593.16: refused means TLS never completes. Once do_handshake returns, the row
        # is 'negotiated' whatever send or the first read then does (reset, SSLError,
        # EOF, timeout or bytes). A TCP connect failure is not a refusal and errors.
        # R593U6-1: the client accepts any certificate, so only the server (edge) can end
        # the handshake; a certificate the client would reject still counts as negotiated.
        context = self.edge.context()
        context.check_hostname = False  # must precede CERT_NONE
        context.verify_mode = ssl.CERT_NONE
        raw = socket.create_connection((ADDRESS, self.edge.port), timeout=5)
        with context.wrap_socket(raw, server_hostname='other.example', do_handshake_on_connect=False) as peer:
            try:
                peer.do_handshake()
            except (ssl.SSLError, ConnectionError):  # alert, reset or EOF during the handshake
                outcome = 'handshake-refused'
            else:
                outcome = 'negotiated'
                try:
                    peer.sendall(request(AUTH))  # lets a forwarding edge reach the observer
                    peer.recv(1)
                except OSError:  # SSLError, ConnectionError and TimeoutError alike
                    pass
        time.sleep(0.3)
        self.assertEqual((outcome, self.edge.observer.connections), ('handshake-refused', 0))

    def test_u7_hostile_forwarding_replaced(self):  # ST l.174, l.274; AI l.270-272, l.423; G3
        data = request(AUTH, b'Forwarded: for=203.0.113.9;proto=http', b'X-Forwarded-For: 203.0.113.9',
                       b'X-Forwarded-Proto: http', b'X-Forwarded-Host: evil.example')
        self.assertEqual(self.forward(data), (200, [expected((b'Authorization', BEARER))]))

    def test_u8_configured_peer_both_ends(self):  # ST l.269-272; AI l.264-270; Q8, 588.11
        self.edge.send(request(AUTH))
        peers = [d.peer[1] if d.peer else None for d in self.edge.observer.dispatches()]
        upstream = self.edge.observer.port
        edge, own = tcp_sockets(self.edge.caddy.pid, '01'), tcp_sockets(os.getpid(), '01')
        self.assertEqual([((p, upstream) in edge, (upstream, p) in own) for p in peers], [(True, True)])


class FieldSyntax(EdgeCase):
    def test_g10a_whitespace_before_colon(self):  # RFC 9112 §5.1 per 592.2
        self.assertEqual(self.refusal(request(b'Authorization : ' + BEARER)), REFUSED)

    def test_g10b_nul_or_del_never_forwarded(self):  # 592.2: never reaches the backend
        for byte in (b'\x00', b'\x7f'):
            with self.subTest(byte=byte):
                self.edge.observer.reset()
                self.edge.send(request(AUTH, b'X-Note: a' + byte + b'b'))
                carried = [(n, v) for d in self.edge.observer.dispatches() for n, v in d.fields
                           if byte in n or byte in (v or b'')]  # a colonless line keeps its bytes in n
                self.assertEqual(carried, [])


if __name__ == '__main__':
    unittest.main()
