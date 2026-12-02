# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENTTEST-007 (#592) edge harness: the pinned Caddy with deploy/caddy/Caddyfile
in front of a test-only observing backend, driven by raw TLS octets.

Each test class gets one disposable working directory (PKI, Caddy profile, child
stderr), one observer and one Caddy process. The observer records every request head
and body Caddy forwards, byte-exact, so rows assert what the edge returns to the client
and what it dispatches. All data is synthetic; nothing here prints request bytes.
"""
import hashlib
import os
from pathlib import Path
import shutil
import socket
import ssl
import struct
import subprocess
import tempfile
import threading
import time
import unittest

CADDY_SHA256 = '4ef1f68c70219536b2711fd16547a79841a2dec2d6b4e56b1e3e5e9da76028e6'  # 2.10.2
CONFIG = Path(__file__).resolve().parents[2] / 'deploy' / 'caddy' / 'Caddyfile'
LAUNCHER = CONFIG.parent / 'launch'  # `launch CADDY CONFIG`; the deployment entry point
ADDRESS = '127.0.0.1'
HOST = 'timer.example'
TARGET = b'/api/reference/v1/timer'
Z = b'0' * 64  # synthetic all-zero account token (session-transport-v1 §5)
BEARER = b'Bearer ' + Z
COOKIE = b'__Host-subathon_session=' + Z
# Forwarded metadata the edge adds on every dispatch (ST l.172, l.174; AI r2 l.423-425).
META = {b'x-forwarded-for': [b'127.0.0.1'], b'x-forwarded-proto': [b'https'],
        b'x-forwarded-host': [HOST.encode()], b'via': [b'1.1 Caddy']}
HEAD_LIMIT = 1 << 17
BODY_LIMIT = 1 << 16


def request(*fields, method=b'GET', target=TARGET, version=b'HTTP/1.1', body=b'', eol=b'\r\n'):
    """Raw request bytes: request line, Host, then `fields` given as complete lines."""
    lines = [method + b' ' + target + b' ' + version, b'Host: ' + HOST.encode(), *fields]
    return eol.join(lines) + eol + eol + body


def by_name(fields):
    """Field list -> {lowercase name: [values in received order]}."""
    grouped = {}
    for name, value in fields:
        grouped.setdefault(name.lower(), []).append(value)
    return grouped


def expected(*pairs):
    """Expected forwarded fields: Host, the given (name, value) pairs, then META."""
    grouped = by_name([(b'Host', HOST.encode()), *pairs])
    for name, values in META.items():
        grouped.setdefault(name, []).extend(values)
    return grouped


def projection(dispatch):
    """method + target + 12 + H, with H = 2 + sum(name + value + 4) (ST l.135-136)."""
    head = 2 + sum(len(name) + len(value) + 4 for name, value in dispatch.fields)
    return len(dispatch.method) + len(dispatch.target) + 12 + head


class Dispatch:
    def __init__(self, method, target, version, fields, body, peer=None):
        self.method, self.target, self.version = method, target, version
        self.fields, self.body, self.peer = fields, body, peer


def _read_until(sock, buffer, marker, limit):
    while marker not in buffer:
        if len(buffer) > limit:
            return None
        chunk = sock.recv(65536)
        if not chunk:
            return None
        buffer += chunk
    return buffer


class Observer:
    """Test-only HTTP/1.1 backend on loopback: records each forwarded request, answers 200 diag."""

    def __init__(self):
        self.listener = socket.create_server((ADDRESS, 0))
        self.port = self.listener.getsockname()[1]
        self.lock = threading.Lock()
        self.records = []
        self.connections = 0  # accepted backend connections since the last reset
        self.complete = 0  # requests received in full (head and body) since the last reset
        self.hold = False  # True: answer nothing until `release`, then reset the connection
        self.release = threading.Event()
        self.closing = False
        threading.Thread(target=self._accept, daemon=True).start()

    def reset(self):
        with self.lock:
            self.records = []
            self.connections = 0
            self.complete = 0

    def wait_complete(self, count, seconds=5):
        """True once `count` complete requests were received; an observable state, no guess."""
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            with self.lock:
                if self.complete >= count:
                    return True
            time.sleep(0.02)
        return False

    def dispatches(self, settle=0.3):
        time.sleep(settle)
        with self.lock:
            return list(self.records)

    def close(self):
        self.closing = True
        self.listener.close()

    def _accept(self):
        while not self.closing:
            try:
                peer, _ = self.listener.accept()
            except OSError:
                return
            with self.lock:
                self.connections += 1
            threading.Thread(target=self._serve, args=(peer,), daemon=True).start()

    def _serve(self, peer):
        buffer = b''
        address = peer.getpeername()
        with peer:
            peer.settimeout(20)
            try:
                while True:
                    buffer = _read_until(peer, buffer, b'\r\n\r\n', HEAD_LIMIT)
                    if buffer is None:
                        return
                    head, buffer = buffer.split(b'\r\n\r\n', 1)
                    line, *raw_fields = head.split(b'\r\n')
                    method, target, version = line.split(b' ', 2)
                    fields = [tuple(part.strip(b' \t') if i else part for i, part in
                                    enumerate(raw.split(b':', 1))) for raw in raw_fields]
                    record = Dispatch(method, target, version, fields, b'', address)
                    with self.lock:
                        self.records.append(record)
                    names = by_name(fields)
                    if b'chunked' in b','.join(names.get(b'transfer-encoding', [])).lower():
                        buffer = _read_until(peer, buffer, b'0\r\n\r\n', BODY_LIMIT)
                        if buffer is None:
                            return
                        record.body, buffer = buffer.split(b'0\r\n\r\n', 1)
                    else:
                        length = int(names.get(b'content-length', [b'0'])[0])
                        while len(buffer) < length:
                            chunk = peer.recv(65536)
                            if not chunk:
                                return
                            buffer += chunk
                        record.body, buffer = buffer[:length], buffer[length:]
                    with self.lock:
                        self.complete += 1
                    if self.hold:  # S5: keep the edge mid-request, then reset (RST) the peer
                        self.release.wait(20)
                        peer.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack('ii', 1, 0))
                        return
                    peer.sendall(b'HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n'
                                 b'Content-Length: 4\r\n\r\ndiag')
            except (OSError, ValueError):
                return


class Response:
    def __init__(self, status, interim, fields, body, raw, closed):
        self.status, self.interim, self.fields = status, interim, fields
        self.body, self.raw, self.closed = body, raw, closed


def _parse_head(head):
    line, *rows = head.split(b'\r\n')
    status = int(line.split(b' ')[1])
    return status, [tuple(part.strip() for part in row.split(b':', 1)) for row in rows]


class Edge:
    """The pinned Caddy started through the repository launcher; one per test class.

    `config`, `upstream` and `port` override the repository config, the observer peer
    and the listen port. With `require_ready=False` a launch that never accepts
    connections sets `ready = False` instead of raising (S6, R2)."""

    def __init__(self, config=CONFIG, upstream=None, port=None, require_ready=True):
        caddy = os.environ.get('SUBATHON_SESSION010_CADDY', '')
        if not caddy:
            raise RuntimeError('SUBATHON_SESSION010_CADDY is not set')  # never a skip
        with open(caddy, 'rb') as binary:
            if hashlib.sha256(binary.read()).hexdigest() != CADDY_SHA256:
                raise RuntimeError('Caddy binary is not the pinned 2.10.2 release')
        self.work = Path(tempfile.mkdtemp(prefix='deployment007-'))
        self.work.chmod(0o700)
        self.caddy = None
        self.observer = Observer()
        try:
            self._pki()
            self.port = port or self._free_port()
            upstream = upstream or f'{ADDRESS}:{self.observer.port}'
            env = {'PATH': '/usr/bin:/bin', 'LC_ALL': 'C', 'TMPDIR': str(self.work),
                   'HOME': str(self.work / 'home'), 'XDG_DATA_HOME': str(self.work / 'data'),
                   'XDG_CONFIG_HOME': str(self.work / 'config'),
                   'SUBATHON_EDGE_BIND': ADDRESS, 'SUBATHON_EDGE_PORT': str(self.port),
                   'SUBATHON_EDGE_AUTHORITY': HOST,
                   'SUBATHON_EDGE_CERT': str(self.work / 'leaf.crt.pem'),
                   'SUBATHON_EDGE_KEY': str(self.work / 'leaf.key.pem'),
                   'SUBATHON_EDGE_UPSTREAM': upstream}
            self.stderr = open(self.work / 'caddy.stderr', 'wb')
            self.caddy = subprocess.Popen([str(LAUNCHER), caddy, str(config)], env=env,
                                          cwd=self.work, stdin=subprocess.DEVNULL,
                                          stdout=self.stderr, stderr=self.stderr)
            self.ready = self._await_listener()
            if require_ready and not self.ready:
                raise RuntimeError('Caddy listener not ready')
        except BaseException:
            self.close()
            raise

    def _pki(self):
        env = {'PATH': '/usr/bin:/bin', 'LC_ALL': 'C', 'OPENSSL_CONF': '/dev/null'}
        (self.work / 'leaf.ext').write_text(f'subjectAltName=DNS:{HOST}\nextendedKeyUsage=serverAuth\n')
        for args in (['req', '-x509', '-newkey', 'ed25519', '-noenc', '-subj', '/CN=Deployment 007 CA',
                      '-days', '2', '-addext', 'basicConstraints=critical,CA:TRUE',
                      '-addext', 'keyUsage=critical,keyCertSign,cRLSign',
                      '-keyout', 'ca.key.pem', '-out', 'ca.crt.pem'],
                     ['req', '-new', '-newkey', 'ed25519', '-noenc', '-subj', '/CN=' + HOST,
                      '-keyout', 'leaf.key.pem', '-out', 'leaf.csr.pem'],
                     ['x509', '-req', '-in', 'leaf.csr.pem', '-CA', 'ca.crt.pem', '-CAkey', 'ca.key.pem',
                      '-set_serial', '1', '-days', '1', '-extfile', 'leaf.ext', '-out', 'leaf.crt.pem']):
            subprocess.run(['/usr/bin/openssl', *args], env=env, cwd=self.work, check=True,
                           stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, timeout=10)

    @staticmethod
    def _free_port():
        with socket.socket() as probe:
            probe.bind((ADDRESS, 0))
            return probe.getsockname()[1]

    def _await_listener(self):
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline and self.caddy.poll() is None:
            try:
                socket.create_connection((ADDRESS, self.port), timeout=1).close()
                return True
            except OSError:
                time.sleep(0.05)
        return False

    def context(self, alpn=('http/1.1',)):
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        context.load_verify_locations(cafile=self.work / 'ca.crt.pem')
        context.set_alpn_protocols(list(alpn))
        return context

    def connect(self, alpn=('http/1.1',)):
        raw = socket.create_connection((ADDRESS, self.port), timeout=5)
        return self.context(alpn).wrap_socket(raw, server_hostname=HOST)

    def send(self, data, pieces=1, delay=0.0):
        """Send raw octets over one TLS 1.3 / http/1.1 connection; read one final response."""
        with self.connect() as peer:
            size = -(-len(data) // pieces)
            try:
                for offset in range(0, len(data), size):
                    peer.sendall(data[offset:offset + size])
                    time.sleep(delay)
            except (ssl.SSLError, OSError):
                pass  # the edge may answer and close before all octets are sent
            return read_response(peer)

    def listening_ports(self):
        """TCP ports the Caddy process listens on."""
        return {local for local, _ in tcp_sockets(self.caddy.pid, '0A')}

    def udp_listening(self):
        """True when the Caddy process owns a UDP socket on the edge port (HTTP/3)."""
        base = Path('/proc') / str(self.caddy.pid)
        inodes = {os.readlink(fd)[8:-1] for fd in (base / 'fd').iterdir()
                  if os.readlink(fd).startswith('socket:[')}
        for table in ('net/udp', 'net/udp6'):
            for line in (base / table).read_text().splitlines()[1:]:
                fields = line.split()
                if fields[9] in inodes and int(fields[1].split(':')[1], 16) == self.port:
                    return True
        return False

    def close(self):
        if self.caddy is not None and self.caddy.poll() is None:
            self.caddy.terminate()
            try:
                self.caddy.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.caddy.kill()
                self.caddy.wait(timeout=5)
        if getattr(self, 'stderr', None) is not None:
            self.stderr.close()
        self.observer.close()
        shutil.rmtree(self.work, ignore_errors=True)


def tcp_sockets(pid, state):
    """(local port, remote port) of the IPv4 and IPv6 TCP sockets `pid` owns in `state`."""
    base = Path('/proc') / str(pid)
    inodes = set()
    for fd in (base / 'fd').iterdir():
        try:
            target = os.readlink(fd)
        except OSError:
            continue
        if target.startswith('socket:['):
            inodes.add(target[8:-1])
    found = []
    for table in ('net/tcp', 'net/tcp6'):
        for line in (base / table).read_text().splitlines()[1:]:
            fields = line.split()
            if fields[9] in inodes and fields[3] == state:
                found.append((int(fields[1].split(':')[1], 16), int(fields[2].split(':')[1], 16)))
    return found


def read_response(peer):
    """One final response (after any 1xx), its raw bytes and whether the peer then closed."""
    # `closed` is True only on an observed EOF or reset, never on silence (V592-1).
    # `raw` keeps every byte received, read on to EOF after the response (V592-4).
    peer.settimeout(5)
    raw, interim, status, fields, body = b'', [], None, [], b''
    trailing, mark = b'', None

    def more():
        nonlocal raw
        chunk = peer.recv(65536)
        raw += chunk
        return chunk

    try:
        start = 0
        while status is None:
            while b'\r\n\r\n' not in raw[start:]:
                if not more():
                    return Response(None, interim, [], b'', raw, True)
            head, rest = raw[start:].split(b'\r\n\r\n', 1)
            code, parsed = _parse_head(head)
            if 100 <= code < 200:
                interim.append(code)
                start = len(raw) - len(rest)
                continue
            status, fields = code, parsed
        length = int(by_name(fields).get(b'content-length', [b'0'])[0])
        while len(rest) < length:
            chunk = more()
            if not chunk:
                break
            rest += chunk
        body, mark = rest[:length], len(raw)
        trailing = rest[length:]  # bytes after the parsed response (ST l.204 empty body)
        peer.settimeout(1)
        while more():
            if len(raw) > HEAD_LIMIT + BODY_LIMIT:
                break
        closed = len(raw) <= HEAD_LIMIT + BODY_LIMIT
    except socket.timeout:
        closed = False
    except (ssl.SSLError, ConnectionError):
        closed = True
    response = Response(status, interim, fields, body, raw, closed)
    response.trailing = trailing + raw[mark:] if mark is not None else b''
    return response


class EdgeCase(unittest.TestCase):
    """Base class: one Edge per class; observer records reset before each row."""

    @classmethod
    def setUpClass(cls):
        cls.edge = Edge()

    @classmethod
    def tearDownClass(cls):
        cls.edge.close()

    def setUp(self):
        self.edge.observer.reset()

    def forward(self, data, **kwargs):
        """Send, then return (status, [by_name(fields) of each dispatch]) for whole comparison."""
        response = self.edge.send(data, **kwargs)
        return response.status, [by_name(d.fields) for d in self.edge.observer.dispatches()]

    def refusal(self, data, **kwargs):
        """Send, then return (status, closed, dispatch count)."""
        response = self.edge.send(data, **kwargs)
        return response.status, response.closed, len(self.edge.observer.dispatches())

    def route_refusal(self, data, **kwargs):
        """refusal() plus every byte after the parsed response: the explicit Caddy refusal
        route has an empty body (ST l.204), so a refused route row expects b''."""
        response = self.edge.send(data, **kwargs)
        return (response.status, response.closed, len(self.edge.observer.dispatches()),
                response.trailing)
