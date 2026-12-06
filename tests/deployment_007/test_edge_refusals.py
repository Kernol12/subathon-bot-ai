# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENTTEST-007 T1 refusal rows: Connection nominations (C) and framing, protocol
and hop fields (F). A refusal is the stated status, connection close and ZERO backend
dispatch. Citations: ST = session-transport-v1 R2, AI = account-ingress v1 r2."""
import socket
import ssl
import unittest

from edge_harness import (ADDRESS, BEARER, HOST, TARGET, Z, EdgeCase, complete, cors, echoes, expected,
                          read_response, request)

AUTH = b'Authorization: ' + BEARER
# Go parser 400 (ST l.168, AI l.408): status, close, zero dispatch, no CORS (AI l.413 I16),
# the whole declared body (V592-11) and no byte after a framed body (V592-10).
REFUSED = (400, True, 0, [], True, b'')
# Go's stock 505 body, from net/http server.go: "%d %s: %s" of the code, StatusText(505)
# and the statusError text "unsupported protocol version" (ST l.595 fixed status text).
STOCK_505 = b'505 HTTP Version Not Supported: unsupported protocol version'
# The explicit refusal route (ST l.202-204, see EdgeCase.route_refusal): 400, close, zero
# dispatch, EMPTY body and nothing after it (T592-16/-18), no interim 1xx, the fixed
# `Cache-Control: no-store`, no CORS field, no echoed target or credential, and no
# response field carrying the row's own distinctive input or request version (T592-21).
ROUTE_REFUSED = (400, True, 0, b'', [], [b'no-store'], [], [], [], True)


def fixed(response):
    """A fixed Go stock refusal (ST l.205-209, l.594-595): the PARSED status of a complete
    final head, never a token cut from `raw`, so a status line alone fails (V592-12), and
    that head's exact status token (so `0417` fails, as the pre-round token did); no
    interim 1xx; every Access-Control-* name of every head; the whole declared body
    (V592-11); and every byte after the head, body and later reads together, so a reset
    inside it or one more byte, in the same read or a later one, fails (V592-10). The
    reason text and other fields are not fixed by the contract (echo scan instead)."""
    return (response.status, response.line.split(b' ')[1:2], response.interim, cors(response),
            complete(response), response.body + response.trailing)


def echoed(response, *inputs):
    """Rejected inputs found anywhere in the full response, raw/percent/base64 (ST l.594-595),
    including a complete input embedded in a longer token (V592-7)."""
    return [value for value in inputs if echoes(response.raw, value)]


class ConnectionNominations(EdgeCase):
    """ST l.213-223 whole-list CEL refusal; l.591 each name independently."""

    def test_c01_valid_then_nominating_occurrence(self):  # ST l.221-222; AI l.419
        data = request(AUTH, b'Connection: keep-alive', b'cOnNeCtIoN: cOoKiE')
        self.assertEqual(self.route_refusal(data, b'cOoKiE'), ROUTE_REFUSED)

    def test_c02_security_list(self):  # ST l.591
        value = b'Authorization, Origin, X-Subathon-CSRF'
        self.assertEqual(self.route_refusal(request(AUTH, b'Connection: ' + value), value), ROUTE_REFUSED)

    def test_c03_c12_each_nominated_name(self):  # ST l.170, l.591
        for name in (b'Cookie', b'Authorization', b'Origin', b'X-Subathon-CSRF', b'Host',
                     b'Content-Length', b'Accept', b'If-None-Match', b'X-Request-Id',
                     b'X-Forwarded-Proto'):
            with self.subTest(nominated=name):
                self.edge.observer.reset()
                self.assertEqual(self.route_refusal(request(AUTH, b'Connection: ' + name), name), ROUTE_REFUSED)

    def test_c13_outside_list_grammar(self):  # ST l.217 anchored expression
        for value in (b'close, upgrade', b'keep-alive,'):
            with self.subTest(connection=value):
                self.edge.observer.reset()
                self.assertEqual(self.route_refusal(request(AUTH, b'Connection: ' + value), value), ROUTE_REFUSED)


class Framing(EdgeCase):
    def test_f01_equal_zero_lengths_agree(self):  # ST l.168, l.592: may normalize to agreed 0
        status, dispatches = self.forward(request(AUTH, b'Content-Length: 0', b'Content-Length: 0'))
        plain = expected((b'Authorization', BEARER))
        self.assertIn((status, dispatches),
                      ((200, [plain]), (200, [{**plain, b'content-length': [b'0']}])))

    def test_f02_unequal_lengths(self):  # ST l.168 "`0` versus `00` still conflicts", l.592
        for values in ((b'0', b'00'), (b'0', b'1')):
            with self.subTest(lengths=values):
                self.edge.observer.reset()
                data = request(AUTH, *(b'Content-Length: ' + v for v in values), method=b'POST')
                self.assertEqual(self.refusal(data), REFUSED)

    def test_f03_malformed_length(self):  # AI l.408 (I11)
        for value in (b'+0', b'1x', b'18446744073709551616'):
            with self.subTest(length=value):
                self.edge.observer.reset()
                data = request(AUTH, b'Content-Length: ' + value, method=b'POST')
                self.assertEqual(self.refusal(data), REFUSED)

    def test_f04_chunked_refused(self):  # ST l.169, l.592 incl. CL+TE after Go deletes CL
        for fields in ((b'Transfer-Encoding: chunked',),
                       (b'Content-Length: 0', b'Transfer-Encoding: chunked')):
            with self.subTest(fields=fields):
                self.edge.observer.reset()
                data = request(AUTH, *fields, method=b'POST', body=b'0\r\n\r\n')
                self.assertEqual(self.route_refusal(data, b'chunked'), ROUTE_REFUSED)

    def test_f05_unsupported_coding(self):  # ST l.205 Go may emit fixed 501; AI l.408
        data = request(AUTH, b'Transfer-Encoding: gzip, chunked', method=b'POST', body=b'0\r\n\r\n')
        status, closed, count, access, whole, extra = self.refusal(data)
        self.assertEqual((status in (400, 501), closed, count, access, whole, extra),
                         (True, True, 0, [], True, b''))

    def test_f06_hop_fields_even_empty(self):  # ST l.173, l.199-204
        for name, value in ((b'Upgrade', b'websocket'), (b'Trailer', b'X-Late'), (b'TE', b'trailers'),
                            (b'Proxy-Connection', b'keep-alive')):
            for line, sent in ((name + b': ' + value, (value,)), (name + b':', ())):
                with self.subTest(field=line):
                    self.edge.observer.reset()
                    self.assertEqual(self.route_refusal(request(AUTH, line), *sent), ROUTE_REFUSED)

    def test_f07_unsupported_expect(self):  # ST l.173, l.205-209, l.594: Go 417/close, no echo
        # Go's sendExpectationFailed writes the head only, so the fixed body is empty.
        response = self.edge.send(request(AUTH, b'Expect: synthetic-secret'))
        self.assertEqual((fixed(response), response.closed, len(self.edge.observer.dispatches()),
                          echoed(response, b'synthetic-secret', TARGET, Z)),
                         ((417, [b'417'], [], [], True, b''), True, 0, []))

    def test_f08_expect_reaching_caddy(self):  # ST l.594 "explicit 400 refusal"
        for line, sent in ((b'Expect:', ()), (b'Expect: 100-continue', (b'100-continue',))):
            with self.subTest(field=line):
                self.edge.observer.reset()
                # The route tuple includes the interim list: no `100 Continue` (l.173).
                self.assertEqual(self.route_refusal(request(AUTH, line), *sent), ROUTE_REFUSED)

    def test_f09_http_3_0_request_line(self):  # ST l.205-209, l.595: Go 505/close, no echo
        response = self.edge.send(request(AUTH, version=b'HTTP/3.0'))
        self.assertEqual((fixed(response), response.closed, len(self.edge.observer.dispatches()),
                          echoed(response, b'HTTP/3.0', TARGET, Z)),
                         ((505, [b'505'], [], [], True, STOCK_505), True, 0, []))

    def test_f10_http_1_0_request_line(self):  # ST l.224-226 refuse non-H1.1
        self.assertEqual(self.route_refusal(request(AUTH, version=b'HTTP/1.0')), ROUTE_REFUSED)

    def test_f11_h2_preface_on_h1(self):  # AI l.412 (I15): no admitted request
        response = self.edge.send(b'PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n')
        success = response.status is not None and 200 <= response.status < 300
        self.assertEqual((success, len(self.edge.observer.dispatches())), (False, 0))

    def test_f12_h2_only_alpn(self):  # ST l.250 h1 only, refuse other ALPN; AI l.412
        # 593.18 sweep (R593U6-4), as u6: the client accepts any certificate, so only the
        # edge ends the handshake (a protocol-breaking edge still never completes TLS).
        # Once do_handshake returns, the outcome is the ALPN the edge chose (None: none).
        context = self.edge.context(alpn=('h2',))
        context.check_hostname = False  # must precede CERT_NONE
        context.verify_mode = ssl.CERT_NONE
        raw = socket.create_connection((ADDRESS, self.edge.port), timeout=5)
        with context.wrap_socket(raw, server_hostname=HOST, do_handshake_on_connect=False) as peer:
            try:
                peer.do_handshake()
            except (ssl.SSLError, ConnectionError):  # alert, reset or EOF during the handshake
                outcome = 'handshake-refused'
            else:
                outcome = peer.selected_alpn_protocol()
        self.assertEqual((outcome, len(self.edge.observer.dispatches())), ('handshake-refused', 0))

    def test_f13_plaintext_on_tls_port(self):  # ST l.235 no plaintext forwarding or redirect
        with socket.create_connection((ADDRESS, self.edge.port), timeout=5) as peer:
            peer.sendall(request(AUTH))
            response = read_response(peer)
        self.edge.responses.append(response)  # also under the I16 CORS check in tearDown
        self.assertEqual((len(self.edge.observer.dispatches()), b'location' in response.raw.lower()),
                         (0, False))

    def test_f14_no_http3_listener(self):  # ST l.250 no H3/QPACK state
        self.assertEqual(self.edge.udp_listening(), False)


if __name__ == '__main__':
    unittest.main()
