# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENT-001 N01–N06 and F04. Unit tokens and a disposable installation."""
import contextlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

DEPLOY = Path(__file__).resolve().parents[2] / "deploy"
NATIVE = DEPLOY / "native"
sys.path.insert(0, str(NATIVE))
import edge_start
import preflight

DATA = "/var/lib/subathon"
DB = DATA + "/state/store.sqlite"
CONF = "/etc/subathon/server/server.json"
RECORD = "/etc/subathon/server/deployment/record"
KEYS = "/etc/subathon/keys"
KEY = KEYS + "/credential.key"
EDGE = "/etc/subathon/edge"
TLS = EDGE + "/tls"
RUN = "/run/subathon-server"
EDGE_RUN = "/run/subathon-edge"
SERVER = ["/opt/subathon/bin/subathon-server", "--configuration", CONF, "--database", DB,
          "--installation", "example", "--runtime-directory", RUN, "--credential-key", KEY]
LINKED_SERVER = SERVER + ["--deployment", RECORD]
LIMITS = {"nofile": 4096, "memory_max": 1073741824, "threads_max": 128}
SETTINGS = {"authority": "timer.example", "bind": "127.0.0.1", "port": 443,
            "upstream": "127.0.0.1:18080", **LIMITS}
IDS = {"root": 0, "server": 510, "edge": 511}
# Plan §3, with symbolic private groups. Each value is owner, group and octal mode.
LAYOUT = {
    "/opt/subathon": ["root", "root", "0755"],
    "/etc/subathon": ["root", "root", "0755"],
    "/etc/subathon/server": ["root", "server", "0750"],
    CONF: ["root", "server", "0640"],
    str(Path(RECORD).parent): ["server", "server", "0700"],
    RECORD: ["server", "server", "0400"],
    KEYS: ["root", "server", "0750"],
    KEY: ["server", "server", "0400"],
    DATA: ["root", "server", "0750"],
    DATA + "/state": ["server", "server", "0700"],
    DB: ["server", "server", "0600"],
    DATA + "/assets": ["server", "server", "0700"],
    RUN: ["server", "server", "0700"],
    EDGE: ["root", "edge", "0750"],
    EDGE + "/edge.json": ["root", "edge", "0640"],
    TLS: ["root", "edge", "0750"],
    TLS + "/fullchain.pem": ["root", "edge", "0440"],
    TLS + "/privkey.pem": ["root", "edge", "0440"],
    EDGE_RUN: ["edge", "edge", "0700"],
}


def unit(name):
    """Read the literal, single-line unit subset, retaining repeated directives."""
    values = {}
    section = None
    for line in (NATIVE / ("subathon" + name)).read_text().splitlines():
        line = line.strip()
        if not line or line.startswith(("#", ";")):
            continue
        if line.startswith("["):
            section = line
        else:
            key, value = line.split("=", 1)
            values.setdefault((section, key.strip()), []).append(value.split())
    return lambda key, section="[Service]": values.get((section, key), [])


class Site:
    """Use real lstat and modes. Project only account IDs, mounts and service access."""
    def __init__(self, root, *, record="configuration=synthetic-launch\n"):
        self.root = root
        self.owners = {}
        self.mounts = {DATA, KEYS}
        self.read_only = set()
        files = {DB: "", CONF: (DEPLOY / "server.example.json").read_text(),
                 RECORD: record,  # Only the placeholder and metadata are checked before exec.
                 KEY: "synthetic metadata marker".ljust(52, "."),
                 EDGE + "/edge.json": json.dumps(SETTINGS),
                 TLS + "/fullchain.pem": "chain", TLS + "/privkey.pem": "test only"}
        for path, (owner, group, mode) in LAYOUT.items():
            dest = self.path(path)
            dest.parent.mkdir(parents=True, exist_ok=True)
            if path in files:
                dest.write_text(files[path])
            else:
                dest.mkdir()
            dest.chmod(int(mode, 8))
            self.owners[path] = IDS[owner], IDS[group]

    def path(self, path):
        return self.root / Path(path).relative_to("/")

    def lstat(self, path):
        info = list(self.path(path).lstat())
        info[4:6] = self.owners.get(str(path), (0, 0))
        return os.stat_result(info)

    def writable(self, role, path):
        if str(path) == str(Path(RECORD).parent):  # ProtectSystem=strict covers /etc.
            return False
        s = self.lstat(path)
        bit = 0o200 if s.st_uid == IDS[role] else 0o020 if s.st_gid == IDS[role] else 0o002
        return str(path) not in self.read_only and bool(s.st_mode & bit)

    def check(self, role):
        return preflight.check(role, uid=IDS[role], gid=IDS[role], lstat=self.lstat,
                               mounted=lambda p: str(p) in self.mounts,
                               open_record=lambda p, flags: os.open(self.path(p), flags),
                               writable=lambda p: self.writable(role, p))

    def snapshot(self):
        return {p.relative_to(self.root): (s.st_ino, s.st_mode, s.st_size, s.st_ctime_ns)
                for p in self.root.rglob("*") for s in [p.lstat()]}


class Layout(unittest.TestCase):
    def test_N01(self):
        target, server, edge = map(unit, (".target", "-server.service", "-edge.service"))
        pair = ["subathon-edge.service", "subathon-server.service"]
        self.assertEqual(target("BindsTo", "[Unit]"), [pair])
        for role, service, writes, denied in (
            ("server", server, [DATA + "/state", DATA + "/assets", RUN], [EDGE, "-" + EDGE_RUN]),
            ("edge", edge, [EDGE_RUN], ["/etc/subathon/server", KEYS, DATA, "-" + RUN]),
        ):
            self.assertEqual(service("PartOf", "[Unit]"), [["subathon.target"]])
            account = "subathon-" + role
            for key, value in {"User": account, "Group": account, "Restart": "no",
                               "RuntimeDirectory": account, "RuntimeDirectoryMode": "0700",
                               "UMask": "0077", "LimitCORE": "0", "ProtectSystem": "strict"}.items():
                self.assertEqual(service(key), [[value]], key)
            self.assertEqual(service("ReadWritePaths"), [writes])
            self.assertEqual(service("InaccessiblePaths"), [denied])
            self.assertEqual(service("ExecStartPre"),
                             [["/usr/bin/python3", "-B", "/opt/subathon/native/preflight.py", role]])
            for key in ("Environment", "EnvironmentFile", "SupplementaryGroups"):
                self.assertEqual(service(key), [])
        for key in ("BindsTo", "After"):
            self.assertEqual(server(key, "[Unit]"), [["subathon-edge.service"]])
        self.assertEqual(server("RequiresMountsFor", "[Unit]"), [[DATA, KEYS]])
        self.assertCountEqual(server("AssertPathIsMountPoint", "[Unit]"), [[DATA], [KEYS]])
        self.assertEqual(server("Type"), [["exec"]])
        self.assertEqual(server("AmbientCapabilities"), [])
        self.assertEqual(edge("Type"), [["forking"]])
        self.assertEqual(edge("PIDFile"), [[EDGE_RUN + "/caddy.pid"]])
        self.assertEqual(edge("ExecStart"), [["/usr/bin/python3", "-B",
                                              "/opt/subathon/native/edge_start.py"]])
        for key, value in {"MemoryMax": "1073741824", "TasksMax": "128", "CPUQuota": "100%",
                           "LimitNOFILE": "4096", "AmbientCapabilities": "CAP_NET_BIND_SERVICE",
                           "CapabilityBoundingSet": "CAP_NET_BIND_SERVICE"}.items():
            self.assertEqual(edge(key), [[value]], key)

    def test_N02(self):
        recorder = "import json, sys; print(json.dumps(sys.argv[1:]))"
        with tempfile.TemporaryDirectory() as root:
            Site(Path(root))
            for _ in range(2):
                commands = unit("-server.service")("ExecStart")
                self.assertEqual(len(commands), 1, "one direct server command")
                recorded = subprocess.check_output([sys.executable, "-B", "-c", recorder, *commands[0]],
                                                   cwd=root, env={}, timeout=5)
                self.assertEqual(json.loads(recorded), LINKED_SERVER)

    def test_N03(self):
        with tempfile.TemporaryDirectory() as root:
            site = Site(Path(root))
            before = site.snapshot()
            for role, allowed in (("server", {DATA + "/state", DATA + "/assets", DB, RUN}),
                                  ("edge", {EDGE_RUN})):
                self.assertIs(site.check(role), True, role)
                self.assertEqual({p for p in LAYOUT if site.writable(role, p)}, allowed)
            self.assertEqual(site.snapshot(), before)
            for path, role in ((RUN, "server"), (DATA + "/assets", "server"), (EDGE_RUN, "edge")):
                site.read_only = {path}
                self.assertIs(site.check(role), False, path)
            self.assertEqual(json.loads((NATIVE / "layout.json").read_text()), LAYOUT)
            incomplete = Site(Path(root) / "incomplete", record="configuration=<required>\n")
            self.assertIs(incomplete.check("server"), False)

    def test_N04(self):
        for defect in ("data mount", "key mount", "missing tree", "missing DB", "read-only state"):
            with self.subTest(defect=defect), tempfile.TemporaryDirectory() as root:
                site = Site(Path(root))
                if defect in ("data mount", "key mount"):
                    site.mounts.remove(DATA if defect == "data mount" else KEYS)
                elif defect == "read-only state":
                    site.read_only.add(DATA + "/state")
                else:
                    site.path(DATA if defect == "missing tree" else DB).rename(Path(root) / "offline")
                before = site.snapshot()
                # Simulate systemd's ExecStartPre boundary. The stub records any exec.
                launches = []
                accepted = site.check("server")
                if accepted:
                    launches.append(LINKED_SERVER)
                self.assertIs(accepted, False, defect)
                self.assertEqual(launches, [])
                self.assertEqual(site.snapshot(), before)

    def test_N05(self):
        for defect in ("protected", "absent", "symlink", "foreign", "group-readable"):
            with self.subTest(defect=defect), tempfile.TemporaryDirectory() as root:
                site = Site(Path(root))
                key = site.path(KEY)
                if defect in ("absent", "symlink"):
                    saved = key.rename(key.with_suffix(".saved"))
                    if defect == "symlink":
                        key.symlink_to(saved)
                elif defect == "foreign":
                    site.owners[KEY] = IDS["edge"], IDS["server"]
                elif defect == "group-readable":
                    key.chmod(0o640)
                before = site.snapshot()
                output = io.StringIO()
                with contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
                    accepted = site.check("server")
                self.assertNotIn("synthetic metadata marker", output.getvalue())
                self.assertEqual(site.snapshot(), before)
                self.assertIs(accepted, defect == "protected", defect)

    def test_N06(self):
        sample = json.loads((DEPLOY / "server.example.json").read_text())
        self.assertEqual(set(sample), {"format", "revision", "currency", "timer", "providers",
                                       "milestones", "rules"})
        self.assertEqual((sample["format"], sample["revision"]), ("subathon-server-file", 2))
        self.assertEqual(sample["providers"],
                         {"streamelements": {"settlement_policy": "accept_provider_settlement"}})
        self.assertEqual(json.loads((NATIVE / "edge.example.json").read_text()), SETTINGS)
        self.assertEqual(unit("-server.service")("ExecStart"), [LINKED_SERVER])
        self.assertIs(edge_start.valid(SETTINGS, limits=LIMITS, isolated=True), True)
        for change in ({"authority": "timer.example:444"}, {"upstream": "203.0.113.1:18080"},
                       {"nofile": 255}, {"threads_max": 129}, {"extra": "unexpected"}):
            self.assertIs(edge_start.valid(SETTINGS | change, limits=LIMITS, isolated=True), False)
        for cap in LIMITS:
            missing = {k: v for k, v in LIMITS.items() if k != cap}
            self.assertIs(edge_start.valid(SETTINGS, limits=missing, isolated=True), False)
            self.assertIs(edge_start.valid(SETTINGS | {cap: None}, limits=LIMITS, isolated=True), False)
        self.assertIs(edge_start.valid(SETTINGS, limits=LIMITS, isolated=False), False)

    def test_F04(self):
        server = unit("-server.service")
        command, = server("ExecStart")
        self.assertIn("--deployment", command, "ExecStart must link the server to the edge")
        self.assertEqual(command, LINKED_SERVER)
        self.assertEqual(server("User"), [["subathon-server"]])
        layout = json.loads((NATIVE / "layout.json").read_text())
        self.assertEqual(layout[RECORD], ["server", "server", "0400"])
        self.assertEqual(layout[str(Path(RECORD).parent)], ["server", "server", "0700"])

        edge = json.loads((NATIVE / "edge.example.json").read_text())
        self.assertEqual(edge, SETTINGS)
        raw = (NATIVE / "deployment.example").read_bytes()
        self.assertTrue(raw.endswith(b"\n"))
        fields = [line.split("=", 1) for line in raw.decode("ascii")[:-1].split("\n")]
        self.assertEqual([key for key, _ in fields], [
            "version", "installation_ref", "installation", "authority", "upstream", "peer",
            "foundation", "native_abi", "native_artifact", "artifact_sha256", "profile",
            "profile_sha256", "edge_artifact", "edge_config", "forwarding_grammar", "logging",
            "isolation", "normalization", "configuration"])
        record = dict(fields)
        self.assertEqual(record["version"], "1")
        self.assertEqual(record["installation_ref"], command[command.index("--installation") + 1].encode().hex())
        self.assertEqual(record["authority"], edge["authority"])
        self.assertEqual(record["upstream"], edge["upstream"])
        self.assertEqual(record["upstream"].split(":")[0], edge["bind"])
        self.assertEqual(record["peer"], edge["bind"])
        for name in ("installation", "foundation", "native_abi", "native_artifact", "profile",
                     "edge_artifact", "edge_config", "forwarding_grammar", "logging", "isolation",
                     "normalization", "configuration", "artifact_sha256", "profile_sha256"):
            self.assertEqual(record[name], "<required>", name)
        # deployment.cpp:25,185–187 would accept a plain word as a configuration label.
        self.assertRegex(record["configuration"], r"[^A-Za-z0-9._-]")
