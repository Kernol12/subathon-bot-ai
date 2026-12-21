# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENT-001 N07–N10. Only N09 runs the admitted launcher and gate."""
import contextlib
import hashlib
import http.client
import http.server
import io
import os
from pathlib import Path
import socket
import ssl
import stat
import subprocess
import sys
import tempfile
import threading
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from test_layout import DEPLOY, EDGE_RUN, SETTINGS, TLS, Site, edge_start

PROFILE = DEPLOY / "caddy"
LOOPBACK = "127.0.0.1"
HOST = "timer.example"
CONTROL = {"PATH", "LANG", "LC_ALL", "LC_CTYPE", "TMPDIR", "HOME", "XDG_DATA_HOME", "XDG_CONFIG_HOME"}

# Stand-ins run in separate processes. A PID sent on the actual connection lets
# the gate distinguish the accepted socket on stdin from an unrelated descriptor.
LAUNCH = """
import os, signal, socket, sys
from pathlib import Path
private = Path(os.environ['SUBATHON_EDGE_PRIVATE'])
private.mkdir(mode=0o700, exist_ok=True)
(private / 'loaded').touch(exist_ok=False)
if sys.argv[1] == 'exit':
    sys.exit(2)
if sys.argv[1] != 'silent':
    host, port = os.environ['SUBATHON_EDGE_PINGBACK'].split(':')
    sock = socket.create_connection((host, int(port)), timeout=2)
    sock.sendall(str(os.getpid()).encode() + b'\\n')
signal.pause()
"""
READY = """
from pathlib import Path
import os, sys
pid = Path(os.environ['SUBATHON_EDGE_PRIVATE']).parent / 'caddy.pid'
if pid.exists() or sys.stdin.readline() != sys.argv[2] + '\\n':
    sys.exit(2)
sys.exit(int(sys.argv[1] == 'refuse'))
"""


class EdgeStart(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name).resolve()
        self.site = Site(self.root)
        self.runtime = self.site.path(EDGE_RUN)
        self.tls = self.site.path(TLS)
        self.pidfile = self.runtime / "caddy.pid"
        self.caddy = Path(os.environ["SUBATHON_SESSION010_CADDY"])

    def fresh_runtime(self, suffix):
        self.runtime.rename(self.root / suffix)
        self.runtime.mkdir(mode=0o700)

    @contextlib.contextmanager
    def attempt(self, scenario, settings=None):
        """Observe launch and ready, keeping every real child in the cleanup scope."""
        settings = dict(SETTINGS if settings is None else settings)
        live = scenario == "real"
        children = []
        output = io.StringIO()
        deadline = 8 if live else 1
        with tempfile.TemporaryFile() as log:
            def spawn(argv, **kwargs):
                self.assertFalse(kwargs.get("shell", False))
                argv = list(map(str, argv))
                env = kwargs["env"].copy()
                self.assertEqual(env["SUBATHON_EDGE_BIND"], LOOPBACK)
                self.assertEqual(env["SUBATHON_EDGE_PORT"], str(settings["port"]))
                self.assertEqual(env["SUBATHON_EDGE_UPSTREAM"], settings["upstream"])
                self.assertEqual(env["SUBATHON_EDGE_CERT"], str(self.tls / "fullchain.pem"))
                self.assertEqual(env["SUBATHON_EDGE_KEY"], str(self.tls / "privkey.pem"))
                self.assertEqual(env["SUBATHON_EDGE_PRIVATE"], str(self.runtime / "private"))
                host, port = env["SUBATHON_EDGE_PINGBACK"].split(":")
                self.assertEqual(host, LOOPBACK)
                self.assertTrue(0 < int(port) <= 65535)
                self.assertFalse(self.pidfile.exists(), "PID published before gate exit")
                if not children:
                    self.assertEqual(argv, [str(PROFILE / "launch"), str(self.caddy),
                                            str(PROFILE / "caddy.json")])
                    script = LAUNCH
                else:
                    self.assertEqual(len(children), 1)
                    self.assertEqual(argv, [str(PROFILE / "ready"), str(children[0].pid)])
                    self.assertEqual(env, children[0].declared)
                    script = READY
                if not live:
                    argv = [sys.executable, "-B", "-c", script, scenario, *argv[1:]]
                kwargs.update(stdout=log, stderr=log)
                child = subprocess.Popen(argv, **kwargs)
                child.declared = env
                children.append(child)
                return child

            try:
                started = time.monotonic()
                with patch.dict(os.environ, {"UNRELATED": "discard", "GODEBUG": "discard"}), \
                        contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
                    result = edge_start.start(settings, runtime=self.runtime, tls=self.tls,
                                              profile=PROFILE, caddy=self.caddy, timeout=deadline,
                                              popen=spawn)
                self.assertLess(time.monotonic() - started, deadline + 2)
                yield result, children
            finally:
                for child in reversed(children):
                    if child.poll() is None:
                        child.kill()
                    child.wait(timeout=5)
                log.seek(0)
                captured = log.read() + output.getvalue().encode()
                self.assertFalse(any(marker in captured for marker in
                                     (b"PRIVATE KEY", b"synthetic metadata marker", b"0" * 64)),
                                 "credential content in output")

    def admitted(self, result, children):
        self.assertEqual(len(children), 2, "expected one launch and one gate")
        launch, gate = children
        self.assertEqual(gate.returncode, 0, "gate must finish successfully")
        self.assertIsNone(launch.poll())
        self.assertIs(result, True)
        self.assertTrue(self.pidfile.is_file())
        self.assertEqual(self.pidfile.read_text().splitlines(), [str(launch.pid)])
        return launch.declared

    def test_N07(self):
        with self.attempt("success") as attempt:
            env = self.admitted(*attempt)
            declared = {"BIND": LOOPBACK, "PORT": "443", "AUTHORITY": HOST,
                        "UPSTREAM": "127.0.0.1:18080", "NOFILE": "4096",
                        "MEMORY_MAX": "1073741824", "THREADS_MAX": "128",
                        "CERT": str(self.tls / "fullchain.pem"), "KEY": str(self.tls / "privkey.pem"),
                        "PRIVATE": str(self.runtime / "private"),
                        "PINGBACK": env["SUBATHON_EDGE_PINGBACK"]}
            self.assertEqual({k: v for k, v in env.items() if k not in CONTROL},
                             {"SUBATHON_EDGE_" + k: v for k, v in declared.items()})

    def test_N08(self):
        for failure in ("refuse", "exit", "silent"):
            with self.subTest(failure=failure):
                before = self.tls_snapshot()
                with self.attempt(failure) as (result, children):
                    self.assertEqual(len(children), 2 if failure == "refuse" else 1, failure)
                    self.assertIs(result, False)
                    self.assertFalse(self.pidfile.exists())
                    for child in children:
                        self.assertIsNotNone(child.returncode, "child was not reaped")
                    if failure == "refuse":
                        self.assertEqual(children[1].returncode, 1)
                with self.attempt("success") as (result, children):
                    self.assertIs(result, False, "stale private directory")
                    self.assertEqual(children, [])
                    self.assertFalse(self.pidfile.exists())
                self.fresh_runtime(failure)
                with self.attempt("success") as attempt:
                    self.admitted(*attempt)
                self.assertEqual(self.tls_snapshot(), before)
            self.fresh_runtime(failure + "-retry")

    def test_N09(self):
        sys.path.insert(0, str(DEPLOY.parent / "tests" / "deployment_007"))
        from edge_harness import CADDY_SHA256, Edge

        self.assertEqual(hashlib.sha256(self.caddy.read_bytes()).hexdigest(), CADDY_SHA256)
        observed = []

        class Backend(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                observed.append((self.path, self.headers.get_all("Host"),
                                 self.headers.get_all("X-Forwarded-Host"),
                                 self.headers.get_all("X-Forwarded-Proto")))
                self.send_response(204)
                self.end_headers()

            def log_message(self, *args):
                pass

        with http.server.HTTPServer((LOOPBACK, 0), Backend) as backend:
            Edge._pki(SimpleNamespace(work=self.root))
            for source, dest in (("leaf.crt.pem", "fullchain.pem"), ("leaf.key.pem", "privkey.pem")):
                (self.root / source).replace(self.tls / dest).chmod(0o440)
            context = ssl.create_default_context(cafile=str(self.root / "ca.crt.pem"))
            # The synthetic _pki chain lacks an AKI, and Python 3.13+ defaults to strict verification.
            context.verify_flags &= ~ssl.VERIFY_X509_STRICT
            context.set_alpn_protocols(["http/1.1"])
            port = Edge._free_port()
            settings = SETTINGS | {"port": port, "upstream": f"{LOOPBACK}:{backend.server_port}"}
            worker = threading.Thread(target=backend.serve_forever, daemon=True)
            worker.start()
            try:
                with self.attempt("real", settings) as attempt:
                    self.admitted(*attempt)
                    self.assertEqual(observed, [])
                    with socket.create_connection((LOOPBACK, port), timeout=5) as raw:
                        with context.wrap_socket(raw, server_hostname=HOST) as peer:
                            client = http.client.HTTPConnection(HOST)
                            client.sock = peer
                            client.request("GET", "/api/reference/v1/timer",
                                           headers={"Authorization": "Bearer " + "0" * 64})
                            with client.getresponse() as response:
                                self.assertEqual(response.status, 204)
                    self.assertEqual(observed, [("/api/reference/v1/timer", [HOST], [HOST], ["https"])])
            finally:
                backend.shutdown()
                worker.join(timeout=2)

    def tls_snapshot(self):
        return {p.name: (s.st_ino, s.st_ctime_ns, stat.S_IMODE(s.st_mode))
                for p in self.tls.iterdir() for s in [p.lstat()]}

    def test_N10(self):
        # A stopped installation with a previously published PID and old private state.
        self.pidfile.write_text("1234\n")
        (self.runtime / "private").mkdir(mode=0o700)
        self.fresh_runtime("stopped")
        self.tls.rename(self.root / "rollback")
        self.tls.mkdir(mode=0o750)
        chain = self.tls / "fullchain.pem"
        chain.write_text("replacement")
        chain.chmod(0o440)
        self.assertIs(self.site.check("edge"), False, "incomplete pair must block ExecStart")
        self.assertFalse(self.pidfile.exists())
        key = self.tls / "privkey.pem"
        key.write_text("replacement test only")
        key.chmod(0o440)
        replacement = self.tls_snapshot()
        self.assertIs(self.site.check("edge"), True)
        self.assertEqual({name: record[2] for name, record in replacement.items()},
                         {"fullchain.pem": 0o440, "privkey.pem": 0o440})
        with self.attempt("refuse") as (result, children):
            self.assertEqual(len(children), 2)
            self.assertIs(result, False)
            self.assertFalse(self.pidfile.exists())
        self.fresh_runtime("refused")
        with self.attempt("success") as attempt:
            self.admitted(*attempt)
        self.assertEqual(self.tls_snapshot(), replacement)
