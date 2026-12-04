# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENTTEST-007 T2 edge reload rows (R1, R2), derived from account-ingress v1 r2
l.331-336: "exact active config/artifact/isolation must be known before readiness
resumes … Unknown/failed/partial reload or policy source → unavailable/close."
Per advisor 592.3 the app-side generation/503 rows (I14 l.411, I17 l.414) stay with
SESSION-010/API-001, and no loaded-config proof is claimed here. Both rows also scan
for canaries across the reload (AI l.416 I19, T592-9)."""
import shutil
import socket
import tempfile
import unittest
from pathlib import Path

from edge_harness import ADDRESS, BEARER, Edge, by_name, expected, request
from test_edge_logs import canaries, canary_request, hits

AUTH = b'Authorization: ' + BEARER


def listening(port):
    try:
        socket.create_connection((ADDRESS, port), timeout=2).close()
        return True
    except OSError:
        return False


class Reload(unittest.TestCase):
    def test_r1_changed_peer_takes_effect_only_after_restart(self):
        old = Edge()
        self.addCleanup(old.close)
        c = canaries(b'foxtrot')
        old.send(canary_request(c))
        old.observer.reset()
        old.caddy.terminate()
        old.caddy.wait(timeout=10)
        # A launcher that leaves the old edge running fails here, before any new start.
        self.assertEqual(listening(old.port), False)
        new = Edge(port=old.port)  # same file, changed configured peer (a new observer)
        self.addCleanup(new.close)
        new.send(request(AUTH))
        new.send(canary_request(c))
        forwarded = [by_name(d.fields) for d in new.observer.dispatches()][:1]
        self.assertEqual((len(old.observer.dispatches()), forwarded, hits(old, c), hits(new, c)),
                         (0, [expected((b'Authorization', BEARER))], [], []))

    def test_r2_failed_replacement_never_ready(self):
        directory = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, directory, True)
        (directory / 'broken.json').write_text('{"admin": {"disabled": true},\n')
        edge = Edge(config=directory / 'broken.json', require_ready=False)
        self.addCleanup(edge.close)
        c = canaries(b'hotel')
        if edge.ready:
            edge.send(canary_request(c))
        self.assertEqual((edge.ready, edge.observer.connections, hits(edge, c)), (False, 0, []))


if __name__ == '__main__':
    unittest.main()
