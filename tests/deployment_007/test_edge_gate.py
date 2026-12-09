# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENT-007 (#593) fix round 1, gate rows (case table v3 §1-§2; advisor 593.22-593.25).
Each row gives `ready PID` an input that exactly one gate leaf refuses and compares the whole
fixed line, `ready: refused: <names>` with exit 1 (edge_admission.py ready/_refuse), derived
from the table, never from a run. SC = g8a-source-check-551f793.md with C593-1; ST =
session-transport-v1 R2. Seams (S-rec, S-pin, S-exec): edge_seams.py, tests only."""
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
import threading
import time
import unittest

from edge_harness import ADDRESS, BEARER, HOST, T1206, Edge, accept_ping, request, tcp_sockets
from edge_seams import (Pin, admitted_tree, edge_line, gate_line, handlers, replace_copy, restart,
                        rewrite_record, server, shipped)
from test_edge_ready import GRACE, stopped

READY = (0, b'')
AUTH = b'Authorization: ' + BEARER


def refused(*names):
    return 1, ('ready: refused: ' + ','.join(names) + '\n').encode()


def scratch(case):
    directory = tempfile.mkdtemp()
    case.addCleanup(shutil.rmtree, directory, True)
    return directory


def edge_for(case, **kwargs):
    edge = Edge(**kwargs)
    case.addCleanup(edge.close)
    return edge


def held(edge):
    """True when Caddy holds its end of the accepted pingback ESTABLISHED (the K1 precondition)."""
    pair = (edge.ping.getpeername()[1], edge.pingback.getsockname()[1])
    return pair in tcp_sockets(edge.caddy.pid, '01')


class Keeper:
    """Test-only upstream that answers each request head with an empty 200 and keeps the
    connection: the accepted socket's peer is Caddy's ESTABLISHED keep-alive upstream socket."""

    def __init__(self):
        self.listener = socket.create_server((ADDRESS, 0))
        self.port, self.peer, self.answered = self.listener.getsockname()[1], None, threading.Event()
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        try:
            self.peer, _ = self.listener.accept()
            data = b''
            while b'\r\n\r\n' not in data:
                chunk = self.peer.recv(65536)
                if not chunk:
                    return
                data += chunk
            self.peer.sendall(b'HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n')
            self.answered.set()
        except OSError:
            return

    def close(self):
        for owned in (self.peer, self.listener):
            if owned is not None:
                owned.close()


class PingbackLeaves(unittest.TestCase):
    """SC "gate verifies" 1 (593.3 (ii)): K1's peer, local, state and type leaves; its inode
    leaf is G8a-4 (test_edge_ready.test_g8a4_unknown_pingback); the family leaf is collapse C1."""

    def test_g_k1_peer(self):  # N-K1-peer: Caddy's real pingback accepted and held (precondition)
        edge = edge_for(self)
        control = edge_line(edge)
        with socket.create_connection(edge.pingback.getsockname(), timeout=5):  # foreign client
            foreign = accept_ping(edge.pingback, edge.caddy)
            line = gate_line(edge.caddy.pid, foreign, edge.env) if foreign else (None, b'')
            precondition = held(edge)
            if foreign is not None:
                foreign.close()
        self.assertEqual((control, precondition, line), (READY, True, refused('K1')))

    def test_g_k1_local(self):  # N-K1-local: stdin is Caddy's held upstream connection
        keeper = Keeper()
        self.addCleanup(keeper.close)
        edge = edge_for(self, upstream=f'{ADDRESS}:{keeper.port}')
        status = edge.send(request(AUTH)).status
        answered = keeper.answered.wait(5)
        local = keeper.peer.getsockname() if keeper.peer else None
        caddy_end = (keeper.peer.getpeername()[1], keeper.port) if keeper.peer else None
        own = caddy_end in tcp_sockets(edge.caddy.pid, '01')
        line = gate_line(edge.caddy.pid, keeper.peer, edge.env) if keeper.peer else (None, b'')
        self.assertEqual((status, answered, local, own, line, edge_line(edge)),
                         (200, True, (ADDRESS, keeper.port), True, refused('K1'), READY))

    def test_g_k1_state(self):  # N-K1-state: Caddy's end in CLOSE_WAIT (08), still held
        edge = edge_for(self)
        control = edge_line(edge)
        edge.ping.shutdown(socket.SHUT_WR)
        pair, waited = (edge.ping.getpeername()[1], edge.pingback.getsockname()[1]), False
        deadline = time.monotonic() + 5
        while not waited and time.monotonic() < deadline:
            waited = pair in tcp_sockets(edge.caddy.pid, '08')
            time.sleep(0.02)
        self.assertEqual((control, waited, gate_line(edge.caddy.pid, edge.ping, edge.env)),
                         (READY, True, refused('K1')))

    def test_g_k1_type(self):  # N-K1-type: a UDP socket on PINGBACK connected to Caddy's end
        edge = edge_for(self)
        control = edge_line(edge)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
            udp.bind(edge.pingback.getsockname())  # UDP and TCP port spaces are separate
            udp.connect((ADDRESS, edge.ping.getpeername()[1]))
            precondition = held(edge)  # the TCP row (Caddy end, PINGBACK, 01) exists and is Caddy's
            line = gate_line(edge.caddy.pid, udp, edge.env)
        self.assertEqual((control, precondition, line), (READY, True, refused('K1')))


class CopyLeaves(unittest.TestCase):
    """SC "gate verifies" 4 and 5: K3 mode and nlink, each K5 field and K6, each alone through
    S-rec (the trusted edge uid rewrites record.json; 593.23 item 1)."""

    def test_g_k3_mode(self):  # G-K3-mode
        edge = edge_for(self)
        control = edge_line(edge)
        (edge.private / 'edge.json').chmod(0o600)
        rewrite_record(edge.private)
        self.assertEqual((control, edge_line(edge)), (READY, refused('K3')))

    def test_g_k3_nlink(self):  # G-K3-nlink
        edge = edge_for(self)
        control = edge_line(edge)
        os.link(edge.private / 'edge.json', edge.private / 'extra')
        rewrite_record(edge.private)
        self.assertEqual((control, edge_line(edge)), (READY, refused('K3')))

    def test_g_k5_each_field(self):  # G-K5-sha, -dev, -ino, -size, -mtime, -ctime
        edge = edge_for(self)
        lines = {'control': edge_line(edge)}
        for field in ('dev', 'ino', 'size', 'mtime_ns', 'ctime_ns'):
            rewrite_record(edge.private, bump=field)
            lines[field] = edge_line(edge)
            rewrite_record(edge.private)
            lines[field + '-restored'] = edge_line(edge)
        rewrite_record(edge.private, sha256='e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855')
        lines['sha256'] = edge_line(edge)  # the digest of b'' (FIPS 180-4 test vector)
        wanted = {'control': READY, 'sha256': refused('K5')}
        for field in ('dev', 'ino', 'size', 'mtime_ns', 'ctime_ns'):
            wanted.update({field: refused('K5'), field + '-restored': READY})
        self.assertEqual(lines, wanted)

    def test_g_k6_loaded_differs_from_admitted(self):  # §2: the gate alone decides (593.24 item 7)
        edge = edge_for(self)
        control = edge_line(edge)
        tree = json.loads((edge.private / 'edge.json').read_bytes())
        tree['apps']['http']['grace_period'] = GRACE  # a value no fact, input or argv covers
        replace_copy(edge.private, json.dumps(tree, sort_keys=True, separators=(',', ':')).encode('ascii'))
        st = (edge.private / 'edge.json').stat()
        self.assertEqual((control, oct(st.st_mode & 0o777), st.st_nlink, edge_line(edge)),
                         (READY, '0o400', 1, refused('K6')))


class InputLeaves(unittest.TestCase):
    """SC Q5 process memory and threads (SC l.103-104) at the gate, the numeric PID and the Q5
    output leaves fd 1 and fd 2 (S-exec)."""

    def test_g_q5_memory_and_threads(self):  # G-Q5-mem, G-Q5-thr: the gate's own check_environ
        edge = edge_for(self)
        control = edge_line(edge)
        missing = {k: v for k, v in edge.env.items() if k != 'SUBATHON_EDGE_MEMORY_MAX'}
        malformed = {**edge.env, 'SUBATHON_EDGE_THREADS_MAX': '-1'}
        self.assertEqual((control, gate_line(edge.caddy.pid, edge.ping, missing),
                          gate_line(edge.caddy.pid, edge.ping, malformed)),
                         (READY, (1, b'ready: refused: declared-missing\n'),
                          (1, b'ready: refused: declared-malformed\n')))

    def test_g_pid_format(self):  # G-PID-1 ... G-PID-5
        edge = edge_for(self)
        control = edge_line(edge)
        pid = str(edge.caddy.pid)
        lines = {name: gate_line(edge.caddy.pid, edge.ping, edge.env, args=args)
                 for name, args in (('none', []), ('two', [pid, '1']), ('zero', ['0']),
                                    ('leading-zero', ['0' + pid]), ('self', ['self']))}
        usage = (1, b'ready: refused: usage\n')
        self.assertEqual((control, lines), (READY, {name: usage for name in lines}))

    def test_g_l3_each_fd(self):  # G-L3-fd1, G-L3-fd2 (S-exec)
        edge = edge_for(self)
        first = edge_line(edge)  # accepts the launched Caddy's own pingback before it stops
        args, process_state = stopped(edge)
        with open(edge.work / 'output', 'wb') as sink:
            lines = {'first': first, 'fd1': restart(edge, args[1:], process_state, stdout=sink),
                     'fd2': restart(edge, args[1:], process_state, stderr=sink),
                     'control': restart(edge, args[1:], process_state)}
        self.assertEqual(lines, {'first': READY, 'fd1': refused('L3'), 'fd2': refused('L3'), 'control': READY})


def k4(change):
    return lambda tree: change(tree['admin'])


def drop_handler(name):
    def change(tree):
        for holder, handler in handlers(tree, name):
            holder.remove(handler)
    return change


# Gate facts (§1, `_facts`): one template change each, through S-pin, and the line it gives.
FACTS = {
    'F-K4-extra': (k4(lambda a: a.update(enforce_origin=False)), refused('K4')),
    'F-K4-persist': (k4(lambda a: a['config'].update(persist=True)), refused('K4')),
    'F-K4-enabled': (k4(lambda a: a.update(disabled=False)), refused('K4')),  # probe: 2019 free
    'F-K4-identity': (k4(lambda a: a.update(identity={'identifiers': [HOST], 'issuers': [
        {'module': 'acme', 'ca': f'https://{ADDRESS}:9/directory'}]})), refused('K4')),
    'F-K4-load': (k4(lambda a: a['config'].update(load={'module': 'http', 'url': f'http://{ADDRESS}:9/'},
                                                  load_delay='1s')), refused('K4')),
    'F-C10-sink': (lambda t: t['logging']['sink']['writer'].update(output='stderr'), refused('C10')),
    'F-C10-default': (lambda t: t['logging']['logs']['default']['writer'].update(output='stderr'), refused('C10')),
    'F-C10-extra': (lambda t: t['logging']['logs'].update(extra={'writer': {'output': 'discard'}}), refused('C10')),
    'F-C8-absent': (lambda t: t['apps']['tls'].pop('session_tickets'), refused('C8')),
    'F-C8-enabled': (lambda t: t['apps']['tls'].update(session_tickets={'disabled': False}), refused('C8')),
    'F-C6': (lambda t: handlers(t, 'reverse_proxy')[0][1]['transport'].pop('max_conns_per_host'), refused('C6')),
    'F-C6-none': (drop_handler('reverse_proxy'), refused('C6')),
    'F-C7': (lambda t: handlers(t, 'request_body')[0][1].pop('max_size'), refused('C7')),
    'F-C7-none': (drop_handler('request_body'), refused('C7')),
    'F-servers': (lambda t: t['apps']['http'].update(servers={}), refused('C6', 'C7', 'servers')),  # R1
    'F-C11': (lambda t: server(t).update(automatic_https={'disable': True, 'disable_redirects': True}),
              refused('C11')),
    'F-h1-protocols': (lambda t: server(t).update(protocols=['h1', 'h2']), refused('h1')),
    'F-h1-logs': (lambda t: server(t).update(logs={}), refused('h1')),
}
for key in ('max_header_bytes', 'read_header_timeout', 'read_timeout', 'write_timeout', 'idle_timeout'):
    FACTS['F-C1-C5-' + key] = ((lambda k: lambda t: server(t).pop(k))(key), refused('C1-C5'))


def d1(change):
    """#1206 E16: `change` on the shipped template's tree without `read_timeout` (D1's transport
    key set; C12 reads keys only, so the l.46 value is not set)."""
    def apply(tree):
        transport = handlers(tree, 'reverse_proxy')[0][1]['transport']
        transport.pop('read_timeout', None)
        change(transport, tree)
    return apply


def four(transport, tree):  # C6, C7, C12 and C1-C5 fail together: the §5 line order
    transport.pop('max_conns_per_host')
    transport.update(read_timeout='15s')
    handlers(tree, 'request_body')[0][1].pop('max_size')
    server(tree).pop('read_timeout')


if T1206:  # C12 (§5): each E16 change alone, and C12 directly after C7 in the fixed line
    FACTS.update({
        'F-C12-rt-15s': (d1(lambda p, t: p.update(read_timeout='15s')), refused('C12')),
        'F-C12-keep-alive': (d1(lambda p, t: p.update(keep_alive={'enabled': False})), refused('C12')),
        'F-C12-order': (d1(four), refused('C6', 'C7', 'C12', 'C1-C5'))})


class Facts(unittest.TestCase):
    """Q5 config facts and the closed admin and logging profile (SC Q5, Verdict, P1-P3, P5;
    ST l.250-254, l.285-288), each decided by the gate alone through S-pin."""

    def pinned(self, change):
        tree = admitted_tree()
        change(tree)
        pin = Pin(scratch(self), tree)
        edge = edge_for(self, config=pin.template, launcher=pin.launch, require_ready=False)
        return edge_line(edge, pin.ready)

    def check(self, prefix):
        names = [name for name in FACTS if name.startswith(prefix)]
        lines = {name: self.pinned(FACTS[name][0]) for name in names}
        self.assertEqual((self.pinned(lambda t: None), lines), (READY, {name: FACTS[name][1] for name in names}))

    def test_f_k4(self):
        self.check('F-K4')

    def test_f_c10(self):
        self.check('F-C10')

    def test_f_c8_c6_c7_servers(self):
        for prefix in ('F-C8', 'F-C6', 'F-C7', 'F-servers'):
            with self.subTest(prefix):
                self.check(prefix)

    def test_f_c1_c5(self):
        self.check('F-C1-C5')

    def test_f_c11_h1(self):
        for prefix in ('F-C11', 'F-h1'):
            with self.subTest(prefix):
                self.check(prefix)

    def test_f_c12(self):  # #1206 E16; its `"0s"` change is E17 at `_facts` only (stated limit #1235)
        self.check('F-C12')

    def test_f_c9_normalized(self):  # F-C9 (S-exec): the launcher refuses this template (L-C9)
        edge = edge_for(self)
        control = edge_line(edge)
        args, process_state = stopped(edge)
        tree = admitted_tree()
        tree['storage']['root'] = '{env.SUBATHON_EDGE_PRIVATE}/../storage'
        pin = Pin(scratch(self), tree)
        # Fixture, not an expectation: the copy is the pinned module's own rendering, so K6 holds.
        replace_copy(edge.private, shipped(pin.root).render(pin.template.read_bytes(), edge.env))
        self.assertEqual((control, restart(edge, args[1:], process_state, gate=pin.ready)),
                         (READY, refused('C9')))


if not T1206:
    del Facts.test_f_c12


if __name__ == '__main__':
    unittest.main()
