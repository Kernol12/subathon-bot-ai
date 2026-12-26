# SPDX-License-Identifier: GPL-3.0-or-later
"""The practice copy (#1840) offline: connections are in memory, facts about the computer are given."""
from contextlib import redirect_stdout
from datetime import datetime, timezone
from functools import partialmethod
import hashlib
from io import BytesIO, StringIO
import json
import os
from pathlib import Path
import re
import shutil
import sys
import tempfile
import threading
import unittest
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/practice"))
import inside
import prepare
import services

KINDS = ("channel.subscribe", "channel.subscription.gift", "channel.subscription.message", "channel.cheer")
NOW, ZEROS = "2026-01-02T03:04:05.678Z", "0" * 8
CLIENT, USER, ELEMENTS = f"TEST-client-{ZEROS}", f"TEST-user-access-{ZEROS}", f"TEST-se-access-{ZEROS}"
UPGRADE = {"Upgrade": "websocket", "Connection": "Upgrade", "Sec-WebSocket-Version": "13",
           "Sec-WebSocket-Key": "dGhlIHNhbXBsZSBub25jZQ=="}  # the sample of RFC 6455


def exact(value):
    """JSON text, so that 5, 5.0, true and "5" all differ."""
    return json.dumps(value, sort_keys=True)


class Wire:
    """A client's connection: data is still to be read, sent is what the service wrote."""

    def __init__(self, host, method, path, headers, body=b""):
        lines = [f"{name}: {value}\r\n" for name, value in {"Host": host, "Content-Length": len(body), **headers}.items()]
        self.data, self.sent = f"{method} {path} HTTP/1.1\r\n{''.join(lines)}\r\n".encode() + body, []
        self.settimeout, self.close, self.shutdown, self.broken = Mock(), Mock(), Mock(), False

    def pending(self):
        return len(self.data)

    def recv(self, size):
        data, self.data = self.data[:size], self.data[size:]
        return data

    def sendall(self, data):
        self.sent.append(data) if not self.broken else os.write(-1, b"")

    def messages(self):
        """The unmasked text frames after the answer to the upgrade."""
        return [json.loads(raw[4 if raw[1] == 126 else 2:]) for raw in self.sent[1:] if raw[0] == 0x81]


class Practice(unittest.TestCase):
    def setUp(self):
        self.now, self.peers = 0.0, {}
        self.restart(7)

    def restart(self, generation):
        self.world = services.Services(generation, lambda: self.now,
                                       lambda: datetime(2026, 1, 2, 3, 4, 5, 678000, timezone.utc))

    def ask(self, host, *request):
        """One HTTP request through the entry of a real connection."""
        wire = Wire(host, *request)
        self.world.slots.acquire()
        self.world.serve(host, wire, Mock(wrap_socket=lambda raw, server_side: raw))
        head, body = b"".join(wire.sent).split(b"\r\n\r\n", 1)
        return int(head.split()[1]), json.loads(body)

    def open(self, service, host, path, begin):
        wire = Wire(host, "GET", path, UPGRADE)
        self.peers[service] = services.Peer(wire, host)
        begin(self.peers[service])
        return wire

    def create(self, session, kind):
        body = {"type": kind, "version": "1", "condition": {"broadcaster_user_id": "TEST-channel-id"},
                "transport": {"method": "websocket", "session_id": session}}
        return self.ask("api.twitch.tv", "POST", "/helix/eventsub/subscriptions", {
            "Content-Type": "application/json", "Client-Id": CLIENT, "Authorization": "Bearer " + USER}, exact(body).encode())

    def twitch(self, creates=4):
        wire = self.open("twitch", "eventsub.wss.twitch.tv", "/ws", self.world.open_twitch)
        session = wire.messages()[0]["payload"]["session"]
        self.assertEqual((wire.messages()[0]["metadata"]["message_type"], session["keepalive_timeout_seconds"]),
                         ("session_welcome", 10))
        self.session, self.created = session["id"], [self.create(session["id"], kind) for kind in KINDS[:creates]]
        return wire

    def astro(self, access=ELEMENTS):
        wire = self.open("se", "astro.streamelements.com", "/", self.world.open_astro)
        self.subscribe(access)
        return wire

    def subscribe(self, access):
        text = exact({"type": "subscribe", "nonce": "1", "data": {
            "topic": "channel.tips", "token": access, "token_type": "jwt"}}).encode()
        masked = bytes(byte ^ (at % 4 + 1) for at, byte in enumerate(text))
        self.peers["se"].sock.data = b"\x81\xfe" + len(text).to_bytes(2, "big") + b"\1\2\3\4" + masked
        self.world.subscribe(self.peers["se"], self.peers["se"].read_text())

    def type(self, line):
        """One line of the owner's terminal up to the services: what was passed on and what was said."""
        sink = BytesIO()
        with redirect_stdout(StringIO()) as said:
            prepare.launcher.forward(BytesIO(line), sink, threading.Lock(), threading.Event())
            for word in sink.getvalue().splitlines():
                inside.dispatch(word.decode(), self.world)
        return sink.getvalue(), said.getvalue()

    def says(self, line, text):
        self.assertIn(text, self.type(line)[1])

    def send(self, line, target, *names):
        """The one new message of a command, with its fresh IDs checked and taken out."""
        wires = self.twitch(), self.astro()
        before = [len(wire.sent) for wire in wires]
        self.says(line, "sent to the server")
        self.assertEqual([len(wire.sent) - count for wire, count in zip(wires, before)], [1 - target, target])
        message = wires[target].messages()[-1]
        for part, name, kind in names:
            self.assertRegex((message[part] if part else message).pop(name), rf"\ATEST-{kind}-7-[0-9]+\Z")
        return message

    def support(self, line, kind, members):
        message = self.send(line, 0, ("metadata", "message_id", "message"))
        identity = self.created[KINDS.index(kind)][1]["data"][0]["id"]
        self.assertRegex(identity, r"\ATEST-subscription-7-[0-9]+\Z")
        self.assertEqual(exact(message), exact({
            "metadata": {"message_type": "notification", "message_timestamp": NOW, "subscription_type": kind,
                         "subscription_version": "1"},
            "payload": {"subscription": {
                "id": identity, "status": "enabled", "type": kind, "version": "1", "cost": 0, "created_at": NOW,
                "condition": {"broadcaster_user_id": "TEST-channel-id"},
                "transport": {"method": "websocket", "session_id": self.session}}, "event": members | {
                    "broadcaster_user_id": "TEST-channel-id", "broadcaster_user_login": "TEST-channel",
                    "broadcaster_user_name": "TEST-channel", "user_id": "TEST-viewer-id",
                    "user_login": "TEST-viewer", "user_name": "TEST-viewer"}}}))

    test_t1_sub = partialmethod(support, b"sub\n", KINDS[0], {"tier": "1000", "is_gift": False})
    test_t2_gift = partialmethod(support, b"gift\n", KINDS[1], {"tier": "1000", "total": 5, "is_anonymous": False})
    test_t3_resub = partialmethod(support, b"resub\n", KINDS[2], {
        "tier": "1000", "cumulative_months": 6, "streak_months": 3, "duration_months": 1})
    test_t4_cheer = partialmethod(support, b"cheer\n", KINDS[3], {"bits": 100, "is_anonymous": False})

    def test_s1_tip(self):
        message = self.send(b"tip\n", 1, ("", "id", "frame"), ("data", "_id", "tip"), ("data", "transactionId", "payment"))
        self.assertEqual(exact(message), exact({
            "ts": NOW, "type": "message", "topic": "channel.tips", "room": "TEST-room", "data": {
                "channel": "TEST-room", "provider": "TEST-provider", "status": "success", "approved": "allowed",
                "createdAt": NOW, "donation": {"amount": 5, "currency": "EUR", "message": "TEST tip",
                                               "user": {"username": "TEST-viewer"}}}}))

    def test_a1_console_setup_and_restart(self):
        proof, back = f"TEST-client-proof-{ZEROS}", "https%3A%2F%2Ftest.example%2Fcallback"
        user = {"client_id": CLIENT, "login": "TEST-channel", "user_id": "TEST-channel-id", "expires_in": 14400,
                "scopes": ["bits:read", "channel:read:subscriptions"]}
        application = {"client_id": CLIENT, "login": None, "user_id": None, "expires_in": 14400, "scopes": []}
        calls, link = [], ["absent\ncallback: configured\nbroadcaster: absent\n"]

        def token(form):
            return self.ask("id.twitch.tv", "POST", "/oauth2/token", {"Content-Type": "application/x-www-form-urlencoded"},
                            f"client_id={CLIENT}&client_secret={proof}&grant_type={form}".encode())

        def validate(access, expected):
            answer = self.ask("id.twitch.tv", "GET", "/oauth2/validate", {"Authorization": "OAuth " + access})
            self.assertEqual(exact(answer), exact((200, expected)))

        def server(arguments, *, input, **_):
            """The shipped console with its requests to the invented Twitch."""
            calls.append((arguments, input))
            if arguments[1] == "twitch-application":
                validate(token("client_credentials")[1]["access_token"], application)
            if arguments[1] == "twitch-complete":
                for form in (f"authorization_code&code=TEST-code-{ZEROS}&redirect_uri={back}",
                             f"refresh_token&refresh_token=TEST-user-renewal-{ZEROS}"):
                    pair = token(form)[1]
                    self.assertEqual(pair["refresh_token"], f"TEST-user-renewal-{ZEROS}")
                    validate(pair["access_token"], user)
                link[0] = "validated\ncallback: configured\nbroadcaster: healthy\nlogin: TEST-channel\n"
            return Mock(stdout={
                "twitch-status": "application: " + link[0], "twitch-application": "validated\n",
                "twitch-link": f"authorize: https://id.twitch.tv/oauth2/authorize?client_id={CLIENT}&force_verify=true"
                               f"&redirect_uri={back}&response_type=code&scope=bits%3Aread%20channel%3Aread%3A"
                               "subscriptions&state=TEST-_1\n",
                "twitch-complete": "linked: TEST-channel\n", "streamelements-jwt": "stored\n"}[arguments[1]])

        def called(*steps):
            self.assertEqual(calls, [(["/r/bin/subathon-server", name, "--runtime-directory", "/tmp/server"], text)
                                     for name, text in steps])
        with patch.object(inside.subprocess, "run", server), patch.dict(inside.PROCS, server=Mock(poll=lambda: None)):
            inside.provision(True)
            called(("twitch-status", ""), ("twitch-application", f"{CLIENT}\n{proof}\n"), ("twitch-link", ""),
                   ("twitch-complete", f"https://test.example/callback?code=TEST-code-{ZEROS}&state=TEST-_1\n"),
                   ("twitch-status", ""), ("streamelements-jwt", ELEMENTS + "\n"))
            self.assertEqual(token("password")[0], 400)
            calls.clear()
            self.restart(8)
            validate(USER, user)  # the saved access comes before any other request
            inside.provision(False)
            called(("twitch-status", ""))

    def test_a2_twitch_is_ready_after_four_subscriptions(self):
        old = self.twitch(creates=3)
        self.says(b"sub\n", "nothing was sent")
        self.created.append(self.create(self.session, KINDS[3]))
        items = [(status, *body["data"]) for status, body in self.created]
        self.assertEqual([(status, item["type"], item["status"], item["version"], item["transport"]["session_id"])
                          for status, item in items], [(202, kind, "enabled", "1", self.session) for kind in KINDS])
        self.assertEqual(len({item["id"] for _, item in items}), 4)
        stale, new = self.session, self.twitch(creates=3)
        self.assertEqual(self.create(stale, KINDS[3])[0], 400)
        self.says(b"sub\n", "nothing was sent")
        self.assertEqual(self.create(self.session, KINDS[3])[0], 202)
        self.says(b"sub\n", "sent to the server")
        self.assertEqual((old.shutdown.called, len(old.messages()), len(new.messages())), (True, 1, 2))

    def test_a3_astro_is_ready_after_the_right_subscription(self):
        wire = self.astro(f"TEST-wrong-{ZEROS}")
        self.assertEqual([(item["type"], "error" in item) for item in wire.messages()], [("welcome", False), ("response", True)])
        self.says(b"tip\n", "nothing was sent")
        self.subscribe(ELEMENTS)
        self.says(b"tip\n", "sent to the server")
        answer, tip = wire.messages()[2:]
        self.assertEqual((answer["type"], answer["nonce"], answer["data"]["topic"], answer["data"]["room"], tip["topic"]),
                         ("response", "1", "channel.tips", "TEST-room", "channel.tips"))

    def repeat(self, line, connect, other):
        wire, quiet = getattr(self, connect)(), getattr(self, other)()
        silent = len(quiet.sent)
        self.type(line + line)
        first, second = wire.sent[-2:]
        ids = [set(re.findall(rb"TEST-(?:message|frame|tip|payment)-7-[0-9]+", frame)) for frame in (first, second)]
        self.assertTrue(ids[0] and len(ids[0]) == len(ids[1]) and not ids[0] & ids[1])
        self.type(b"repeat\n")
        self.assertEqual(wire.sent[-1], second)
        wire.broken = True
        self.says(line, "not sent in full")
        self.says(b"repeat\n", "nothing was sent")
        wire = getattr(self, connect)()
        self.says(b"repeat\n", "Look at the program to see what counted")
        self.assertEqual((wire.sent[-1], len(quiet.sent)), (second, silent))
        self.restart(8)
        wire = getattr(self, connect)()
        self.says(b"repeat\n", "nothing to repeat")
        self.type(line)
        self.assertNotIn(b"-7-", wire.sent[-1])

    test_r1_repeat_twitch = partialmethod(repeat, b"cheer\n", "twitch", "astro")
    test_r1_repeat_streamelements = partialmethod(repeat, b"tip\n", "astro", "twitch")

    def cut(self, service, line, connect, other_line, other):
        wire, quiet, old = getattr(self, connect)(), getattr(self, other)(), self.peers[service]
        self.type(f"cut {service}\n".encode())
        self.assertEqual((wire.shutdown.called, quiet.shutdown.called), (True, False))
        self.says(line, "nothing was sent")
        self.says(other_line, "sent to the server")
        self.now = 4.999
        self.assertRaises(ValueError, getattr(self, connect))
        self.now = 5.0
        wire = getattr(self, connect)()
        fresh = len(wire.sent)
        self.world.detach(service, old)  # the late end of the old connection
        self.says(line, "sent to the server")
        self.assertEqual(len(wire.sent), fresh + 1)

    test_r2_cut_twitch = partialmethod(cut, "twitch", b"sub\n", "twitch", b"tip\n", "astro")
    test_r2_cut_streamelements = partialmethod(cut, "se", b"tip\n", "astro", b"sub\n", "twitch")

    def refuse_input(self, value):
        launcher = prepare.launcher
        with patch.object(launcher.subprocess, "Popen") as launch, redirect_stdout(StringIO()) as said:
            for arguments in ([value], ["start", value], ["start", "--database", value]):
                self.assertRaises(SystemExit, launcher.main, arguments)
        self.assertEqual((launch.called, value in said.getvalue()), (False, False))
        for line in (value, "sub " + value, "x" * 32 + "sub", value + " " * 40 + "sub"):
            passed, answer = self.type(line.encode() + b"\n")
            self.assertEqual((passed, answer.count("Not run"), value in answer), (b"", 1, False))
        with patch.dict(os.environ, SUBATHON_DATABASE=value, PRACTICE_PARENT_NETWORK=value, HOME=value):
            self.assertNotIn(value, " ".join(launcher.area("/TEST/wayland-0")))
        self.assertEqual(self.type(b"sub\n")[0], b"sub\n")

    test_n2_address = partialmethod(refuse_input, "192.0.2.1:443")
    test_n2_database_path = partialmethod(refuse_input, "/TEST/store.sqlite")
    test_n2_credential = partialmethod(refuse_input, "TEST-access")


class Isolation(unittest.TestCase):
    CLOSED = {"parent": "net:[1]", "own": "net:[2]", "sockets": [], "flags": {"lo": 0x49, "tunl0": 0x80},
              "addresses": [("lo", b"\x7f\0\0\1"), ("lo", b"\0" * 15 + b"\1")], "ipv4": "Iface\tDestination\tGateway \tFlags\n",
              "ipv6": f"{'0' * 32} 00 {'0' * 32} 00 {'0' * 32} ffffffff 00000001 00000000 00200200       lo\n"
                      f"{'0' * 31}1 80 {'0' * 32} 00 {'0' * 32} 00000000 00000002 00000000 80200001       lo\n"}

    def begin(self, facts):
        """The real entry of the area; True when it reaches the first operation after the proof."""
        first, effect = Mock(side_effect=OSError), Mock()
        with patch.multiple(inside, evidence=Mock(side_effect=[facts]), check_names=first, write=effect), \
             patch.multiple(inside.subprocess, run=effect, Popen=effect), patch.object(inside.os, "umask"), \
             patch.multiple(inside.socket, create_server=effect, getaddrinfo=effect), redirect_stdout(StringIO()) as said:
            self.assertEqual(inside.main(), 1)
        effect.assert_not_called()
        self.assertIn("failed step is: names of this area" if first.called else "Refused", said.getvalue())
        return first.called

    def refuse(self, *changes):
        self.assertTrue(self.begin(self.CLOSED))  # with a tunnel that is down and has no address
        for change in changes:
            self.assertFalse(self.begin(self.CLOSED | change if isinstance(change, dict) else change))

    def test_n1_shared_namespace(self):
        self.refuse({"own": "net:[1]"})
        command = prepare.launcher.area("/TEST/wayland-0")
        self.assertLess({"--unshare-all", "--die-with-parent", "--new-session", "--clearenv"}, set(command))
        self.assertNotIn("--share-net", command)
        self.assertEqual({command[at + 1] for at, word in enumerate(command) if word == "--setenv"}, {
            "PATH", "LANG", "USER", "LOGNAME", "HOME", "TMPDIR", "XDG_RUNTIME_DIR", "WAYLAND_DISPLAY",
            "PRACTICE_PARENT_NETWORK"})

    test_n1_extra_interface = partialmethod(refuse, {"flags": {"lo": 0x49, "tunl0": 0x81}},
                                            {"addresses": [("tunl0", b"\x0a\0\0\1")]})
    test_n1_external_ipv4_route = partialmethod(refuse, {"ipv4": CLOSED["ipv4"] + "lo\t00000000\t0100000A\t0003\n"})
    test_n1_external_ipv6_route = partialmethod(refuse, {"ipv6": CLOSED["ipv6"].replace("00200200", "00000003")})
    test_n1_inspection_failure = partialmethod(refuse, PermissionError(), {"ipv4": ""})


class Copy(unittest.TestCase):
    def make(self):
        """A copy by the real preparer, whose first start reached the launch; the area's data are filled in."""
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.addCleanup(os.umask, os.umask(0o077))
        self.work, source = Path(folder.name).resolve() / "work", Path(folder.name).resolve() / "source"
        self.copy, self.state, staging = self.work / "TEST-practice", self.work / "TEST-practice/state", self.work / "staging"
        source.mkdir()
        for name in ("deploy", "tools"):
            (source / name).symlink_to(ROOT / name)
        record = re.sub(r"@\w+@", "a" * 64, (ROOT / "deploy/native/deployment.release.in").read_text())
        files = dict.fromkeys((*prepare.NEEDED, "server/lib/libQt6Core.so.6.12.0"), "TEST")
        for name, text in (files | {"REVISION": "1" * 40 + "\n", "bin/deployment.release": record}).items():
            (staging / name).parent.mkdir(parents=True, exist_ok=True)
            (staging / name).write_text(text)
            (staging / name).chmod(0o700)
        (staging / "server/lib/libQt6Core.so.6").unlink()
        (staging / "server/lib/libQt6Core.so.6").symlink_to("libQt6Core.so.6.12.0")
        (staging / "SHA256SUMS").write_text("".join(
            f"{hashlib.sha256((staging / name).read_bytes()).hexdigest()}  {name}\n" for name in files))
        with patch.multiple(prepare, ROOT=source, git=lambda *words: "1" * 40 + "\n" if words[0] == "rev-parse" else ""), \
             patch.object(prepare.Path, "cwd", return_value=self.work), patch.object(sys, "argv", ["prepare.py"]), \
             patch.dict(prepare.launcher.PINS, self.PIN), redirect_stdout(StringIO()):
            prepare.main()
        self.assertEqual(self.run_try("start")[0], "launched")
        with patch.multiple(inside, R=self.copy, S=self.state):
            inside.make_site()
        for name, mode in prepare.launcher.KEPT.items():
            if not (self.state / name).exists():
                (self.state / name).parent.mkdir(parents=True, exist_ok=True)
                inside.write(self.state / name, b"TEST", mode)

    PIN = {"bin/caddy": hashlib.sha256(b"TEST").hexdigest()}

    def run_try(self, command, answer=lambda: "", mounts=os.devnull):
        """Run the copy's own try without its computer: how it ended and what it said."""
        program, held = prepare.load(self.copy / "try"), []
        program.PINS.update(self.PIN)
        program.INSTALLED, program.MOUNTS, program.wayland_socket = (), mounts, lambda: "/TEST/wayland-0"
        program.signal, lock = Mock(), program.lock
        program.lock = lambda *wait, **more: held.append(lock(*wait, **more)) or held[-1]
        program.subprocess = Mock(run=Mock(return_value=Mock(returncode=0)), Popen=Mock(side_effect=InterruptedError))
        with redirect_stdout(StringIO()) as said, patch.object(sys, "version_info", (3, 12)), \
             patch.object(sys, "stdin", Mock(isatty=lambda: False, readline=answer)):
            try:
                end = program.main([command])
            except InterruptedError:
                end = "launched"
            except SystemExit:
                end = "refused"
        self.assertEqual(program.subprocess.Popen.called, end == "launched")
        program.signal.pidfd_send_signal.assert_not_called()
        for folder in held:
            os.close(folder)
        return end, said.getvalue()

    def tree(self):
        return {str(path.relative_to(self.work)): path.lstat().st_mtime_ns if path.is_dir() else path.read_bytes()
                for path in self.work.rglob("*")}

    def test_f1_prepared_copy_and_start_checks(self):
        self.make()
        self.assertEqual(self.run_try("start")[0], "launched")  # a restart with the kept data
        settings = json.loads((self.state / "server/server.json").read_text())
        support, tip = settings["rules"]["definitions"]
        actions = [{"action_ref": name, "version_ref": "1", "delta": {"unit": unit, "target_ref": target, "fixed": fixed}}
                   for name, unit, target, fixed in (("TEST-time", "milliseconds", "TEST-timer", "60000"),
                                                     ("TEST-points", "micro_points", "TEST-track", "1000000"))]
        self.assertEqual(exact([rule["actions"] for rule in (support, tip)]), exact([actions, actions]))
        self.assertEqual(exact(support["triggers"]), exact([
            {"kind": "subscription", "condition": [{"text": {"field": "subscription_tier", "op": "equal", "value": "1000"}}]},
            {"kind": "cheer", "condition": [{"count": {"field": "bits", "op": "at_least", "value": 100}}]},
            {"kind": "gift_bundle", "condition": [{"count": {"field": "gift_count", "op": "at_least", "value": 1}}]}]))
        self.assertEqual(exact(tip["triggers"]), exact([{"kind": "payment_received", "condition": [
            {"all": [1, 2]}, {"text": {"field": "payment_kind", "op": "equal", "value": "tip"}},
            {"money": {"field": "source_amount", "op": "at_least", "amount": "1", "currency": "EUR"}}]}]))
        self.assertEqual(exact([settings["currency"], settings["timer"], settings["milestones"], settings["providers"]]), exact([
            "EUR", {"timer_ref": "TEST-timer", "initial_main_ms": 3600000, "maximum_main_ms": None, "end_mode": "grace",
                    "grace_duration_ms": 120000, "grace_reuse": "fresh", "hard_end_utc_ms": None},
            {"track_ref": "TEST-track", "targets": [{"milestone_ref": f"TEST-target-{points}", "target_points": points}
                                                    for points in ("5", "20", "100")]},
            {"streamelements": {"settlement_policy": "accept_provider_settlement", "channel_id": "TEST-room"},
             "twitch": {"installation_callback_url": "https://test.example/callback"}}]))
        for name, spoil in {
                "changed file": lambda: os.replace(self.work / "staging/REVISION", self.copy / "inside.py"),
                "missing program": (lambda: (self.copy / "bin/subathon-server").unlink()),
                "foreign data": lambda: (self.state / "BEGUN").write_text("TEST other\n"),
                "linked store": lambda: os.link(self.state / "server/store.sqlite", self.work / "linked"),
                "linked run folder": lambda: (
                    (self.state / "run").rename(self.work / "run"), (self.work / "run/start.pid").write_text("TEST outside"),
                    (self.state / "run").symlink_to(self.work / "run")),
                "missing key": lambda: (self.state / "keys/credential.key").unlink()}.items():
            with self.subTest(name):
                self.make()
                spoil()
                before = self.tree()
                self.assertEqual((self.run_try("start")[0], self.tree()), ("refused", before))
                self.assertFalse((self.work / "staging/MARKER").exists() or (ROOT / "MARKER").exists())

    def test_f2_removal(self):
        self.make()
        for path in (self.state / "home/.config/obs-studio/clip.mkv", self.copy / "notes.txt", self.work / "outside.txt"):
            path.write_text("TEST")
        mounts, marker, late = self.work / "mounts", self.copy / "MARKER", self.copy / "late.txt"
        mounts.write_text(f"1 2 0:1 / {self.state}/home rw - TEST TEST rw\n")

        def refuse(answer, table=os.devnull, unchanged=True):
            before = self.tree()
            self.assertEqual(self.run_try("remove", answer, table)[0], "refused")
            self.assertEqual(self.tree() == before, unchanged)
        refuse(lambda: "no\n")
        refuse(lambda: "yes\n", mounts)
        refuse(lambda: late.write_text("TEST") and "yes\n", unchanged=False)
        self.assertEqual(late.read_text(), "TEST")
        marker.chmod(0o600)
        marker.write_text("TEST other\n")
        refuse(lambda: "yes\n")
        marker.write_text("TEST subathon practice copy 1\n")
        kept = {name: data for name, data in self.tree().items() if not name.startswith("TEST-practice")}
        end, said = self.run_try("remove", lambda: "yes\n")
        self.assertEqual((end, self.tree()), (0, kept))
        for name in ("  state/home/.config/obs-studio/clip.mkv\n", "  notes.txt\n", "  late.txt\n"):
            self.assertIn(name, said)
