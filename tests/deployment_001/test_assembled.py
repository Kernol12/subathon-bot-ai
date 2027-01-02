# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENT-001 F01–F03 and F05. Only the disposable deployment-assembled VM may run these."""
import contextlib
import errno
import http.client
import json
import os
from pathlib import Path
import re
import shutil
import socket
import sqlite3
import ssl
import subprocess
import sys
import tempfile
import time
from types import SimpleNamespace
import unittest

from test_layout import (CONF, DATA, DB, DEPLOY, EDGE, EDGE_RUN, KEY, KEYS, LAYOUT, LINKED_SERVER, NATIVE,
                         RECORD, RUN, TLS)

TARGET = "subathon.target"
APP = "subathon-server.service"
PROXY = "subathon-edge.service"
NS = "/run/subathon.netns"
HOST = "timer.example"
BACKEND = ("127.0.0.1", 18080)
HTTPS = ("127.0.0.1", 443)
NEGOTIATE = {"supported_versions": ["api.v1"], "required_capabilities": []}
CAPABILITIES = ["api.milestone-progress.v1", "api.timer-lifecycle.v1", "api.owner-setup.v1", "api.login.v1", "api.setup-status.v1", "api.setup-trial.v1", "api.provider-status.v1", "api.overlay-links.v1", "api.twitch-setup.v1", "api.streamelements-setup.v1", "api.contribution-review.v1", "api.setup-time.v1", "api.setup-rules.v1", "api.milestone-details.v1", "api.setup-milestones.v1", "api.backup-status.v1", "api.backup-settings.v1", "api.backup-now.v1", "api.timer-adjustment.v1", "api.credited-support.v1", "api.timer-debt.v1", "api.support-refund.v1", "api.rates.v1", "api.review-previews.v1", "api.live-rules.v1", "api.setup-trial-kinds.v1", "api.own-sessions.v1"]


def deployment():
    # Synthetic identities from assembly_fixture.hpp:98–107. Only the two hashes
    # come from this CI build. Bind the example unit's installation and fixed port.
    return f"""version=1
installation_ref={b'example'.hex()}
installation=101
authority=timer.example
upstream=127.0.0.1:18080
peer=127.0.0.1
foundation=202
native_abi=303
native_artifact=404
artifact_sha256={os.environ['ARTIFACT_SHA256']}
profile=505
profile_sha256={os.environ['PROFILE_SHA256']}
edge_artifact=606
edge_config=707
forwarding_grammar=808
logging=909
isolation=1001
normalization=1102
configuration=synthetic-launch
""".encode()


def command(*args):
    return subprocess.check_output(args, timeout=60).strip()


def namespace_diagnostics():
    # Preserve the original umount error even if a diagnostic tool is unavailable.
    print("findmnt", NS, file=sys.stderr)
    with contextlib.suppress(OSError, subprocess.SubprocessError):
        subprocess.run(["findmnt", NS], timeout=5)
    print("fuser -vm", NS, file=sys.stderr)
    with contextlib.suppress(OSError, subprocess.SubprocessError):
        # fuser writes PIDs to stdout and verbose user/access details to stderr.
        holders = subprocess.run(["fuser", "-vm", NS], stdout=subprocess.PIPE,
                                 stderr=subprocess.DEVNULL, timeout=5)
        for pid in holders.stdout.split():
            if pid.isdigit():
                name = ""
                with contextlib.suppress(OSError):
                    name = Path("/proc", pid.decode(), "comm").read_text(errors="replace").strip()
                print(pid.decode(), repr(name), file=sys.stderr)


def unmount(destination):
    deadline = time.monotonic() + 10
    while True:
        try:
            subprocess.run(["umount", destination], check=True, capture_output=True,
                           timeout=deadline - time.monotonic())
            return
        except (OSError, subprocess.SubprocessError) as error:
            if (isinstance(error, subprocess.CalledProcessError) and error.returncode == 32
                    and time.monotonic() + 0.25 < deadline):
                time.sleep(0.25)
                continue
            namespace_diagnostics()
            raise


def prop(unit, name):
    return command("systemctl", "show", "--value", "-p", name, unit).decode()


def provision(path, data, metadata):
    owner, group, mode = metadata
    path = Path(path)
    if data is None:
        path.mkdir(exist_ok=True)
    else:
        path.write_bytes(data)
    shutil.chown(path, *("root" if role == "root" else "subathon-" + role
                         for role in (owner, group)))
    path.chmod(int(mode, 8))


class Assembled(unittest.TestCase):
    def mount(self, destination, *args):
        command("mount", *args, destination)
        self.addCleanup(unmount, destination)

    def setUp(self):
        self.assertEqual(os.environ.get("GITHUB_ACTIONS"), "true")
        self.assertEqual(os.environ.get("RUNNER_ENVIRONMENT"), "github-hosted")
        self.assertEqual(os.environ.get("GITHUB_JOB"), "deployment-assembled")
        self.assertEqual(os.geteuid(), 0)
        os.umask(0o077)
        self.outside = os.open("/proc/self/ns/net", os.O_RDONLY)
        self.addCleanup(os.close, self.outside)
        os.unshare(os.CLONE_NEWNET)
        command("ip", "link", "set", "lo", "up")
        with open("/proc/self/mountinfo", "rb") as mounts:
            self.assertFalse(any(line.split()[4] == os.fsencode(NS) for line in mounts),
                             "left mounted by an earlier row")
        Path(NS).touch()
        self.mount(NS, "--bind", "/proc/self/ns/net")
        self.mount("/etc/subathon", "-t", "tmpfs", "tmpfs")
        self.mount(DATA, "-t", "tmpfs", "tmpfs")
        Path(KEYS).mkdir()
        self.mount(KEYS, "-t", "tmpfs", "tmpfs")
        self.key = b"SKP1" + os.urandom(48)
        self.secrets = [self.key[20:], self.key[20:].hex().encode(), b"PRIVATE KEY"]
        self.diagnostics = bytearray()
        files = {CONF: (DEPLOY / "server.example.json").read_bytes(), DB: b"", KEY: self.key,
                 EDGE + "/edge.json": (NATIVE / "edge.example.json").read_bytes(),
                 RECORD: deployment()}
        # Supply the record even on the tests commit, where the unit ignores it.
        layout = LAYOUT | {str(Path(RECORD).parent): ["server", "server", "0700"],
                           RECORD: ["server", "server", "0400"]}
        for path, metadata in layout.items():
            if path.startswith(("/run/", "/opt/", TLS + "/")):
                continue
            provision(path, files.get(path), metadata)
        command("mount", "-o", "remount,ro", KEYS)
        self.certificate()
        self.addCleanup(command, "systemctl", "stop", TARGET)

    def certificate(self):
        sys.path.insert(0, str(DEPLOY.parent / "tests" / "deployment_007"))
        from edge_harness import Edge

        with tempfile.TemporaryDirectory(dir="/run") as directory:
            work = Path(directory)
            Edge._pki(SimpleNamespace(work=work))
            self.context = ssl.create_default_context(cafile=str(work / "ca.crt.pem"))
            self.context.verify_flags &= ~ssl.VERIFY_X509_STRICT  # N09 test CA
            self.context.set_alpn_protocols(["http/1.1"])
            for source, name in (("leaf.crt.pem", "fullchain.pem"), ("leaf.key.pem", "privkey.pem")):
                path = TLS + "/" + name
                provision(path, (work / source).read_bytes(), LAYOUT[path])
            self.leaf = ssl.PEM_cert_to_DER_cert((work / "leaf.crt.pem").read_text())

    def request(self, route, body=None, **headers):
        data = None
        if body is not None:
            data = json.dumps(body).encode()
            headers["Content-Type"] = "application/json"
        with socket.create_connection(HTTPS, timeout=20) as raw:
            with self.context.wrap_socket(raw, server_hostname=HOST) as peer:
                self.assertTrue(peer.getpeercert(binary_form=True) == self.leaf, "wrong TLS leaf")
                client = http.client.HTTPConnection(HOST)
                client.sock = peer
                client.request("GET" if data is None else "POST", "/api/v1/" + route, data, headers)
                with client.getresponse() as response:
                    self.diagnostics.extend(response.headers.as_bytes())
                    payload = response.read()
                    if response.status != 200:
                        self.diagnostics.extend(payload)
                    return response.status, payload

    def start(self):
        command("systemctl", "start", TARGET)
        # Type=exec precedes migrations and clock entry. Wait for the current
        # invocation's post-entry line.
        invocation = prop(APP, "InvocationID")
        self.assertTrue(invocation)
        deadline = time.monotonic() + 60
        while time.monotonic() < deadline:
            log = command("journalctl", "-b", "-o", "cat", "_SYSTEMD_INVOCATION_ID=" + invocation)
            if b"server.ready" in log:
                break
            self.assertEqual(prop(APP, "ActiveState"), "active", "server exited during startup")
            time.sleep(0.2)
        else:
            self.fail("server did not reach clock entry")
        self.assertEqual(prop(PROXY, "MainPID"), Path(EDGE_RUN, "caddy.pid").read_text().strip())
        self.assertTrue(b"listening 127.0.0.1:" in log, "server listener not reported")
        status, payload = self.request("negotiate", NEGOTIATE, Origin="https://" + HOST)
        self.assertEqual(status, 200, "no linked server behind the admitted edge")
        self.assertTrue(b"listening 127.0.0.1:18080" in log.splitlines(), "wrong HTTP endpoint")
        self.assertTrue(json.loads(payload) == {"selected_version": "api.v1",
                                               "capabilities": CAPABILITIES},
                        "wrong negotiated version or capabilities")
        return invocation

    def test_F01(self):
        self.start()
        pid = prop(APP, "MainPID")
        self.assertEqual(Path("/sys/fs/cgroup/system.slice", APP, "cgroup.procs").read_text().split(),
                         [pid])
        process = Path("/proc", pid)
        self.assertTrue((process / "exe").samefile(LINKED_SERVER[0]))
        self.assertTrue((process / "ns/net").samefile(NS))
        self.assertTrue((process / "cmdline").read_bytes().split(b"\0")[:-1] ==
                        [arg.encode() for arg in LINKED_SERVER], "unexpected service arguments")
        listeners = [line.split()[1] for table in ("tcp", "tcp6")
                     for line in (process / "net" / table).read_text().splitlines()[1:]
                     if line.split()[3] == "0A" and line.split()[1].endswith(":46A0")]
        self.assertEqual(listeners, ["0100007F:46A0"])  # 127.0.0.1:18080 only
        status, _ = self.request("negotiate", NEGOTIATE, Origin="http://" + HOST)
        self.assertEqual(status, 403)

    def isolated(self):
        # Run outside as an unrelated uid. Even with a handle it cannot enter
        # the service namespace to connect or take the port while the app is down.
        os.setns(self.outside, os.CLONE_NEWNET)
        try:
            subprocess.run([sys.executable, "-B", "-c", """
import errno, os, socket, sys
try:
    os.setns(int(sys.argv[1]), os.CLONE_NEWNET)
except PermissionError:
    pass
else:
    raise SystemExit("untrusted identity entered private network")
with socket.socket() as probe:
    probe.settimeout(2)
    if probe.connect_ex(("127.0.0.1", 18080)) != errno.ECONNREFUSED:
        raise SystemExit("untrusted identity can reach backend")
""", str(self.inside)], user="nobody", group="nogroup", extra_groups=[],
                           pass_fds=(self.inside,), check=True, timeout=5)
        finally:
            os.setns(self.inside, os.CLONE_NEWNET)

    def closed(self):
        self.assertIn(prop(TARGET, "ActiveState"), ("inactive", "failed"))
        self.assertEqual(prop(APP, "MainPID"), "0")
        self.assertEqual(prop(PROXY, "MainPID"), "0")
        for endpoint in (HTTPS, BACKEND):
            with socket.socket() as probe:
                probe.settimeout(2)
                self.assertEqual(probe.connect_ex(endpoint), errno.ECONNREFUSED)
        self.assertFalse(Path(RUN).exists() or Path(EDGE_RUN).exists())

    def test_F02(self):
        self.start()
        self.inside = os.open(NS, os.O_RDONLY)
        self.addCleanup(os.close, self.inside)
        self.isolated()
        command("systemctl", "stop", PROXY)
        self.closed()
        self.isolated()
        before = Path(DB).read_bytes()
        # A new gate must reject the mismatched resource declaration.
        settings = Path(EDGE, "edge.json")
        settings.write_text(json.dumps(json.loads(settings.read_text()) | {"nofile": 255}))
        result = subprocess.run(["systemctl", "start", TARGET], timeout=60)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(prop(PROXY, "Result"), "exit-code")
        self.assertTrue(b"edge startup refused" in command("journalctl", "-b", "-u", PROXY, "-o", "cat"),
                        "restart failed outside edge admission")
        self.closed()
        self.assertTrue(Path(DB).read_bytes() == before, "store changed without admission")

    def test_F03(self):
        asset = Path(DATA, "assets", "example")
        provision(asset, b"synthetic asset", ["server", "server", "0600"])
        initial = self.start()
        issued = subprocess.run([LINKED_SERVER[0], "issue-setup-code", "--runtime-directory", RUN],
                                cwd=RUN, user="subathon-server", group="subathon-server",
                                extra_groups=[], env={"LD_LIBRARY_PATH": "/opt/subathon/lib:/opt/subathon/qt"},
                                capture_output=True, timeout=40, check=True)
        self.diagnostics.extend(issued.stderr)
        match = re.match(rb"setup code: ([0-9A-HJKMNP-TV-Z]{26})\n", issued.stdout)
        self.assertIsNotNone(match, "missing setup code")
        self.secrets.extend([match[1], b"p" * 12])
        credentials = {"username": "u" * 8, "password": "p" * 12}
        status, payload = self.request("owner-setup", credentials | {"setup_code": match[1].decode()})
        self.assertEqual(status, 200)
        codes = json.loads(payload)["recovery_codes"]
        self.assertEqual(len(codes), 8)
        self.secrets.extend(code.encode() for code in codes)
        state = self.read_timer(credentials)
        self.assertTrue(state["lifecycle"] == "ready", "fresh timer must be ready")
        self.stop()
        installation = self.installation()
        self.assertTrue(installation[0] == b"example", "wrong installation")
        before = [p.read_bytes() for p in (Path(CONF), Path(RECORD), Path(KEY), asset)]
        leaf = self.leaf
        Path(TLS).rename(TLS + ".previous")
        provision(TLS, None, LAYOUT[TLS])
        self.certificate()
        self.assertTrue(self.leaf != leaf, "replacement must use a new TLS leaf")
        self.assertNotEqual(self.start(), initial)
        self.assertTrue(self.read_timer(credentials) == state, "timer state changed on restart")
        self.stop()
        self.assertTrue(self.installation() == installation, "installation changed")
        self.assertTrue([p.read_bytes() for p in (Path(CONF), Path(RECORD), Path(KEY), asset)] == before,
                        "persistent input changed")
        logs = command("journalctl", "-b", "-u", APP, "-u", PROXY, "-o", "cat")
        self.assertFalse(any(s in logs or s in self.diagnostics for s in self.secrets),
                         "secret in diagnostics")

    def test_F05(self):
        from test_handoff import filled, release

        installed = Path("/etc/systemd/system/subathon-server.service.d/runtime.conf")
        self.assertEqual((NATIVE / "runtime.conf").read_bytes(), installed.read_bytes())
        record = filled(release(self), "example", HOST)
        provision(RECORD, record.encode("ascii"), LAYOUT[RECORD])
        self.start()  # Includes negotiation through the edge and the full capability list.
        self.stop()

    def read_timer(self, credentials):
        status, payload = self.request("login", credentials)
        self.assertEqual(status, 200)
        token = json.loads(payload)["session_token"]
        self.secrets.append(token.encode())
        # The first owner grant is queued before the login reply (host.hpp:15–18).
        deadline = time.monotonic() + 5
        while True:
            status, payload = self.request("timer", Authorization="Bearer " + token)
            if status != 403 or time.monotonic() >= deadline:
                break
            time.sleep(0.1)
        self.assertEqual(status, 200)
        return json.loads(payload)

    # The access reader outlives the writer, so a clean stop can leave committed rows
    # in the WAL. Read a private copy of the whole stopped store.
    def installation(self):
        try:
            with tempfile.TemporaryDirectory(dir=DATA) as scratch:
                for suffix in ("", "-wal", "-shm"):
                    path = Path(DB + suffix)
                    if not suffix or path.exists():
                        shutil.copyfile(path, Path(scratch, path.name))
                uri = Path(scratch, Path(DB).name).as_uri() + "?mode=ro"
                with contextlib.closing(sqlite3.connect(uri, uri=True)) as db:
                    row = db.execute("SELECT installation_ref, session_epoch_ref, revision_ref "
                                     "FROM subathon_account_installation").fetchone()
        except (OSError, sqlite3.Error) as error:
            self.fail(f"Could not copy or query the stopped store: {error}")
        self.assertIsNotNone(row, "missing installation in stopped store copy")
        return row

    def stop(self):
        command("systemctl", "stop", TARGET)
        # The target's stop job can finish before either service stops.
        deadline = time.monotonic() + 30
        while True:
            states = {unit: prop(unit, "ActiveState") for unit in (APP, PROXY)}
            if all(state in ("inactive", "failed") for state in states.values()):
                break
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                self.fail(f"Timed out after 30 s waiting for services to stop. Last ActiveState: {states}")
            time.sleep(min(0.1, remaining))
        self.closed()
        self.assertEqual(prop(APP, "Result"), "success")
        self.assertEqual(prop(APP, "ExecMainStatus"), "0")
