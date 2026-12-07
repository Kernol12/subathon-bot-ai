# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENTTEST-007 T1 forwarding rows: positive controls (P), occurrences (O) and
legacy line syntax (L). Citations: ST = session-transport-v1 R2, AI = account-ingress
v1 r2. Expected fields are hand-derived from those lines, never from a run."""
import unittest

from edge_harness import (BEARER, COOKIE, TARGET, Z, EdgeCase, by_name, expected,
                          projection, request)

AUTH = b'Authorization: ' + BEARER
ACCOUNT = b'Cookie: ' + COOKIE
MARKER = b'X-Subathon-CSRF: 1'
ORIGIN = b'Origin: https://timer.example'
OK = 200


class Positive(EdgeCase):
    def test_p1_desktop149(self):  # AI l.390-394; ST l.172 Via 16, l.174 META 87
        data = request(AUTH)
        self.assertEqual(len(data), 149)
        status, dispatches = self.forward(data)
        self.assertEqual((status, dispatches, [projection(r) for r in self.edge.observer.records]),
                         (OK, [expected((b'Authorization', BEARER))], [252]))

    def test_p2_browser179(self):  # same; B179 control of SESSION-010
        data = request(ACCOUNT, MARKER)
        self.assertEqual(len(data), 179)
        status, dispatches = self.forward(data)
        self.assertEqual((status, dispatches, [projection(r) for r in self.edge.observer.records]),
                         (OK, [expected((b'Cookie', COOKIE), (b'X-Subathon-CSRF', b'1'))], [282]))

    def test_p3_connection_allowlist(self):  # ST l.170, l.217, l.591 valid controls
        for value in (b'keep-alive', b'close', b'', b'Close ,\tkeep-alive'):
            with self.subTest(connection=value):
                self.edge.observer.reset()
                self.assertEqual(self.forward(request(AUTH, b'Connection: ' + value)),
                                 (OK, [expected((b'Authorization', BEARER))]))

    def test_p4_padding_normalized(self):  # ST l.597; AI l.407 (I10): 4097 external bytes
        data = request(AUTH, b'X-Pad: ' + b' ' * 3938 + b'a')
        self.assertEqual(len(data), 4097)
        status, dispatches = self.forward(data)
        self.assertEqual((status, dispatches, [projection(r) for r in self.edge.observer.records]),
                         (OK, [expected((b'Authorization', BEARER), (b'X-Pad', b'a'))], [262]))

    def test_p5_padding_intact(self):  # AI l.407: 3836 bytes give app 4097, edge forwards
        status, dispatches = self.forward(request(AUTH, b'X-Pad: ' + b'a' * 3836))
        self.assertEqual((status, dispatches, [projection(r) for r in self.edge.observer.records]),
                         (OK, [expected((b'Authorization', BEARER), (b'X-Pad', b'a' * 3836))], [4097]))

    def test_p6_empty_query_preserved(self):  # ST l.174 "Preserve escaped path and empty ?"
        self.edge.send(request(AUTH, target=TARGET + b'?'))
        self.assertEqual([d.target for d in self.edge.observer.dispatches()], [TARGET + b'?'])

    def test_p7_escaped_alias_preserved(self):  # ST l.174, l.229-230
        self.edge.send(request(AUTH, target=b'/api/reference/v1/%74imer'))
        self.assertEqual([d.target for d in self.edge.observer.dispatches()],
                         [b'/api/reference/v1/%74imer'])

    def test_p8_small_body(self):  # ST l.252 admitted body <= 4096
        data = request(ACCOUNT, MARKER, ORIGIN, b'Content-Length: 4', method=b'POST', body=b'null')
        status, dispatches = self.forward(data)
        self.assertEqual((status, dispatches, [d.body for d in self.edge.observer.records]),
                         (OK, [expected((b'Cookie', COOKIE), (b'X-Subathon-CSRF', b'1'),
                                        (b'Origin', b'https://timer.example'),
                                        (b'Content-Length', b'4'))], [b'null']))

    def test_p9_body_4096(self):  # ST l.252
        body = b'a' * 4096
        status, _ = self.forward(request(AUTH, b'Content-Length: 4096', method=b'POST', body=body))
        self.assertEqual((status, [d.body for d in self.edge.observer.records]), (OK, [body]))


class Occurrences(EdgeCase):
    """Every security occurrence reaches the backend unchanged (ST l.166, l.589-590)."""

    def row(self, *pairs):
        lines = [name + b': ' + value if value else name + b':' for name, value in pairs]
        self.assertEqual(self.forward(request(*lines)), (OK, [expected(*pairs)]))

    def test_o01_two_authorization(self):  # ST l.589; AI l.401 block A
        self.row((b'Authorization', BEARER), (b'Authorization', BEARER))

    def test_o02_comma_combined_authorization(self):  # ST l.45-46
        self.row((b'Authorization', BEARER + b', ' + BEARER))

    def test_o03_empty_authorization(self):  # ST l.44-45, l.589
        self.row((b'Authorization', b''))
        self.edge.observer.reset()
        self.row((b'Authorization', b''), (b'Cookie', COOKIE), (b'X-Subathon-CSRF', b'1'))

    def test_o04_pair_twice_in_one_cookie(self):  # ST l.590; AI l.402
        self.row((b'Cookie', COOKIE + b'; ' + COOKIE), (b'X-Subathon-CSRF', b'1'))

    def test_o05_cookie_across_fields(self):  # AI l.383 block D
        self.row((b'Cookie', COOKIE), (b'Cookie', COOKIE), (b'X-Subathon-CSRF', b'1'))

    def test_o06_unrelated_cookies_kept(self):  # AI l.402
        self.row((b'Cookie', b'a=1'), (b'Cookie', COOKIE), (b'Cookie', b'a=2'),
                 (b'X-Subathon-CSRF', b'1'))

    def test_o07_cookie_syntax_unrepaired(self):  # AI l.403
        for value in (b'', b'a=1;;b=2', b'__Host-subathon_session="' + Z + b'"'):
            with self.subTest(cookie=value):
                self.edge.observer.reset()
                self.row((b'Cookie', value), (b'X-Subathon-CSRF', b'1'))

    def test_o08_origin_occurrences(self):  # ST l.590; AI l.404 block B
        origin = b'https://timer.example'
        for pairs in (((b'Origin', origin), (b'oRiGiN', origin)), ((b'Origin', b''),),
                      ((b'Origin', b'null'),), ((b'Origin', origin + b', ' + origin),)):
            with self.subTest(origin=pairs):
                self.edge.observer.reset()
                self.row((b'Cookie', COOKIE), (b'X-Subathon-CSRF', b'1'), *pairs)

    def test_o09_marker_occurrences(self):  # AI l.377 block C
        self.row((b'Cookie', COOKIE), (b'X-Subathon-CSRF', b'1'), (b'x-subathon-csrf', b'1'))
        self.edge.observer.reset()
        self.row((b'Cookie', COOKIE), (b'X-Subathon-CSRF', b'1, 1'))

    def test_o10_mixed_credentials(self):  # AI l.404
        self.row((b'Cookie', COOKIE), (b'X-Subathon-CSRF', b'1'),
                 (b'Authorization', b'Basic synthetic'))
        self.edge.observer.reset()
        self.row((b'Authorization', BEARER), (b'Origin', b'https://timer.example'),
                 (b'X-Subathon-CSRF', b'1'))

    def test_o11_incoming_via_kept(self):  # ST l.172, l.593; AI l.420 (I23): P1's 6 + 2, 286
        # Full per-name ordered lists and exactly one dispatch (V592-5); expected() appends
        # the edge's own `Via: 1.1 Caddy` after both incoming values (ST l.172).
        status, dispatches = self.forward(request(AUTH, b'Via: 1.0 edge-a', b'vIa: 1.1 edge-b'))
        records = self.edge.observer.records
        self.assertEqual((status, dispatches, [len(r.fields) for r in records], [projection(r) for r in records]),
                         (OK, [expected((b'Authorization', BEARER), (b'Via', b'1.0 edge-a'),
                                        (b'Via', b'1.1 edge-b'))], [8], [286]))

    def test_o12_incoming_via_with_pad(self):  # AI l.420: normalized X-Pad:a gives 296
        status, dispatches = self.forward(request(AUTH, b'Via: 1.0 edge-a', b'vIa: 1.1 edge-b', b'X-Pad: a'))
        records = self.edge.observer.records
        self.assertEqual((status, dispatches, [projection(r) for r in records]),
                         (OK, [expected((b'Authorization', BEARER), (b'Via', b'1.0 edge-a'),
                                        (b'Via', b'1.1 edge-b'), (b'X-Pad', b'a'))], [296]))

    def test_o13_enumerated_metadata_only(self):  # ST l.171
        _, dispatches = self.forward(request(AUTH, b'User-Agent: first', b'User-Agent: second'))
        self.assertEqual(dispatches, [expected((b'Authorization', BEARER), (b'User-Agent', b'first'))])
        self.edge.observer.reset()
        _, dispatches = self.forward(request(AUTH, b'User-Agent:'))
        self.assertEqual(dispatches, [expected((b'Authorization', BEARER))])
        self.edge.observer.reset()
        _, dispatches = self.forward(request(AUTH, b'Pragma: no-cache'))
        self.assertIn(dispatches, ([expected((b'Authorization', BEARER), (b'Pragma', b'no-cache'))],
                                   [expected((b'Authorization', BEARER), (b'Pragma', b'no-cache'),
                                             (b'Cache-Control', b'no-cache'))]))


class LegacySyntax(EdgeCase):
    """ST §1.1 row 2: the edge MAY normalize legacy syntax (l.167, l.176-183, l.596).
    Each row accepts exactly two outcomes: refusal with zero dispatch, or one dispatch
    whose fields equal the normalized occurrence list."""

    def either(self, data, *pairs):
        status, dispatches = self.forward(data)
        self.assertIn((status, dispatches), ((OK, [expected(*pairs)]),) +
                      tuple((code, []) for code in (400, None)))

    def test_l1_fold_after_scheme(self):  # ST l.176-178
        self.either(request(b'Authorization: Bearer', b' ' + Z), (b'Authorization', BEARER))

    def test_l2_fold_inside_token(self):  # ST l.177-178: inserted SP, never repaired
        self.either(request(b'Authorization: Bearer ' + Z[:32], b' ' + Z[32:]),
                    (b'Authorization', b'Bearer ' + Z[:32] + b' ' + Z[32:]))

    def test_l3_bare_lf(self):  # ST l.167 "CRLF or LF line endings"
        self.either(request(AUTH, eol=b'\n'), (b'Authorization', BEARER))

    def test_l4_outer_whitespace_trimmed(self):  # ST l.167 "trimming outer SP/HTAB"
        self.either(request(b'Authorization: \t' + BEARER + b' \t'), (b'Authorization', BEARER))

    def test_l5_fold_after_cookie_semicolon(self):  # ST l.179
        self.either(request(b'Cookie: ' + COOKIE + b';', b' ' + COOKIE, MARKER),
                    (b'Cookie', COOKIE + b'; ' + COOKIE), (b'X-Subathon-CSRF', b'1'))


if __name__ == '__main__':
    unittest.main()
