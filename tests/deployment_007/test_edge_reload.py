# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENTTEST-007 T2 edge reload rows (R1, R2), derived from account-ingress v1 r2
l.331-336: "exact active config/artifact/isolation must be known before readiness
resumes … Unknown/failed/partial reload or policy source → unavailable/close."
Per advisor 592.3 the app-side generation/503 rows (I14 l.411, I17 l.414) stay with
SESSION-010/API-001, and no loaded-config proof is claimed here."""
import shutil
import socket
import tempfile
import unittest
from pathlib import Path

from edge_harness import ADDRESS, BEARER, Edge, by_name, expected, request

AUTH = b'Authorization: ' + BEARER


class Reload(unittest.TestCase):
    def test_r1_changed_peer_takes_effect_only_after_restart(self):
        old = Edge()
        self.addCleanup(old.close)
        old.send(request(AUTH))
        old.observer.reset()
        old.caddy.terminate()
        old.caddy.wait(timeout=10)
        try:  # during the swap nothing may forward
            with socket.create_connection((ADDRESS, old.port), timeout=2):
                pass
            swap = 'accepted'
        except OSError:
            swap = 'refused'
        new = Edge(port=old.port)  # same file, changed configured peer (a new observer)
        self.addCleanup(new.close)
        new.send(request(AUTH))
        forwarded = [by_name(d.fields) for d in new.observer.dispatches()]
        self.assertEqual((swap, len(old.observer.dispatches()), forwarded),
                         ('refused', 0, [expected((b'Authorization', BEARER))]))

    def test_r2_failed_replacement_never_ready(self):
        directory = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, directory, True)
        (directory / 'Caddyfile').write_text('{\n\tbroken\n')
        edge = Edge(config=directory / 'Caddyfile', require_ready=False)
        self.addCleanup(edge.close)
        self.assertEqual((edge.ready, edge.observer.connections), (False, 0))


if __name__ == '__main__':
    unittest.main()
