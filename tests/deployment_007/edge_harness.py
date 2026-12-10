# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENTTEST-007 (#592) edge harness: the pinned Caddy with deploy/caddy/caddy.json
in front of a test-only observing backend, driven by raw TLS octets.

Each test class gets one disposable working directory (PKI, Caddy profile, child
stderr), one observer and one Caddy process. The observer records every request head
and body Caddy forwards, byte-exact, so rows assert what the edge returns to the client
and what it dispatches. All data is synthetic; nothing here prints request bytes.
"""
import base64
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import shutil
import socket
import ssl
import struct
import subprocess
import tempfile
import threading
import time
import unittest
from urllib.parse import unquote_to_bytes

CADDY_SHA256 = '4ef1f68c70219536b2711fd16547a79841a2dec2d6b4e56b1e3e5e9da76028e6'  # 2.10.2
CONFIG = Path(__file__).resolve().parents[2] / 'deploy' / 'caddy' / 'caddy.json'  # 593.2 Q2
LAUNCHER = CONFIG.parent / 'launch'  # `launch CADDY CONFIG`; the deployment entry point
GATE = CONFIG.parent / 'ready'  # `ready PID`, the pingback connection on stdin; exit 0 = ready
# Deployment-owner declared limit inputs (593.2 Q5): RLIMIT_NOFILE the launcher sets before
# exec, and the hard memory and thread caps. Synthetic test values; absent means closed.
DECLARED = {'SUBATHON_EDGE_NOFILE': '4096', 'SUBATHON_EDGE_MEMORY_MAX': '1073741824',
            'SUBATHON_EDGE_THREADS_MAX': '4'}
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
# #1206 tests stage T1 (bundled-edge-upstream-v1): its new and revised rows run only when the
# default-OFF CMake option SUBATHON_BUILD_DEPLOYMENT_1206_T1 sets this variable (README).
T1206 = os.environ.get('SUBATHON_DEPLOYMENT_1206_T1') == '1'
# Its §5 UPSTREAM_KEYS: the admitted upstream transport members, exactly these ten JSON keys.
UPSTREAM_KEYS = ('protocol', 'versions', 'compression', 'dial_timeout', 'response_header_timeout',
                 'read_buffer_size', 'write_buffer_size', 'max_conns_per_host', 'write_timeout',
                 'max_response_header_size')


def chain_refusal(root=None):
    """T593F2-1 (a) (case table v3, advisor 593.25): the first canonical ancestor of the work
    root (the temp dir itself included; each work dir below it is a fresh 0700 dir of this uid)
    that the shipped `ancestor_ok` refuses, or None. None too while the shipped module has no
    `ancestor_ok`: without that rule the launcher refuses no ancestor."""
    spec = importlib.util.spec_from_file_location('edge_admission_chain', CONFIG.parent / 'edge_admission.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    rule = getattr(module, 'ancestor_ok', None)
    if rule is None:
        return None
    path = Path(os.path.realpath(root or tempfile.gettempdir()))
    for directory in (path, *path.parents):
        st = os.lstat(directory)
        if not rule(st.st_uid, st.st_gid, st.st_mode, os.geteuid()):
            return directory
    return None


# Checked once per test module, before the first Edge: a refused work root fails each module's
# import with this one named message instead of a RuntimeError per launch (T593F2-1 (a)).
_REFUSED_ROOT = chain_refusal()
if _REFUSED_ROOT is not None:
    raise RuntimeError(f'deployment-007 work root refused by the launcher ancestor rule at {_REFUSED_ROOT}; '
                       'configure SUBATHON_D007_TMPDIR (case table v3, T593F2-1 (c))')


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
    # None parts (a colonless line, a head-less marker) count as empty, so a malformed
    # forward fails the row's comparison instead of raising (round 4).
    head = 2 + sum(len(name) + len(value or b'') + 4 for name, value in dispatch.fields)
    return len(dispatch.method or b'') + len(dispatch.target or b'') + 12 + head


class Dispatch:
    def __init__(self, method, target, version, fields, body, peer=None):
        self.method, self.target, self.version = method, target, version
        self.fields, self.body, self.peer = fields, body, peer


def token(canary):
    return re.compile(rb'(?<![A-Za-z0-9_-])' + re.escape(canary) + rb'(?![A-Za-z0-9_-])')


def forms(blob, canary):
    """Forms of `canary` in `blob`: raw and percent-decoded as whole tokens; base64 by the
    alignment-stable inner part for each of the three byte alignments (592.3 point 3)."""
    found = [name for name, text in (('raw', blob), ('percent', unquote_to_bytes(blob)))
             if token(canary).search(text)]
    for k in range(3):
        inner = canary[k:]
        if base64.b64encode(inner[:len(inner) // 3 * 3]) in blob:
            found.append(f'base64-{k}')
    return found


def echoes(blob, value):
    """Echo forms of a rejected input in a response: forms(), plus the complete `value`
    embedded anywhere, raw or percent-decoded, whatever bytes surround it (V592-7; the
    pre-round `value in raw` check). Only the whole value counts, never a fragment."""
    embedded = [name for name, text in (('raw-embedded', blob), ('percent-embedded', unquote_to_bytes(blob)))
                if value in text]
    return forms(blob, value) + embedded


def heads(response):
    """Field lists of every head received: each interim 1xx head, then the final head."""
    return [*response.interim_fields, response.fields]


def cors(response):
    """Every Access-Control-* field name in every head of a response, interim 1xx heads
    included (V592-9), as whole lowercase names, compared field by field."""
    return sorted(name.lower() for fields in heads(response) for name, _ in fields
                  if name.lower().startswith(b'access-control-'))


def _fields(lines):
    """(name, value) per field line; a line without a colon stays visible as (line, None)."""
    return [(p[0], p[1].strip(b' \t') if len(p) == 2 else None) for p in (r.split(b':', 1) for r in lines)]


class Observer:
    """Test-only HTTP/1.1 backend on loopback: records each forwarded request, answers 200 diag."""

    def __init__(self):
        self.listener = socket.create_server((ADDRESS, 0))
        self.port = self.listener.getsockname()[1]
        self.lock = threading.Lock()
        self.records = []
        self.pending = {}  # per connection: received bytes that have not formed a head yet
        self.connections = 0  # accepted backend connections since the last reset
        self.complete = 0  # requests received in full (head and body) since the last reset
        self.hold = False  # True: answer nothing until `release`, then reset the connection
        self.release = threading.Event()
        self.closing = False
        threading.Thread(target=self._accept, daemon=True).start()

    def reset(self):
        with self.lock:
            self.records = []
            self.pending = {}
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
        """Recorded requests, plus one empty marker per connection holding bytes that never
        formed a head (partial, bare-LF or oversized): any bytes arriving count as dispatch."""
        time.sleep(settle)
        with self.lock:
            return list(self.records) + [Dispatch(None, None, None, [], b'')
                                         for data in self.pending.values() if data]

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
        key, address, buffer = object(), peer.getpeername(), b''

        def fill(done, limit, head=False):
            nonlocal buffer
            while not done():
                chunk = peer.recv(65536) if len(buffer) <= limit else b''
                if not chunk:
                    return False
                buffer += chunk
                if head:
                    with self.lock:
                        self.pending[key] = buffer
            return True

        with peer:
            peer.settimeout(20)
            try:
                while True:
                    if not fill(lambda: b'\r\n\r\n' in buffer, HEAD_LIMIT, head=True):
                        return
                    head, buffer = buffer.split(b'\r\n\r\n', 1)
                    line, *raw_fields = head.split(b'\r\n')
                    method, target, version = (line.split(b' ', 2) + [None, None])[:3]
                    fields = _fields(raw_fields)
                    record = Dispatch(method, target, version, fields, b'', address)
                    with self.lock:
                        self.records.append(record)
                        self.pending[key] = b''
                    names = by_name(fields)
                    coding = b','.join(v or b'' for v in names.get(b'transfer-encoding', []))
                    if b'chunked' in coding.lower():
                        if not fill(lambda: b'0\r\n\r\n' in buffer, BODY_LIMIT):
                            return
                        record.body, buffer = buffer.split(b'0\r\n\r\n', 1)
                    else:
                        length = int(names.get(b'content-length', [b'0'])[0])
                        if not fill(lambda: len(buffer) >= length, BODY_LIMIT):
                            return
                        record.body, buffer = buffer[:length], buffer[length:]
                    with self.lock:
                        self.pending[key] = buffer
                    with self.lock:
                        self.complete += 1
                    if self.hold:  # S5: keep the edge mid-request, then reset (RST) the peer
                        self.release.wait(20)
                        peer.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack('ii', 1, 0))
                        return
                    peer.sendall(b'HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n'
                                 b'Content-Length: 4\r\n\r\ndiag')
            except (OSError, ValueError, TypeError):
                return


class Response:
    def __init__(self, status, interim, fields, body, raw, closed, interim_fields=(), trailing=b'',
                 line=b''):
        self.status, self.interim, self.fields = status, interim, fields
        self.body, self.raw, self.closed = body, raw, closed
        self.interim_fields = list(interim_fields)  # parsed fields of each interim 1xx head
        self.trailing = trailing  # bytes received after the declared body
        self.line = line  # status line of the complete final head; empty without one


def _parse_head(head):
    line, *rows = head.split(b'\r\n')
    parts = line.split(b' ')
    status = int(parts[1]) if len(parts) > 1 and parts[1].isdigit() else -1  # -1: unparsable
    return status, _fields(rows)


def _length(fields):
    """Response Content-Length as an int; absent, colonless or non-decimal counts as 0, so
    any bytes land in `trailing` and fail the row instead of raising (round 4)."""
    value = (by_name(fields).get(b'content-length') or [b'0'])[0]
    return int(value) if value and value.isdigit() else 0


def complete(response):
    """True when a final head was parsed and its whole declared Content-Length body arrived,
    so a reset or close inside the declared body fails the row (V592-11)."""
    return response.status is not None and len(response.body) == _length(response.fields)


def excess(response):
    """Bytes after a Content-Length framed body, in the same read or a later one (V592-10).
    A close-delimited body (no Content-Length) has no frame end, so for an ordinary refusal
    a late byte there is the recorded known limit W1 and nothing counts here (592.9)."""
    return response.trailing if b'content-length' in by_name(response.fields) else b''


class Edge:
    """The pinned Caddy started through the repository launcher; one per test class.

    `config`, `upstream` and `port` override the repository config, the observer peer
    and the listen port. With `require_ready=False` a launch that never accepts
    connections sets `ready = False` instead of raising (S6, R2). `direct=True` starts
    Caddy itself, bypassing the launcher (S1-live positive control, ruling 593.2 Q4).
    `ready` is the listener only; readiness proper is `gate()` (593.2 Q1). `omit` drops
    declared inputs from the launcher's environment (Q5 unknown facts). `caddy` passes
    another copy of the pinned binary (hash-checked here) in place of the configured one.
    Fix round 1 (case table v3): `launcher` runs another launcher (S-pin), `extra` adds or
    replaces environment entries before `omit`, `private` places SUBATHON_EDGE_PRIVATE
    elsewhere, `stdin` replaces the launcher's /dev/null stdin."""

    def __init__(self, config=CONFIG, upstream=None, port=None, require_ready=True, direct=False,
                 omit=(), caddy=None, launcher=LAUNCHER, extra=None, private=None, stdin=subprocess.DEVNULL):
        self.binary = caddy = str(caddy or os.environ.get('SUBATHON_SESSION010_CADDY', ''))
        if not caddy:
            raise RuntimeError('SUBATHON_SESSION010_CADDY is not set')  # never a skip
        with open(caddy, 'rb') as binary:
            if hashlib.sha256(binary.read()).hexdigest() != CADDY_SHA256:
                raise RuntimeError('Caddy binary is not the pinned 2.10.2 release')
        self.work = Path(os.path.realpath(tempfile.mkdtemp(prefix='deployment007-')))  # canonical (593.24 item 2)
        self.work.chmod(0o700)
        self.caddy = self.ping = None
        self.responses = []
        self.observer = Observer()
        self.pingback = socket.create_server((ADDRESS, 0))  # the consumer holds readiness
        self.private = Path(private) if private else self.work / 'private'  # created by the launcher, 0700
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
                   'SUBATHON_EDGE_UPSTREAM': upstream,
                   'SUBATHON_EDGE_PINGBACK': f'{ADDRESS}:{self.pingback.getsockname()[1]}',
                   'SUBATHON_EDGE_PRIVATE': str(self.private), **DECLARED}
            env.update(extra or {})
            self.env = env = {k: v for k, v in env.items() if k not in omit}
            self.stderr = open(self.work / 'caddy.stderr', 'wb')
            command = [caddy, 'run', '--config', str(config)] if direct else [str(launcher), caddy, str(config)]
            self.caddy = subprocess.Popen(command, env=env,
                                          cwd=self.work, stdin=stdin,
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

    def gate(self, seconds=5):
        """Readiness verdict (593.2 Q1): Caddy's pingback connection, handed to `ready PID`;
        True, False (gate exit > 0) or None (no verdict), as `verdict()` gives it (V593T-11)."""
        if self.ping is None:
            self.ping = accept_ping(self.pingback, self.caddy, seconds)
        return verdict(self.caddy.pid, self.ping, self.env)

    def copy(self):
        """The private config copy Caddy was started with, only if inside the private dir."""
        return copy_of(self.caddy.pid, self.private)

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
            response = read_response(peer)
            self.responses.append(response)  # checked for CORS fields after each row
            return response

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
        for owned in (self.ping, getattr(self, 'pingback', None)):
            if owned is not None:
                owned.close()
        self.observer.close()
        shutil.rmtree(self.work, ignore_errors=True)


def accept_ping(listener, process, seconds=5):
    """The next pingback connection, or None once `process` exits or the deadline passes."""
    listener.settimeout(0.1)
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        try:
            return listener.accept()[0]
        except socket.timeout:
            if process.poll() is not None:
                return None
    return None


def verdict(pid, connection, env):
    """True only when the gate exits 0 for `pid` with `connection` (None: /dev/null) on stdin;
    False only on a normal exit with status > 0; None when it gave no verdict: no exit in time
    (T593D-21 sweep) or death by a signal, returncode < 0 (V593T-11). None is never a refusal."""
    stdin = connection if connection is not None else subprocess.DEVNULL
    try:
        code = subprocess.run([str(GATE), str(pid)], stdin=stdin, env=env, timeout=10,
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode
    except subprocess.TimeoutExpired:
        return None
    return True if code == 0 else False if code > 0 else None


def argv(pid):
    try:
        return (Path('/proc') / str(pid) / 'cmdline').read_bytes().decode().split('\0')[:-1]
    except OSError:
        return []


def copy_of(pid, private):
    """`--config` of `pid` when it is a file directly inside `private`; never another path."""
    args = argv(pid)
    if '--config' not in args[:-1]:
        return None
    path = Path(args[args.index('--config') + 1])
    return path if path.parent == private and path.is_file() else None


def tcp_sockets(pid, state):
    """(local port, remote port) of the IPv4 and IPv6 TCP sockets `pid` owns in `state`."""
    base = Path('/proc') / str(pid)
    inodes = set()
    for fd in (base / 'fd').iterdir():
        try:
            target = os.readlink(fd)
        except FileNotFoundError:  # closed since listed (the listing's own fd too): not held
            continue  # any other error, an unreadable fd included, raises (V593T-3)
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
    # Body and trailing bytes are cut from `raw` on every exit, so a reset after the
    # final head keeps every byte already received (V592-8).
    peer.settimeout(5)
    raw, interim, interim_fields, status, fields, line = b'', [], [], None, [], b''
    start, length = 0, 0

    def more():
        nonlocal raw
        chunk = peer.recv(65536)
        raw += chunk
        return chunk

    try:
        while status is None:
            while b'\r\n\r\n' not in raw[start:]:
                if not more():
                    return Response(None, interim, [], b'', raw, True, interim_fields)
            head = raw[start:].split(b'\r\n\r\n', 1)[0]
            start += len(head) + 4
            code, parsed = _parse_head(head)
            if 100 <= code < 200:
                interim.append(code)
                interim_fields.append(parsed)
                continue
            status, fields, line = code, parsed, head.split(b'\r\n', 1)[0]
        length = _length(fields)
        while len(raw) - start < length:
            if not more():
                break
        peer.settimeout(1)
        while more():
            if len(raw) > HEAD_LIMIT + BODY_LIMIT:
                break
        closed = len(raw) <= HEAD_LIMIT + BODY_LIMIT
    except socket.timeout:
        closed = False
    except (ssl.SSLError, ConnectionError):
        closed = True
    if status is None:  # no final head: nothing counts as body
        return Response(None, interim, [], b'', raw, closed, interim_fields)
    payload = raw[start:]  # every byte after the final head (ST l.204 empty body)
    return Response(status, interim, fields, payload[:length], raw, closed, interim_fields,
                    payload[length:], line)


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
        self.edge.responses = []

    def tearDown(self):
        # AI l.413 (I16): no access-control permission on ANY path, so every response a
        # row received through Edge.send is checked, whatever the row itself compares.
        self.assertEqual([(i, cors(r)) for i, r in enumerate(self.edge.responses) if cors(r)], [])

    def forward(self, data, **kwargs):
        """Send, then return (status, [by_name(fields) of each dispatch]) for whole comparison."""
        response = self.edge.send(data, **kwargs)
        return response.status, [by_name(d.fields) for d in self.edge.observer.dispatches()]

    def refusal(self, data, **kwargs):
        """Send, then return (status, closed, dispatch count, Access-Control-* names, whole
        declared body received, bytes after a framed body). AI l.413 (I16): no
        access-control permission on ANY path, parser errors included. See complete()
        (V592-11) and excess() (V592-10, W1 limit for close-delimited bodies)."""
        response = self.edge.send(data, **kwargs)
        return (response.status, response.closed, len(self.edge.observer.dispatches()), cors(response),
                complete(response), excess(response))

    def route_refusal(self, data, *inputs, **kwargs):
        """The explicit refusal route (ST l.202-204): "static_response … close=true, empty
        body and fixed no-store headers; no request placeholder in responses". Returns
        (status, closed, dispatches, body and trailing bytes, interim 1xx, Cache-Control
        values, Access-Control-* names, echoed request target or credential, response
        fields echoing this row's own `inputs` or its request version, T592-21; whole declared
        body received, so a declared length cut by reset or EOF fails, R592-7-1)."""
        response = self.edge.send(data, **kwargs)
        echoed = [value for value in (data.split(b' ', 2)[1], Z) if forms(response.raw, value)]
        own = (*inputs, data.split(b'\r\n', 1)[0].split(b'\n', 1)[0].rsplit(b' ', 1)[-1])
        # Values: exact bytes as the row sends them (Go keeps value case). Names: a
        # case-insensitive substring, since Go canonicalizes emitted names; the only
        # exemption is the response's own `Content-Length` (C08 nominates it). T592-25.
        fields = [(name, value) for name, value in response.fields for item in own
                  if item in (value or b'') or
                  (item.lower() in name.lower() and name.lower() != b'content-length')]
        return (response.status, response.closed, len(self.edge.observer.dispatches()),
                response.body + response.trailing, response.interim,
                by_name(response.fields).get(b'cache-control'), cors(response), echoed, fields,
                complete(response))
