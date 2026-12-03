# SPDX-License-Identifier: GPL-3.0-or-later
"""#1023 host cutoff rows (native-websocket-boundary-v1-corrections.md r7, §C0–§C9).

Each row drives the real native profile over local loopback through
native_websocket_cutoff_probe. The fake host (the probe's FakeHost) stands in for the
host's write gate; the send shim fixes exact handoff counts. Expected wire bytes and
counts are derived by hand from the quoted clauses, never from an implementation.
Every observer row first requires attach_observer to succeed (§C0), so stubs fail there.
"""
from __future__ import annotations

import argparse
from pathlib import Path
import socket
import struct
import sys
import unittest

import test_native_ws_profile as native
from test_native_ws_profile import MAX_PAYLOAD, MAX_WIRE, Peer, Probe, close_body, frame

LANE: str | None = None
T0 = 1_000_000_000            # Manual clock start of the probe (profile mode).
CLOSE_NS = 1000 * 1_000_000   # REFERENCE close_ms (profile §3 l.129: original 1000ms deadline).
FRAME_NS = 10000 * 1_000_000  # REFERENCE frame_ms.
CLOSE_4401 = bytes.fromhex("88021131")  # §C9: "4401 is 0x1131"; server frames are unmasked.
WIRE_10 = bytes.fromhex("82080102030405060708")  # binary, 8-byte payload: 2 + 8 = 10 bytes.
BIG_WIRE = b"\x82\x7f" + struct.pack("!Q", MAX_PAYLOAD) + b"C" * MAX_PAYLOAD  # 1048586 bytes.
QUIET_SECONDS = 0.3  # Bounded quiet read: an immediate FIN/reset arrives well within this.
RESERVED = frame(3, b"")  # Masked frame with reserved opcode 3: a read-path protocol failure.

# Fake-host rules. "match" names WriteState fields (§C6); the first matching rule wins.
TEARDOWN_AFTER_CLOSE = {"match": {"close_handed_off": True}, "action": "teardown"}
CLOSE_4401_RULE = {"action": "close_only", "close": {"code": 4401}}
ABORT = {"action": "abort"}


def state(partial, handed_off, requested, permitted, returned):
    return {"frame_partial": partial, "close_handed_off": handed_off,
            "close_requested": requested, "close_permitted": permitted, "returned": returned}


def fields(record):
    return {k: record[k] for k in ("frame_partial", "close_handed_off", "close_requested",
                                   "close_permitted", "returned")}


def end_of_stream(peer):
    """Read until the peer sees FIN or a reset; returns (bytes read, "fin" | "reset")."""
    data = bytearray(peer.buffer)
    peer.buffer.clear()
    while True:
        if len(data) > MAX_WIRE:
            raise AssertionError("peer end-of-stream cap")
        peer.socket.settimeout(peer.probe.remaining())
        try:
            block = peer.socket.recv(65536)
        except ConnectionResetError:
            return bytes(data), "reset"
        if not block:
            return bytes(data), "fin"
        data.extend(block)


class Cutoff(unittest.TestCase):
    def start(self, **settings):
        probe = Probe(self, profile=True, **settings)
        try:
            return probe.start(require_profile=True)
        except BaseException:
            probe.cleanup()
            raise

    def ok(self, result, clause):
        self.assertEqual(result["status"], "ok", f"{clause}: {result}")
        return result

    def attach(self, p, c):
        # §C0: "It succeeds once per live established connection."
        self.ok(p.control("attach", connection=c.id), "§C0 attach_observer")

    def rules(self, p, c, rules, *, d_passed=True):
        self.ok(p.control("script", connection=c.id, rules=rules, d_passed=d_passed), "fixture")

    def shim(self, p, c, steps, **fields):
        self.ok(p.control("shim", connection=c.id, steps=steps, **fields), "fixture")

    def records(self, p, c):
        return self.ok(p.control("records", connection=c.id), "fixture")

    def handed(self, p, c):
        return p.inspect(c)["ws_bytes_handed"]

    def assert_reset_prefix(self, peer, handed):
        # §C2/E3: "peer observes a reset (ECONNRESET); ... any bytes it reads are at most a
        # prefix of" the handed bytes. Whole-byte comparison, never a substring search.
        data, end = end_of_stream(peer)
        self.assertEqual(end, "reset", f"expected a reset, saw {end} after {data[:16].hex()}")
        self.assertLessEqual(len(data), len(handed))
        self.assertEqual(data, handed[:len(data)])
        return data

    def assert_open(self, p, peer, clause):
        """Transport still open: a bounded quiet read sees no data, FIN or reset, and the
        snapshot shows the connection not transport-closed. A peer write is no evidence,
        since it can succeed after a half-close."""
        self.assertEqual(peer.buffer, bytearray())
        peer.socket.settimeout(QUIET_SECONDS)
        try:
            seen = peer.socket.recv(1, socket.MSG_PEEK)
        except socket.timeout:
            seen = None
        except ConnectionResetError:
            seen = "reset"
        self.assertIsNone(seen, f"{clause}: transport not open ({seen!r})")
        s = p.inspect(peer)
        self.assertFalse(s["transport_closed"], clause)
        return s

    def assert_fin_only(self, peer):
        data, end = end_of_stream(peer)
        self.assertEqual((data, end), (b"", "fin"))

    def stable_partial(self, p, c, size):
        # Real backpressure (advisor 1023.11 Q2): the peer never reads, so k stops growing.
        previous = None
        for _ in range(64):
            k = self.handed(p, c)
            if k == previous and 0 < k < size:
                return k
            previous = k
            p.control("barrier")
        self.fail(f"no stable partial handoff of the {size}-byte frame: last {previous}")

    def cutoff_close_4401(self, p, c):
        """E1's cutoff: nothing queued, D passed, the host supplies Close 4401."""
        self.attach(p, c)
        self.rules(p, c, [TEARDOWN_AFTER_CLOSE, CLOSE_4401_RULE])
        self.shim(p, c, [])
        self.ok(p.control("request_write", connection=c.id), "§C3 request_write")
        self.assertEqual(c.exact(4), CLOSE_4401)

    # E1 — §C1 item 1 "All unsent application output ... is discarded ... returns to 0";
    # item 2 "Only one frame may be handed off: the one Close ... otherwise the decision's
    # close body"; §C7 "the handoff of exactly one Close observable".
    def test_e1_cutoff_discards_admitted_output_and_hands_one_close(self):
        p = self.start()
        c = Peer(p)
        self.attach(p, c)
        self.rules(p, c, [TEARDOWN_AFTER_CLOSE, CLOSE_4401_RULE])
        self.shim(p, c, [])
        self.ok(p.control("admit", connection=c.id, hex="010203", binary=True), "§C3 try_admit")
        before = p.inspect(c)
        self.assertEqual(before["ws_bytes_handed"], 0)
        self.assertGreater(before["current"]["application_output"], 0)
        self.ok(p.control("request_write", connection=c.id), "§C3 request_write")
        self.assertEqual(c.exact(4), CLOSE_4401)
        after = p.inspect(c)
        self.assertEqual(after["current"]["application_output"], 0)
        self.assertEqual(after["ws_bytes_handed"], 4)
        # Revised baseline (I1023-6, 1023.25): compare the contract fields only, as E2/E7/E15 do.
        self.assertEqual(fields(self.records(p, c)["host"]["first"][0]),
                         state(False, False, False, True, "close_only"))
        c.send(frame(8, close_body(4401)))
        self.assert_fin_only(c)  # never the admitted 82 03 01 02 03
        self.assertEqual(self.records(p, c)["shim"]["passed"], 4)

    # E2 — §C1 item 2 "It is the latched Close if close_requested (ours or the peer echo)";
    # item 3 "No second Close is ever started."
    def test_e2_requested_unsent_close_is_the_one_close(self):
        p = self.start()
        c = Peer(p)
        self.attach(p, c)
        self.rules(p, c, [TEARDOWN_AFTER_CLOSE, {"action": "close_only"}], d_passed=False)
        # The first handoff attempt is refused with zero bytes; D passes right after it.
        self.shim(p, c, [-1], after_step=0, then={"op": "pass_d"})
        self.assertEqual(p.control("close", connection=c.id)["disposition"], "started")
        self.assertEqual(c.exact(2), b"\x88\x00")
        r = self.records(p, c)
        first_post_d = r["host"]["first"][r["host"]["calls_at_d"]]
        self.assertEqual(fields(first_post_d), state(False, False, True, True, "close_only"))
        c.send(frame(8))
        self.assert_fin_only(c)
        self.assertEqual(r["shim"]["passed"], 2)

    # E3 — §C1 item 5 "If any frame ... is partly handed off at the cutoff point, the
    # decision is abort"; §C2 "the peer observes a reset; bytes the peer had already
    # received stay received".
    def test_e3_partial_application_frame_at_cutoff_resets(self):
        p = self.start()
        c = Peer(p)
        self.attach(p, c)
        self.rules(p, c, [ABORT], d_passed=False)
        self.shim(p, c, [4, -1], after_step=0, then={"op": "pass_d"})
        self.ok(p.control("send_hex", connection=c.id, hex=WIRE_10[2:].hex(), binary=True),
                "try_send")
        self.assert_reset_prefix(c, WIRE_10[:4])
        p.wait("closed", connection=c.id)
        r = self.records(p, c)
        self.assertEqual(r["shim"]["passed"], 4)
        self.assertEqual(r["host"]["calls"], r["host"]["calls_at_d"] + 1)
        self.assertEqual(fields(r["host"]["last"]), state(True, False, False, True, "abort"))

    # E4 — §C1 item 5 "(application, Pong or Close, including the echo)".
    def test_e4_partial_echo_at_cutoff_resets(self):
        p = self.start()
        c = Peer(p)
        self.attach(p, c)
        self.rules(p, c, [ABORT], d_passed=False)
        self.shim(p, c, [2, -1], after_step=0, then={"op": "pass_d"})
        c.send(frame(8, close_body(1000)))  # echo 88 02 03 e8 is latched
        self.assert_reset_prefix(c, bytes.fromhex("8802"))
        p.wait("closed", connection=c.id)
        r = self.records(p, c)
        self.assertEqual(r["shim"]["passed"], 2)
        self.assertTrue(r["host"]["last"]["frame_partial"])
        self.assertEqual(r["host"]["last"]["returned"], "abort")

    # R1023-I1 (fix round 1, initial review 060101ac) — §C1 item 5 "If any frame (application,
    # Pong or Close, including the echo) is partly handed off at the cutoff point, the decision
    # is abort"; §C6 "A decision that this section does not allow for the current WriteState is
    # carried out as abort". Our Close is fully handed off before D, so the host returns
    # teardown at the first post-D check, but a Pong is partly handed off at that check.
    def test_r1023_i1_partial_pong_at_cutoff_turns_teardown_into_abort(self):
        p = self.start()
        c = Peer(p)
        self.attach(p, c)
        self.rules(p, c, [TEARDOWN_AFTER_CLOSE], d_passed=False)
        # Step 0 hands off the whole 2-byte Close; step 1 one byte of the 3-byte Pong, then D.
        self.shim(p, c, [2, 1, -1], after_step=1, then={"op": "pass_d"})
        self.assertEqual(p.control("close", connection=c.id)["disposition"], "started")
        self.assertEqual(c.exact(2), b"\x88\x00")
        c.send(frame(9, b"p"))  # No peer Close yet, so Pong 8a 01 70 is owed (profile §2 l.59).
        # The peer must see a reset after at most the one handed Pong byte. A bounded read, so
        # an implementation that keeps the connection open fails here instead of hanging.
        data, end = bytearray(c.buffer), "open"
        c.buffer.clear()
        c.socket.settimeout(1.0)
        try:
            while len(data) <= 1:
                block = c.socket.recv(64)
                if not block:
                    end = "fin"
                    break
                data.extend(block)
        except ConnectionResetError:
            end = "reset"
        except socket.timeout:
            end = "open"
        self.assertEqual(end, "reset", f"§C1 item 5: saw {end} after {bytes(data).hex()}")
        self.assertLessEqual(len(data), 1)
        self.assertEqual(bytes(data), b"\x8a"[:len(data)])
        p.wait("closed", connection=c.id)
        r = self.records(p, c)
        self.assertEqual(r["shim"]["passed"], 3)  # 88 00, then 8a
        self.assertEqual(r["host"]["calls"], r["host"]["calls_at_d"] + 1)
        self.assertEqual(fields(r["host"]["last"]), state(True, True, False, True, "teardown"))

    def bounded_end(self, peer, limit):
        """Read at most limit more bytes for at most 1 s: (bytes, "fin" | "reset" | "open").
        Bounded, so a connection that stays open fails a row instead of hanging it."""
        data = bytearray(peer.buffer)
        peer.buffer.clear()
        peer.socket.settimeout(1.0)
        try:
            while len(data) <= limit:
                block = peer.socket.recv(64)
                if not block:
                    return bytes(data), "fin"
                data.extend(block)
        except ConnectionResetError:
            return bytes(data), "reset"
        except socket.timeout:
            pass
        return bytes(data), "open"

    # V1023-I1 (Codex verification 01a237f3, fix round 1) — §C1 "At each write check ... the
    # profile builds its WriteState (§C6) from one elapsed sample"; §C6 close_permitted is false
    # once the "Close deadline [is] reached"; profile §4 l.162 "At now >= deadline, expiry wins
    # before accepting more bytes or output". The Close deadline passes between two handoffs
    # of one write callback, so the second check must see it. Before D the host returns write,
    # so the Close-deadline expiry is today's bounded force-close (§C1 "Native forced closes").
    def test_v1023_i1_each_handoff_check_samples_the_close_deadline(self):
        p = self.start()
        c = Peer(p)
        self.attach(p, c)
        self.rules(p, c, [], d_passed=False)
        self.ok(p.control("admit", connection=c.id, hex=WIRE_10[2:].hex(), binary=True),
                "§C3 try_admit")
        # Step 0 hands off the whole 10-byte frame; the clock reaches the Close deadline
        # (T0 + 1000 ms, anchored by start_close at T0) inside that same send.
        self.shim(p, c, [10], after_step=0, sync_clock=T0 + CLOSE_NS)
        self.assertEqual(p.control("close", connection=c.id)["disposition"], "started")
        self.assertEqual(c.exact(10), WIRE_10)
        self.assertEqual(self.bounded_end(c, 0), (b"", "fin"))  # no 88 00 after the expiry
        p.wait("closed", connection=c.id)
        r = self.records(p, c)
        self.assertEqual(r["shim"]["passed"], 10)
        self.assertEqual(r["host"]["unpermitted_calls"], 1)
        self.assertEqual(fields(r["host"]["last"]), state(False, False, True, False, "write"))

    # V1023-I2 — §C3 "try_send is unchanged: it behaves as try_admit followed by
    # request_write"; request_write "first runs one write check (§C1) at once, whether or not
    # the socket is writable". The socket is really unwritable here (E16/E19 setup).
    def test_v1023_i2_try_send_checks_at_once_on_an_unwritable_socket(self):
        p = self.start(small_send_buffer=True)
        c = Peer(p, tiny_receive=True)
        self.attach(p, c)
        self.rules(p, c, [ABORT], d_passed=False)
        self.ok(p.control("send", connection=c.id, length=MAX_PAYLOAD, octet=0x43, binary=True),
                "try_send")
        k = self.stable_partial(p, c, len(BIG_WIRE))
        self.ok(p.control("pass_d", connection=c.id), "fixture")
        p.control("send_hex", connection=c.id, hex="0102", binary=True)  # 1048586 + 4 fits
        r = self.records(p, c)["host"]
        self.assertEqual(r["calls"], r["calls_at_d"] + 1, "§C3: try_send made no write check")
        self.assertEqual(fields(r["last"]), state(True, False, False, True, "abort"))
        self.assert_reset_prefix(c, BIG_WIRE[:k])

    # V1023-I4 — §C0 "A Profile call made from inside an observer call is refused
    # Unavailable{wrong_owner} with no effect." The fake host calls inspect and inspect_global
    # from inside before_handoff on purpose.
    def test_v1023_i4_profile_calls_inside_the_observer_are_refused(self):
        p = self.start()
        c = Peer(p)
        self.attach(p, c)
        self.rules(p, c, [{"action": "write", "reenter": True}])
        self.shim(p, c, [])
        self.ok(p.control("request_write", connection=c.id), "§C3 request_write")
        reentries = self.records(p, c)["host"]["reentries"]
        self.assertGreaterEqual(len(reentries), 1)
        wrong = {"status": "unavailable", "reason": "wrong_owner"}
        for entry in reentries:
            self.assertEqual(entry["connection"], wrong)
            self.assertEqual(entry["global"], wrong, "§C0: inspect_global inside the observer")

    # E5 — §C1 item 3 "a peer Ping is parsed and gets no Pong"; profile §3 l.131
    # "Further traffic, Ping ... cannot refresh the deadline."
    def test_e5_ping_after_cutoff_gets_no_pong(self):
        p = self.start()
        c = Peer(p)
        self.cutoff_close_4401(p, c)
        deadline = p.inspect(c)["close_deadline"]
        self.assertEqual(deadline, T0 + CLOSE_NS)
        ping = frame(9, b"p")
        c.send(ping)
        self.assertEqual(p.progress(c, consumed=len(ping))["close_deadline"], deadline)
        c.send(frame(8, close_body(4401)))
        self.assert_fin_only(c)  # a Pong (8a 01 70) would precede the FIN

    # E6 — §C1 item 6 "TCP teardown once Close has been both sent and received and the
    # output is drained, or force-close at the original Close deadline"; §C6 teardown
    # "is native teardown, never an abort".
    def test_e6_teardown_after_full_close_handoff_never_resets(self):
        for ending in ("peer_close", "close_deadline"):
            with self.subTest(ending=ending):
                p = self.start()
                c = Peer(p)
                self.cutoff_close_4401(p, c)
                self.assertEqual(p.inspect(c)["close_deadline"], T0 + CLOSE_NS)
                self.ok(p.control("request_write", connection=c.id), "§C3 request_write")
                last = self.records(p, c)["host"]["last"]
                self.assertEqual(fields(last), state(False, True, False, True, "teardown"))
                # V1023T-1: teardown is not yet a trigger. With the clock below the Close
                # deadline (still T0) and no peer Close, the transport must stay open.
                self.assertTrue(self.assert_open(p, c, "§C1 item 6 before its trigger")["close_sent"])
                if ending == "peer_close":
                    c.send(frame(8, close_body(4401)))
                else:
                    p.set_time(T0 + CLOSE_NS)
                    p.control("recheck", connection=c.id)
                self.assert_fin_only(c)
                p.cleanup()

    # E7 — §C1 item 4 "at any write check after the cutoff point where close_permitted is
    # false ... the profile aborts (§C2), whatever the decision"; §C6 abort "when
    # close_requested holds but close_permitted does not: no Close is handed off".
    def test_e7_close_deadline_and_d_together_abort_without_close(self):
        for returned in ("abort", "close_only"):
            with self.subTest(host_returns=returned):
                p = self.start()
                c = Peer(p)
                self.attach(p, c)
                self.rules(p, c, [{"action": returned}], d_passed=False)
                # Our Close starts at T0 (deadline T0 + 1000ms); its first attempt is refused,
                # then the clock reaches the Close deadline and D passes before the next check.
                self.shim(p, c, [-1], after_step=0,
                          then=[{"op": "clock", "now": T0 + CLOSE_NS}, {"op": "pass_d"}])
                self.assertEqual(p.control("close", connection=c.id)["disposition"], "started")
                self.assertEqual(end_of_stream(c), (b"", "reset"))
                p.wait("closed", connection=c.id)
                r = self.records(p, c)
                self.assertEqual(r["shim"]["passed"], 0)
                self.assertEqual(fields(r["host"]["first"][r["host"]["calls_at_d"]]),
                                 state(False, False, True, False, returned))
                p.cleanup()

    # E8 — §C1 "Native forced closes. With an observer, every native forced close (...
    # transport failure ...) first runs one write check"; §C6 close_permitted is false when
    # the "transport failed"; "After any forced close or abort the profile makes no
    # further write check and hands off nothing."
    def test_e8_transport_failure_after_d_hands_nothing(self):
        p = self.start()
        c = Peer(p)
        self.attach(p, c)
        self.rules(p, c, [ABORT])
        self.shim(p, c, [])
        c.socket.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        c.close_socket()  # the peer resets its end
        p.wait("closed", connection=c.id)
        r = self.records(p, c)
        self.assertEqual(r["host"]["calls"], 1)
        self.assertEqual(fields(r["host"]["last"]), state(False, False, False, False, "abort"))
        self.assertEqual(r["shim"]["passed"], 0)

    # E9 — §C1 "After any forced close or abort the profile makes no further write check";
    # boundary l.245–252 a fully retired binding is not_owned; §C6 "A decision that this
    # section does not allow ... is carried out as abort (e.g. ... write after a non-write
    # decision)". Host stickiness itself is the host's (#1020).
    def test_e9_after_abort_no_checks_and_write_after_teardown_aborts(self):
        with self.subTest(case="after_abort"):
            p = self.start()
            c = Peer(p)
            self.attach(p, c)
            self.rules(p, c, [ABORT], d_passed=False)
            self.shim(p, c, [4, -1], after_step=0, then={"op": "pass_d"})
            self.ok(p.control("send_hex", connection=c.id, hex=WIRE_10[2:].hex(), binary=True),
                    "try_send")
            self.assert_reset_prefix(c, WIRE_10[:4])
            p.wait("closed", connection=c.id)
            calls = self.records(p, c)["host"]["calls"]
            p.retire(0)  # boundary l.245–252: not_owned only for a fully retired binding
            r = p.control("request_write", connection=c.id)
            self.assertEqual((r["status"], r.get("reason")), ("unavailable", "not_owned"))
            self.assertEqual(self.records(p, c)["host"]["calls"], calls)
            p.cleanup()
        with self.subTest(case="write_after_teardown"):
            p = self.start()
            c = Peer(p)
            self.attach(p, c)
            self.rules(p, c, [dict(TEARDOWN_AFTER_CLOSE, once=True),
                              {"match": {"close_handed_off": True}, "action": "write"},
                              CLOSE_4401_RULE])
            self.shim(p, c, [])
            self.ok(p.control("request_write", connection=c.id), "§C3 request_write")
            self.assertEqual(c.exact(4), CLOSE_4401)
            for _ in range(2):  # at least one more check after the one teardown
                if p.control("request_write", connection=c.id)["status"] != "ok":
                    break
            self.assertEqual(end_of_stream(c), (b"", "reset"))
            p.cleanup()

    # E10 — §C3 try_admit "never hands bytes to the kernel"; "ws_bytes_handed is unchanged
    # by it"; §C7. A 100-byte binary frame is 2 + 100 = 102 wire bytes.
    def test_e10_admission_hands_nothing_until_request_write(self):
        p = self.start()
        c = Peer(p)
        self.shim(p, c, [])
        self.ok(p.control("admit", connection=c.id, length=100, octet=0x41, binary=True),
                "§C3 try_admit")
        s = p.inspect(c)
        self.assertEqual(s["ws_bytes_handed"], 0)
        self.assertGreater(s["current"]["application_output"], 0)
        self.assertEqual(self.records(p, c)["shim"]["passed"], 0)
        self.ok(p.control("request_write", connection=c.id), "§C3 request_write")
        self.assertEqual(c.receive(), (2, b"A" * 100))
        self.assertEqual(p.inspect(c)["ws_bytes_handed"], 102)
        self.assertEqual(self.records(p, c)["shim"]["passed"], 102)

    # E11 — §C5 "admitted while the pending wire bytes plus its encoded size are at most
    # application_output_bytes (1048590), and refused resource_limit otherwise."
    # 1048576 + 10 = 1048586; + (2 + 2) = 1048590 admitted; + (3 + 2) = 1048595 refused.
    def test_e11_pending_output_is_bounded_by_wire_bytes(self):
        p = self.start()
        c = Peer(p)
        self.shim(p, c, [])
        self.ok(p.control("admit", connection=c.id, length=MAX_PAYLOAD, octet=0x42, binary=True),
                "§C3 try_admit")
        self.ok(p.control("admit", connection=c.id, hex="0102", binary=True), "§C5 total 1048590")
        refused = p.control("admit", connection=c.id, hex="010203", binary=True)
        self.assertEqual((refused["status"], refused.get("reason")), ("unavailable", "resource_limit"))
        self.assertEqual(self.records(p, c)["shim"]["passed"], 0)

    # C5-try_send (advisor 1023.16, R1023T-4) — §C5 "an application message is admitted while
    # the pending wire bytes plus its encoded size are at most application_output_bytes
    # (1048590), and refused resource_limit otherwise. More than one message may be pending";
    # §C8 row 1: try_send is unchanged and "§C5 admits a second message that today is refused
    # and closes the peer". No observer; the shim refuses every send, so nothing is handed.
    # 1048576 + 10 = 1048586; + (2 + 2) = 1048590 admitted; + (3 + 2) = 1048595 refused.
    def test_c5_try_send_bounds_pending_output_without_observer(self):
        p = self.start()
        c = Peer(p)
        self.shim(p, c, [], hold=True)
        try:
            self.ok(p.control("send", connection=c.id, length=MAX_PAYLOAD, octet=0x44, binary=True),
                    "try_send 1048586 wire bytes")
            self.ok(p.control("send_hex", connection=c.id, hex="0102", binary=True),
                    "§C5 try_send to total 1048590")
            refused = p.control("send_hex", connection=c.id, hex="010203", binary=True)
            self.assertEqual((refused["status"], refused.get("reason")),
                             ("unavailable", "resource_limit"))
            s = p.inspect(c)
            self.assertFalse(s["transport_closed"])
            self.assertFalse(s["close_sent"])
            self.assertEqual(s["current"]["application_output"], 1048590)
            self.assertEqual(self.records(p, c)["shim"]["passed"], 0)
        finally:
            p.control("shim_release", connection=c.id)
        # V1023T-4: after release both admitted messages drain in order, and no deferred
        # forced close followed: still connected, not transport-closed, no Close sent.
        self.assertEqual(c.receive(), (2, b"D" * MAX_PAYLOAD))
        self.assertEqual(c.receive(), (2, b"\x01\x02"))
        s = self.assert_open(p, c, "§C5 no deferred forced close")
        self.assertFalse(s["close_sent"])

    # E12 — §C4 "At native receipt of the first VALID peer Close, the profile calls
    # peer_close_received exactly once"; never for "a later Close of the same connection".
    def test_e12_one_notification_for_the_first_valid_close(self):
        p = self.start()
        c = Peer(p)
        self.attach(p, c)
        # Revised baseline (I1023-6, advisor 1023.25): the shim holds the echo, so it cannot
        # drain and end the connection before the second Close is parsed. Without the hold,
        # the native-only lane tears down first and "a later Close" is never received.
        self.shim(p, c, [-1], hold=True)
        try:
            c.send(frame(8, close_body(1000)) + frame(8, close_body(1001)))
            p.progress(c, consumed=16)  # both Close frames parsed while the echo is held
        finally:
            p.control("shim_release", connection=c.id)
        self.assertEqual(c.receive(), (8, close_body(1000)))
        closed = p.wait("closed", connection=c.id)
        snapshot = closed["inspection"]["snapshot"]
        # Both masked Close frames are 2 + 4 + 2 = 8 bytes. The binding may retire as soon as
        # the echo drains, so consumption is read from the closed event's own snapshot.
        # (The progress barrier above only orders the release; this is the row's oracle.)
        self.assertEqual(snapshot["ws_bytes_consumed"], 16)
        self.assertEqual(snapshot["first_peer_close"],
                         {"kind": "close_with_status", "code": 1000, "reason_hex": ""})
        self.assertEqual(self.records(p, c)["host"]["peer_close_notifications"], 1)

    # E13 — §C4 never called for "an invalid Close (one-byte body, a code outside profile §3
    # l.103–106, an invalid UTF-8 reason), which stays a protocol failure"; profile l.67–69
    # "protocol-error Close 1002 ... Invalid Text or Close-reason UTF-8 uses 1007".
    def test_e13_invalid_close_is_not_notified(self):
        for name, body, code in (("one_byte_body", b"\x03", 1002),
                                 ("code_1005", close_body(1005), 1002),
                                 ("invalid_utf8_reason", close_body(1000, b"\xff"), 1007)):
            with self.subTest(case=name):
                p = self.start()
                c = Peer(p)
                self.attach(p, c)
                c.send(frame(8, body))
                self.assertEqual(c.receive(), (8, close_body(code)))
                p.wait("closed", connection=c.id)
                self.assertEqual(self.records(p, c)["host"]["peer_close_notifications"], 0)
                p.cleanup()

    # E14 (control) — §C0 "Without an observer every write check behaves as if
    # before_handoff returned write ... that is today's behaviour." Passes before #1023.
    def test_e14_no_observer_keeps_todays_wire(self):
        p = self.start()
        c = Peer(p)
        self.ok(p.control("send_hex", connection=c.id, hex="010203", binary=True), "try_send")
        self.assertEqual(c.receive(), (2, b"\x01\x02\x03"))
        self.assertEqual(p.control("close", connection=c.id)["disposition"], "started")
        self.assertEqual(c.receive(), (8, b""))
        c.send(frame(8))
        self.assert_fin_only(c)

    # E15 — §C1 item 4 "Expiry and failure win over continuing ... no further Close byte is
    # handed off and the profile aborts (§C2), whatever the decision ... a deadline wake
    # (timer tick or recheck_deadlines) also makes a write check"; §C6 close_permitted.
    def test_e15_partial_close_then_expiry_or_source_failure_resets(self):
        cases = (("next_write_check", {"op": "clock", "now": T0 + CLOSE_NS}),
                 ("recheck_deadlines", {"op": "clock_recheck", "now": T0 + CLOSE_NS}),
                 ("source_unavailable", {"op": "clock", "now": T0, "unavailable": True}))
        for name, then in cases:
            with self.subTest(case=name):
                p = self.start()
                c = Peer(p)
                self.attach(p, c)
                self.rules(p, c, [CLOSE_4401_RULE])
                self.shim(p, c, [1, -1], after_step=0, then=then)
                self.ok(p.control("request_write", connection=c.id), "§C3 request_write")
                self.assert_reset_prefix(c, CLOSE_4401[:1])
                p.wait("closed", connection=c.id)
                r = self.records(p, c)
                self.assertEqual(r["shim"]["passed"], 1)
                self.assertEqual(r["host"]["unpermitted_calls"], 1)
                self.assertEqual(fields(r["host"]["last"]), state(True, False, False, False, "close_only"))
                if name == "recheck_deadlines":
                    # V1023T-2: the one unpermitted check ran inside recheck_deadlines itself,
                    # not on a later writable callback.
                    marker = r["host"]["queued"][0]
                    self.assertEqual(marker["op"], "clock_recheck")
                    self.assertEqual((marker["unpermitted_before"], marker["unpermitted_after"]), (0, 1))
                    self.assertEqual(marker["calls_after"], marker["calls_before"] + 1)
                p.cleanup()

    # E16 — §C3 a refusal "that try_send would follow with a forced close is recorded
    # instead, and is handled by the next request_write"; "Any other decision governs
    # instead and the recorded close is not carried out separately: abort → §C2".
    def test_e16_recorded_forced_close_yields_to_abort(self):
        p = self.start(small_send_buffer=True)
        c = Peer(p, tiny_receive=True)
        self.attach(p, c)
        self.rules(p, c, [ABORT], d_passed=False)
        self.ok(p.control("send", connection=c.id, length=MAX_PAYLOAD, octet=0x43, binary=True),
                "try_send")
        k = self.stable_partial(p, c, len(BIG_WIRE))
        c.send(b"\x81")  # a peer frame starts: frame deadline T0 + 10000ms
        self.assertEqual(p.progress(c, read=1)["frame_deadline"], T0 + FRAME_NS)
        # Revised baseline (I1023-9, 1023.33): clock, try_admit and D in one IO-loop task, so
        # no deadline tick carries out the expiry before D. After D, the recorded close is
        # handled by the next request_write or native IO turn, with the same check either way.
        step = self.ok(p.control("clock_admit_pass_d", connection=c.id, now=T0 + FRAME_NS,
                                 hex="78"), "fixture")
        refused = step["admit"]
        self.assertEqual((refused["status"], refused.get("reason")), ("unavailable", "deadline_expired"))
        p.control("request_write", connection=c.id)
        self.assert_reset_prefix(c, BIG_WIRE[:k])
        p.wait("closed", connection=c.id)
        r = self.records(p, c)["host"]
        self.assertEqual(r["calls"], r["calls_at_d"] + 1)
        self.assertEqual(fields(r["last"]), state(True, False, False, False, "abort"))

    # E17 — §C1 item 4 "A zero-byte refusal (would block) keeps the Close for the next
    # writability. A partial write of it continues that same frame only"; item 6.
    def test_e17_close_continues_across_refusal_and_partial_writes(self):
        p = self.start()
        c = Peer(p)
        self.attach(p, c)
        self.rules(p, c, [TEARDOWN_AFTER_CLOSE, CLOSE_4401_RULE])
        self.shim(p, c, [-1, 2, 2])
        self.ok(p.control("request_write", connection=c.id), "§C3 request_write")
        self.assertEqual(c.exact(4), CLOSE_4401)
        self.assertEqual(p.inspect(c)["ws_bytes_handed"], 4)
        self.ok(p.control("request_write", connection=c.id), "§C3 request_write")
        self.assertEqual(self.records(p, c)["host"]["last"]["returned"], "teardown")
        c.send(frame(8, close_body(4401)))
        self.assert_fin_only(c)
        r = self.records(p, c)["shim"]
        self.assertEqual((r["passed"], r["refusals"]), (4, 1))

    # C1073-4 — §C1 "Native forced closes ... on teardown (Close fully handed off) native
    # teardown under item 6, never an abort"; item 3 "No second Close is ever started."
    # Advisor reading 1023.16 (R1023T-3), verbatim from #1023: "A native forced close after
    # the one Close is fully handed off (the `teardown` decision) **proceeds at once** as
    # today's bounded force-close, without waiting for the Close deadline. It is
    # non-abortive, so the peer sees a FIN, never a reset." Sources: profile §2 l.67–69,
    # "attempt one protocol-error Close 1002 … then bounded force-close"; profile §3
    # l.129–130, "Any transport error/output failure … force-closes on the IO loop"; the
    # §C1 forced-close paragraph (1023.8). §C1 item 6's two triggers govern only when no
    # forced-close cause exists.
    def test_c1073_4_read_failure_after_full_close_is_bounded_teardown(self):
        p = self.start()
        c = Peer(p)
        self.attach(p, c)
        self.rules(p, c, [TEARDOWN_AFTER_CLOSE, CLOSE_4401_RULE])
        self.shim(p, c, [-1, 2, 2])
        self.ok(p.control("request_write", connection=c.id), "§C3 request_write")
        self.assertEqual(c.exact(4), CLOSE_4401)
        c.send(RESERVED)
        self.assert_fin_only(c)  # no 88 02 03 ea, no reset
        p.wait("closed", connection=c.id)
        r = self.records(p, c)
        self.assertEqual(fields(r["host"]["last"]), state(False, True, False, False, "teardown"))
        self.assertEqual(r["shim"]["passed"], 4)

    # E18 — §C1 forced close with close_permitted false (§C6 "a native forced close is
    # pending") → abort; §C3 "from a started forced close or abort until closed() it refuses
    # Unavailable{closed} without a write check"; §C2 names the two SDK paths. The lane
    # comes from configuration (advisor 1023.11 Q1).
    def test_e18_read_failure_during_partial_close_resets(self):
        p = self.start()
        c = Peer(p)
        self.assertEqual(self.ok(p.control("lane"), "fixture")["lane"], LANE)
        self.attach(p, c)
        self.rules(p, c, [dict(CLOSE_4401_RULE, match={"close_permitted": False},
                               then={"op": "request_write"}), CLOSE_4401_RULE])
        self.shim(p, c, [1], hold=True)  # one Close byte, then would-block (bounded)
        self.ok(p.control("request_write", connection=c.id), "§C3 request_write")
        for _ in range(64):
            if self.records(p, c)["shim"]["passed"] == 1:
                break
        else:
            self.fail("first Close byte was not handed")
        c.send(RESERVED)
        self.assert_reset_prefix(c, CLOSE_4401[:1])
        p.wait("closed", connection=c.id)
        r = self.records(p, c)
        self.assertEqual(r["shim"]["passed"], 1)
        self.assertEqual(r["host"]["unpermitted_calls"], 1)
        self.assertEqual(fields(r["host"]["last"]), state(True, False, False, False, "close_only"))
        queued = r["host"]["queued"]
        self.assertEqual(len(queued), 1)
        if LANE == "native-only":  # closed() runs inside forceClose, so the window is empty.
            self.assertTrue(queued[0]["closed_seen_before"])
        # Revised baselines (R1023I-1, 1023.27; bounded branch 1023.30): whether a queued
        # call lands before the SDK runs closed() is scheduling, so the result follows the
        # state the call actually met (see after_abort below).
        self.assertEqual(queued[0]["result"],
                         self.after_abort(queued[0]["closed_seen_before"],
                                          queued[0]["inspect_before"]))
        p.retire(0)  # r7 E18: "after retirement the base order applies"
        late = p.control("request_write", connection=c.id)
        self.assertEqual((late["status"], late.get("reason")), ("unavailable", "not_owned"))

    def after_abort(self, closed_seen, inspect):
        """The refusal a request_write after a started abort must return.
        Before closed(): §C3 "from a started forced close or abort until closed() it refuses
        Unavailable{closed} without a write check". After closed(): the base order, closed
        while still owned (boundary l.258) or not_owned once retired (l.249–250). A call that
        returns ok, or any other state, fails the row."""
        if not closed_seen:
            return {"status": "unavailable", "reason": "closed"}
        if inspect.get("status") == "ok":
            return {"status": "unavailable", "reason": "closed"}
        if (inspect.get("status"), inspect.get("reason")) == ("unavailable", "not_owned"):
            return {"status": "unavailable", "reason": "not_owned"}
        self.fail(f"inspect before request_write: {inspect}")

    # E19 — §C1 "Such a check can be the cutoff point; a partial frame then aborts under
    # item 5."
    def test_e19_read_failure_is_the_cutoff_point_with_partial_frame(self):
        p = self.start(small_send_buffer=True)
        c = Peer(p, tiny_receive=True)
        self.attach(p, c)
        self.rules(p, c, [ABORT], d_passed=False)
        self.ok(p.control("send", connection=c.id, length=MAX_PAYLOAD, octet=0x43, binary=True),
                "try_send")
        k = self.stable_partial(p, c, len(BIG_WIRE))
        self.ok(p.control("pass_d", connection=c.id), "fixture")
        c.send(RESERVED)
        self.assert_reset_prefix(c, BIG_WIRE[:k])
        p.wait("closed", connection=c.id)
        r = self.records(p, c)["host"]
        self.assertEqual(r["calls"], r["calls_at_d"] + 1)
        self.assertEqual(fields(r["last"]), state(True, False, False, False, "abort"))


def main():
    global LANE
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("--lane", choices=("native-only", "bounded"), required=True)
    parser.add_argument("-v", "--verbose", action="store_true")
    args = parser.parse_args()
    LANE = args.lane
    native.PROBE = args.probe.resolve(strict=True)
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(Cutoff)
    result = unittest.TextTestRunner(verbosity=2 if args.verbose else 1).run(suite)
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
