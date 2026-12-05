# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENT-007 (#593) readiness rows under advisor ruling 593.2 and the G8-a source check
at Caddy 551f793 (build/evidence/593/plan/g8a-source-check-551f793.md, "SC" below).

G8-a mechanism C+ (Q1): the launcher copies the admitted JSON into an owned 0700 private
dir, makes the copy read-only, checks its sha256 and execs `caddy run --config <copy>.json
--pingback 127.0.0.1:<port>`. Readiness is the gate's verdict on that pingback (AI
l.331-333, 592.3), never the listener: the consumer (here the harness) holds it. Each
negative row carries the class's admitted positive control in its own comparison.
Conjunct table: build/evidence/593/tests/fix-r4/gate-table.md. Limit (593.4): every
unprivileged change to the copy moves its ctime (fix-r3/ctime-probe.log), so the gate's
pingback-time re-hash cannot be separated from its launch-time digest or from ctime without
privilege; G8a-5 isolates the digest against the admitted template instead (V593T-1).
Reading 593.5: admission by content (SC check 5). The scratch-copy controls give the launcher
the admitted bytes at another path and expect ready: CONFIG names where the bytes come from.
Reading 593.7: a launched negative counts only with a witness, the gate's verdict on Caddy's
own pingback or a logged launcher refusal before exec (`witnessed`); never-ready alone is not one.
Reading 593.10: the launcher witness also needs proof that the pinned Caddy was never exec'd (`Exec`)."""
import ctypes
import hashlib
import json
import os
from pathlib import Path
import resource
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import unittest

from edge_harness import (ADDRESS, BEARER, CONFIG, DECLARED, HOST, Edge, accept_ping, argv, by_name,
                          expected, request, tcp_sockets, verdict)

RLIMITS = [getattr(resource, name) for name in dir(resource) if name.startswith('RLIMIT_')]

REVISION = '551f793700fe1550845c824470b623fd1aa03d36'  # ST l.158; 593.2 Q6
CLOSED_ADMIN = {'disabled': True, 'config': {'persist': False}}  # SC "Verdict"
DISCARD = {'writer': {'output': 'discard'}}  # ST l.285-287
# Config-sourced Q5 facts (SC Q5 table; ST l.251-255), each removable from the template.
FACTS = ('max_header_bytes', 'read_header_timeout', 'read_timeout', 'write_timeout', 'idle_timeout',
         'max_conns_per_host', 'max_size', 'session_tickets', 'storage', 'logging')
GRACE = 1234567891  # ns: the http app's shutdown `grace_period` in G8a-5, a value no fact covers


def limits(pid):
    """/proc/<pid>/limits: name -> (soft, hard), as whole tokens."""
    with open(f'/proc/{pid}/limits') as table:
        rows = table.read().splitlines()[1:]
    return {row[:26].strip(): tuple(row[26:].split()[:2]) for row in rows}


def loaded(edge):
    """The parsed private copy, or None when Caddy was not started with one."""
    path = edge.copy()
    return json.loads(path.read_bytes()) if path else None


def walk(node, path=()):
    """(path, value) for every scalar and every object in a JSON tree."""
    yield path, node
    items = node.items() if isinstance(node, dict) else enumerate(node) if isinstance(node, list) else ()
    for key, value in items:
        yield from walk(value, (*path, key))


def state(path):
    """Identity of a file as the gate must re-check it at pingback (SC "Copy changed")."""
    st = path.stat()
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    return st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns, st.st_ctime_ns, digest


def direct(edge, args, process_state, sink=subprocess.DEVNULL, executable=None, name=None):
    """Start Caddy itself with `args` and the stopped Caddy's exact environ, rlimits and cwd
    (T593D-1), so argv, or a named rlimit or sink, is the only difference; the gate's verdict
    on its pingback, or None when it never pinged (V593T-3: a refusal is False, and only a gate
    exit > 0 gives it; a gate killed by a signal or out of time is None, V593T-11). `executable`
    runs another program under Caddy's exact argv (SC check 2); `name` replaces argv[0] (593.7 (d))."""
    environ, rlimits, cwd = process_state

    def apply_rlimits():
        for kind, value in rlimits.items():
            resource.setrlimit(kind, value)
    process = subprocess.Popen([name or os.environ['SUBATHON_SESSION010_CADDY'], *args], env=environ, cwd=cwd,
                               stdin=subprocess.DEVNULL, stdout=sink, stderr=sink,
                               preexec_fn=apply_rlimits, executable=executable)
    try:
        connection = accept_ping(edge.pingback, process) if '--pingback' in args else None
        result = None if connection is None else verdict(process.pid, connection, edge.env)
        if connection is not None:
            connection.close()
        return result
    finally:
        process.terminate()
        process.wait(timeout=10)


def drop(node, key):
    """Remove `key` from every object of a JSON tree; how many objects held it."""
    if isinstance(node, dict):
        held = node.pop(key, drop) is not drop
        return held + sum(drop(value, key) for value in node.values())
    return sum(drop(value, key) for value in node) if isinstance(node, list) else 0


def places(config, value):
    """Key paths (list indices and the server name left out) at which `value` occurs."""
    found = []
    for path, node in walk(config):
        keys = [key for key in path if isinstance(key, str)]
        if node == value:
            found.append(tuple(keys[:3] + keys[4:] if keys[:3] == ['apps', 'http', 'servers'] else keys))
    return found


def stopped(edge):
    """The exec'd Caddy's argv and (environ, rlimits, cwd), read from /proc before it stops;
    its private dir and the pingback listener stay."""
    pid = edge.caddy.pid
    args = argv(pid)
    raw = Path(f'/proc/{pid}/environ').read_bytes().split(b'\0')
    environ = dict(entry.decode().split('=', 1) for entry in raw if entry)
    process_state = (environ, {kind: resource.prlimit(pid, kind) for kind in RLIMITS},
                     os.readlink(f'/proc/{pid}/cwd'))
    edge.caddy.terminate()
    edge.caddy.wait(timeout=10)
    return args, process_state


class Exec:
    """No-start proof for one launch (T593D-21, 593.10): a private copy of the pinned Caddy, hash-checked
    by Edge, under an unprivileged fanotify mark (ctypes; Linux >= 5.13 needs FAN_REPORT_FID) for
    FAN_OPEN_EXEC alone. execve queues that event during its open, before the program runs; a read or
    hashing open queues nothing (fix-r7/probes.md). `seal()` then holds the copy open for writing, so
    no later exec of it can start (ETXTBSY) and `seen()` read after it is final. `identity` is the marked
    inode's (st_dev, st_ino); the seal counts only on a descriptor of that inode (V593T-12)."""
    LIBC = ctypes.CDLL(None, use_errno=True)
    LIBC.fanotify_mark.argtypes = (ctypes.c_int, ctypes.c_uint, ctypes.c_uint64, ctypes.c_int, ctypes.c_char_p)
    OPEN_EXEC, OVERFLOW = 0x1000, 0x4000  # FAN_OPEN_EXEC, FAN_Q_OVERFLOW (fail closed)

    def __init__(self, directory):
        self.path, self.held, self.execs = Path(directory) / 'caddy', None, 0
        shutil.copy2(os.environ['SUBATHON_SESSION010_CADDY'], self.path)
        self.path.chmod(0o700)  # owner-writable, so `seal()` can hold it
        # The copy's identity is read before the mark, from the descriptor the mark is then made
        # through (dirfd, NULL path), so the recorded pair is the marked inode (V593T-12).
        probe = os.open(self.path, os.O_RDONLY | os.O_NOFOLLOW)
        try:
            self.identity = inode(probe)
            self.fd = self.LIBC.fanotify_init(0x1 | 0x2 | 0x200, os.O_RDONLY)  # CLOEXEC, NONBLOCK, REPORT_FID
            if self.fd < 0 or self.LIBC.fanotify_mark(self.fd, 0x1, self.OPEN_EXEC, probe, None) < 0:
                raise OSError(ctypes.get_errno(), 'fanotify exec mark')  # never a skip
        finally:
            os.close(probe)

    def seen(self):
        """True once any exec of the copy (or a lost event) was queued since the mark."""
        while True:
            try:
                data = os.read(self.fd, 4096)
            except BlockingIOError:
                return self.execs > 0
            at = 0
            while at < len(data):
                length, mask = struct.unpack_from('=I4xQ', data, at)
                self.execs += bool(mask & (self.OPEN_EXEC | self.OVERFLOW))
                at += length

    def seal(self):
        """True when the marked inode itself is now held open for writing: nothing executes it, now or
        later. False (no witness, never a refusal) when the path cannot be opened for writing (ETXTBSY: an
        exec of the copy is still being torn down; ENOENT: the path is gone) or now names another inode,
        whose seal would not stop an exec of the marked one (V593T-12)."""
        if self.held is None:
            try:
                fd = os.open(self.path, os.O_WRONLY)
            except OSError:
                return False
            if inode(fd) != self.identity:
                os.close(fd)
                return False
            self.held = fd
        return True

    def close(self):
        for fd in (self.fd, self.held):
            if fd is not None and fd >= 0:
                os.close(fd)


def inode(file):
    """(st_dev, st_ino) of an open descriptor or a path (followed)."""
    st = os.fstat(file) if isinstance(file, int) else os.stat(file)
    return st.st_dev, st.st_ino


def witnessed(edge):
    """The launched edge's outcome with its witness (593.7 (b), (c); 593.10): 'ready' or 'gate' is the
    gate's verdict on a pingback held by the exec'd pinned Caddy itself (its exe is the given binary by
    path and by inode); 'launcher' is a refusal before exec: the launcher exited normally with status > 0
    (a signal death or no exit is no refusal, V593T-11), no listener came up, it wrote to its own stderr,
    and its `Exec` watch proves the pinned Caddy was never exec'd (an exec'd Caddy's output goes to /dev/null: ST
    l.290-292, enforced by test_output_reaches_the_named_sink_only; SC Q5 "Output"). Only a watched
    edge can give 'launcher', and on it 'ready' or 'gate' also needs the exec seen (positive control).
    None when nothing positive was seen: an absent pingback or a gate without a verdict is no refusal."""
    watch = getattr(edge, 'watch', None)
    if edge.ping is None:
        edge.ping = accept_ping(edge.pingback, edge.caddy)
    pid, ping = edge.caddy.pid, edge.ping
    try:
        if ping is not None:
            own = (ping.getpeername()[1], edge.pingback.getsockname()[1]) in tcp_sockets(pid, '01')
            given = watch.identity if watch is not None else inode(edge.binary)
            pinned = (os.readlink(f'/proc/{pid}/exe') == os.path.realpath(edge.binary)
                      and inode(f'/proc/{pid}/exe') == given)  # the exe's own inode (V593T-12 sweep)
            started = watch is None or watch.seen()
            return None if not (own and pinned and started) else {True: 'ready', False: 'gate'}.get(
                verdict(pid, ping, edge.env))
    except OSError:  # Caddy gone before its socket and exe were read: no witness
        return None
    logged = (edge.work / 'caddy.stderr').stat().st_size > 0
    code = edge.caddy.poll()  # Popen: < 0 is death by that signal, None still running (V593T-11)
    refused = code is not None and code > 0 and not edge.ready and logged
    return 'launcher' if refused and watch is not None and watch.seal() and not watch.seen() else None


def variant(directory, name, config):
    path = Path(directory) / name
    path.write_text(json.dumps(config))
    return path


class Admitted(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.edge = Edge()
        cls.ready = cls.edge.gate()

    @classmethod
    def tearDownClass(cls):
        cls.edge.close()

    def scratch(self):  # scratch-copy controls: reading 593.5, admission by content (SC check 5)
        directory = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, directory, True)
        return directory

    def launched(self, watched=False, **kwargs):
        """A launched edge. `watched` launches a private copy of the pinned Caddy under an `Exec`
        watch (`edge.watch`); every launched negative is watched, since only a watched edge can
        give 'launcher' (593.10)."""
        watch = None
        if watched:
            watch = Exec(self.scratch())
            self.addCleanup(watch.close)
        edge = Edge(require_ready=False, caddy=watch and watch.path, **kwargs)
        edge.watch = watch
        self.addCleanup(edge.close)
        return edge

    def gated(self, watched=False, **kwargs):
        """A launched edge and its outcome: True ready, False a witnessed refusal, None no witness."""
        edge = self.launched(watched, **kwargs)
        return edge, {'ready': True, 'gate': False, 'launcher': False}.get(witnessed(edge))

    def test_g8a1_ready_for_the_verified_copy(self):  # SC row G8a-1 (positive control)
        edge, pid = self.edge, self.edge.caddy.pid
        path = edge.copy()
        mode = lambda p: oct(p.stat().st_mode & 0o777) if p and p.exists() else None
        pair = (edge.ping.getpeername()[1], edge.pingback.getsockname()[1]) if edge.ping else None
        pinged = pair in tcp_sockets(pid, '01')  # the pingback socket, both ports, is Caddy's own
        caddy = os.environ['SUBATHON_SESSION010_CADDY']  # the path the launcher was given: argv[0] (593.7 (d))
        # Positive control of the no-start proof (593.10 (i)): the same launch from a watched copy is
        # ready, and its watch saw the exec of that copy.
        watched, ready = self.gated(watched=True)
        self.assertEqual((self.ready, pinged, argv(pid), mode(edge.private), mode(path),
                          (loaded(edge) or {}).get('admin'), ready, watched.watch.seen(), argv(watched.caddy.pid)[:1]),
                         (True, True, [caddy, 'run', '--config', str(path), '--pingback', edge.env['SUBATHON_EDGE_PINGBACK']],
                          '0o700', '0o400', CLOSED_ADMIN, True, True, [str(watched.watch.path)]))

    def test_exec_started_pid_is_caddy(self):  # T592-11: exec, no wrapper process
        pid = self.edge.caddy.pid
        parent = int(Path(f'/proc/{pid}/stat').read_text().rsplit(')', 1)[1].split()[1])
        self.assertEqual((os.readlink(f'/proc/{pid}/exe'), parent),
                         (os.path.realpath(os.environ['SUBATHON_SESSION010_CADDY']), os.getpid()))

    def test_output_reaches_the_named_sink_only(self):  # ST l.285-292
        pid = self.edge.caddy.pid
        targets = {fd: os.readlink(f'/proc/{pid}/fd/{fd}') for fd in os.listdir(f'/proc/{pid}/fd')}
        # Sinks only (ST l.288-293): Go 1.25 keeps its cgroup `cpu.max` open read-only, so only
        # fds open for writing (O_WRONLY or O_RDWR in fdinfo `flags`) are compared.
        flags = lambda fd: Path(f'/proc/{pid}/fdinfo/{fd}').read_text().split('flags:')[1].split()[0]
        files = sorted({target for fd, target in targets.items()
                        if target.startswith('/') and int(flags(fd), 8) & 3 != 0})
        config = loaded(self.edge) or {}
        servers = config.get('apps', {}).get('http', {}).get('servers', {})
        self.assertEqual((targets.get('1'), targets.get('2'), files, config.get('logging'),
                          [name for name, server in servers.items() if 'logs' in server]),
                         ('/dev/null', '/dev/null', ['/dev/null'], {'sink': DISCARD, 'logs': {'default': DISCARD}}, []))

    def test_q2_per_install_values_inside_copy(self):  # 593.2 Q2; SC "gate verifies" 5
        path = self.edge.copy()
        text = path.read_bytes() if path else b''
        config = json.loads(text) if path else None
        # Keys included (V593T-5): the raw bytes, then every decoded key and value.
        strings = [s for p, value in walk(config) for s in (*p, value) if isinstance(s, str)]
        leaks = ['raw'] * (b'{env.' in text) + [s for s in strings if '{env.' in s]
        server, files = ('apps', 'http', 'servers'), ('apps', 'tls', 'certificates', 'load_files')
        wanted = ((HOST, ('routes', 'match', 'host')),  # at any depth of the route tree (T593D-12)
                  (f'{ADDRESS}:{self.edge.port}', server + ('listen',)),
                  (f'{ADDRESS}:{self.edge.observer.port}', ('handle', 'upstreams', 'dial')),
                  (str(self.edge.work / 'leaf.crt.pem'), files + ('certificate',)),
                  (str(self.edge.work / 'leaf.key.pem'), files + ('key',)))
        misplaced = [value for value, tail in wanted
                     if not any(p[-len(tail):] == tail for p in places(config, value))]
        hosts = [p for p in places(config, HOST) if p[:3] == server and p[-3:] == wanted[0][1]]
        self.assertEqual((config is not None, leaks, misplaced, len(hosts)), (True, [], [], 1))

    def test_q5_launcher_limits(self):  # ST l.255; SC Q5: fds and core dumps from the launcher
        found = limits(self.edge.caddy.pid)
        nofile = DECLARED['SUBATHON_EDGE_NOFILE']
        self.assertEqual((found.get('Max open files'), found.get('Max core file size')),
                         ((nofile, nofile), ('0', '0')))

    def test_q5_config_limit_facts(self):  # ST l.251-255; SC Q5 config sources
        config = loaded(self.edge) or {}
        servers = config.get('apps', {}).get('http', {}).get('servers', {})
        missing = [(name, key) for name, server in servers.items()
                   for key in ('max_header_bytes', 'read_header_timeout', 'read_timeout', 'write_timeout',
                               'idle_timeout') if not server.get(key)]
        proxies = [node for _, node in walk(config)
                   if isinstance(node, dict) and node.get('handler') == 'reverse_proxy']
        missing += [('reverse_proxy', 'max_conns_per_host') for node in proxies
                    if not node.get('transport', {}).get('max_conns_per_host')]
        bodies = [node for _, node in walk(config)
                  if isinstance(node, dict) and node.get('handler') == 'request_body']
        missing += [] if any(node.get('max_size') for node in bodies) else [('request_body', 'max_size')]
        missing += [] if 'session_tickets' in config.get('apps', {}).get('tls', {}) else [('tls', 'session_tickets')]
        root = config.get('storage', {}).get('root', '')
        missing += [] if root.startswith(str(self.edge.private) + '/') else [('storage', 'root')]
        self.assertEqual((bool(servers), len(proxies) > 0, missing), (True, True, []))

    def test_q5_unknown_fact_keeps_readiness_closed(self):  # ST l.255 "unknown ... closed"
        verdicts = {name: self.gated(True, omit=(name,))[1] for name in DECLARED}
        self.assertEqual((self.ready, verdicts), (True, {name: False for name in DECLARED}))

    def test_q5_config_fact_removed_keeps_readiness_closed(self):  # V593T-2; ST l.251-255
        directory = Path(self.scratch())
        watched, control = self.gated(True, config=Path(shutil.copy(CONFIG, directory / 'admitted.json')))
        verdicts = {}
        for key in FACTS:  # one launch per fact, that key removed wherever the template has it
            config = json.loads(CONFIG.read_text())
            removed = drop(config, key)
            verdicts[key] = (removed > 0, self.gated(True, config=variant(directory, key + '.json', config))[1])
        # C11: `disable` swapped for no certificates and no redirects, so no ACME or port-80 listener
        # starts (probe fix-r4/c11-probe-variant.log: no outbound contact; T593D-14).
        config = json.loads(CONFIG.read_text())
        servers = config.get('apps', {}).get('http', {}).get('servers', {}).values()
        swapped = [s.update(automatic_https={'disable_certificates': True, 'disable_redirects': True})
                   for s in servers if s.get('automatic_https') == {'disable': True}]
        verdicts['automatic_https'] = (len(swapped) > 0,
                                       self.gated(True, config=variant(directory, 'auto.json', config))[1])
        self.assertEqual((self.ready, control, watched.watch.seen(), verdicts),
                         (True, True, True, {key: (True, False) for key in (*FACTS, 'automatic_https')}))

    def test_q5_launcher_facts_decide(self):  # SC Q5 NOFILE, core and output, each alone
        edge, ready = self.gated()
        args, (environ, rlimits, cwd) = stopped(edge)
        n = int(DECLARED['SUBATHON_EDGE_NOFILE'])
        with open(edge.work / 'output', 'wb') as sink:
            verdicts = {name: direct(edge, args[1:], (environ, {**rlimits, **change}, cwd),
                                     sink if name == 'output' else subprocess.DEVNULL)
                        for name, change in (('nofile', {resource.RLIMIT_NOFILE: (n - 1, n - 1)}),
                                             ('core', {resource.RLIMIT_CORE: (1 << 20, 1 << 20)}),
                                             ('output', {}))}
        self.assertEqual((ready, verdicts), (True, {'nofile': False, 'core': False, 'output': False}))

    def test_g8a5_admitted_digest_decides(self):  # V593T-1, V593T-6; SC "gate verifies" 4-5; 593.7
        # One value Caddy reads and no fact, per-install value or argv covers: the http app's
        # `grace_period` (Caddy 551f793 modules/caddyhttp/app.go l.125, used by Stop l.685-687).
        # Every conforming renderer carries it, so the rendered bytes differ however they are made.
        # Witness (593.7 (b), (c)): the gate's refusal of Caddy's own pingback, with the copy's
        # inode, size, mtime and ctime unchanged across it, or a logged launcher refusal before exec
        # with the pinned Caddy never exec'd (593.10). Both launches are watched: the control's watch
        # must see its exec (positive control), the variant's must see one exactly on the gate branch.
        directory = Path(self.scratch())
        watched, control = self.gated(True, config=Path(shutil.copy(CONFIG, directory / 'admitted.json')))
        config = json.loads(CONFIG.read_text())
        http = config.setdefault('apps', {}).setdefault('http', {})
        old, http['grace_period'] = http.get('grace_period'), GRACE
        edge = self.launched(True, config=variant(directory, 'variant.json', config))
        path = edge.copy()
        before = state(path)[:5] if path else None
        kind = witnessed(edge)
        kept = path is not None and state(path)[:5] == before
        self.assertIn((self.ready, control, watched.watch.seen(), old != GRACE, kind, kept, edge.watch.seen()),
                      [(True, True, True, True, 'gate', True, True), (True, True, True, True, 'launcher', False, False)])

    def test_g8a6_process_identity_decides(self):  # SC "gate verifies" 2 and 6 (T593D-10)
        edge, ready = self.gated()
        args, (environ, rlimits, cwd) = stopped(edge)
        host, port = edge.env['SUBATHON_EDGE_PINGBACK'].rsplit(':', 1)
        # Impostor: python3 under Caddy's exact argv runs ./run, which holds the pingback.
        (Path(cwd) / 'run').write_text(f'import socket, time\n'
                                       f's = socket.create_connection(({host!r}, {port}))\ntime.sleep(30)\n')
        name = 'SUBATHON_EDGE_MEMORY_MAX'  # read by no other check, so only check 6 sees it
        starts = {'pinned': (environ, None), 'impostor': (environ, sys.executable),
                  'extra': ({**environ, 'GOMAXPROCS': '64'}, None),
                  'removed': ({k: v for k, v in environ.items() if k != name}, None),
                  'changed': ({**environ, name: '2147483648'}, None)}
        verdicts = {key: direct(edge, args[1:], (env, rlimits, cwd), executable=program)
                    for key, (env, program) in starts.items()}
        self.assertEqual((ready, environ.get(name), verdicts),
                         (True, DECLARED[name], {'pinned': True, 'impostor': False, 'extra': False,
                                                 'removed': False, 'changed': False}))

    def test_g8a2_direct_start_with_variant(self):  # SC row G8a-2
        edge, ready = self.gated()
        args, process_state = stopped(edge)
        plain = {'admin': {'disabled': True}, 'apps': {'http': {'servers': {'srv0': {
            'listen': [f'{ADDRESS}:{edge.port}'], 'automatic_https': {'disable': True},
            'routes': [{'handle': [{'handler': 'reverse_proxy',
                                    'upstreams': [{'dial': f'{ADDRESS}:{edge.observer.port}'}]}]}]}}}}}
        if '--config' in args:
            args[args.index('--config') + 1] = str(variant(edge.work, 'variant.json', plain))
        self.assertEqual((ready, direct(edge, args[1:], process_state)), (True, False))

    def test_g8a3a_copy_changed_after_check(self):  # SC row G8a-3a
        results = {}
        for change in ('rewritten-and-restored', 'replaced', 'dir-opened'):
            edge, before = self.gated()
            path, after = edge.copy(), None
            if path:
                data, st = path.read_bytes(), path.stat()
                if change == 'replaced':  # same bytes, new inode
                    spare = path.with_name('spare')
                    spare.write_bytes(data)
                    spare.chmod(0o400)
                    os.replace(spare, path)
                elif change == 'dir-opened':  # the copy untouched; only the private dir's mode
                    edge.private.chmod(0o750)
                else:  # same inode, bytes and mtime; only ctime moves
                    path.chmod(0o600)
                    path.write_bytes(data)
                    path.chmod(0o400)
                    os.utime(path, ns=(st.st_atime_ns, st.st_mtime_ns))
                after = edge.gate()
            results[change] = (before, after)
        self.assertEqual(results, {'rewritten-and-restored': (True, False), 'replaced': (True, False),
                                   'dir-opened': (True, False)})

    def test_g8a3b_reload_paths_in_config(self):  # SC row G8a-3b, (b) P1-P3, P5
        probe = Edge._free_port()
        changes = {  # loopback only: no ACME or remote admin can leave the host
            'remote': lambda a: a.update(remote={'listen': f'{ADDRESS}:{probe}'}),
            'identity': lambda a: a.update(identity={'identifiers': [HOST], 'issuers': [
                {'module': 'acme', 'ca': f'https://{ADDRESS}:{probe}/directory'}]}),
            'load': lambda a: a.setdefault('config', {}).update(
                load={'module': 'http', 'url': f'http://{ADDRESS}:{probe}/'}, load_delay='1s'),
            'persist': lambda a: a.setdefault('config', {}).update(persist=True),
            'enabled': lambda a: a.pop('disabled', None)}
        verdicts, directory = {}, self.scratch()
        for name, change in changes.items():
            config = json.loads(CONFIG.read_text())
            change(config.setdefault('admin', {}))
            verdicts[name] = self.gated(True, config=variant(directory, name + '.json', config))[1]
        # Stated limit (V593T-8; fix-r7/sweep-table.md): Caddy itself exits on `remote` before any
        # pingback (admin.go l.576-577), so with a launcher that does not refuse it first only
        # never-ready is seen; this one entry keeps its c780eccf strength (never ready).
        verdicts['remote'] = False if verdicts['remote'] is None else verdicts['remote']
        self.assertEqual((self.ready, verdicts), (True, {name: False for name in changes}))

    def test_g8a3b_reload_flags(self):  # SC row G8a-3b, (b) P4, P5, P8
        # No `--adapter` row: the only stock adapter is `caddyfile`, which cannot parse the
        # `.json` copy, so Caddy would never ping and the row would be red for another reason.
        edge, ready = self.gated()
        args, process_state = stopped(edge)
        envfile = edge.work / 'envfile'
        envfile.write_text('SUBATHON_EDGE_NOTE=1\n')
        flags = {'watch': ['--watch'], 'resume': ['--resume'], 'envfile': ['--envfile', str(envfile)],
                 'environ': ['--environ']}
        verdicts = {name: direct(edge, args[1:] + extra, process_state) for name, extra in flags.items()}
        self.assertEqual((ready, verdicts), (True, {name: False for name in flags}))

    def test_sc3_argv0_decides(self):  # SC "gate verifies" 3, the whole cmdline (593.7 (d), V593T-10)
        edge, ready = self.gated()
        args, process_state = stopped(edge)
        caddy = os.environ['SUBATHON_SESSION010_CADDY']
        # The pinned executable, the same argv tail: once under argv[0] as launched, once renamed.
        verdicts = {name: direct(edge, args[1:], process_state, executable=caddy, name=name)
                    for name in (caddy, 'caddy')}
        self.assertEqual((ready, args[:1], verdicts), (True, [caddy], {caddy: True, 'caddy': False}))

    def test_g8a3b_signals_change_nothing(self):  # SC row G8a-3b, (b) P6
        edge, before = self.gated()
        path = edge.copy()
        identity = state(path) if path else None
        numbers = (signal.SIGUSR1, signal.SIGUSR2, signal.SIGHUP)
        for number in numbers:
            edge.caddy.send_signal(number)
        # Positive sync (V593T-3): the kernel has delivered all three (none left in ShdPnd).
        delivered, deadline = False, time.monotonic() + 5
        while not delivered and time.monotonic() < deadline and edge.caddy.poll() is None:
            shared = Path(f'/proc/{edge.caddy.pid}/status').read_text().split('ShdPnd:')[1].split()[0]
            delivered = int(shared, 16) & sum(1 << (n - 1) for n in numbers) == 0
            time.sleep(0.01)
        # No later observable point: the handler only logs (SC P6) and output is discarded,
        # so a bounded window remains for the handler goroutine after delivery.
        time.sleep(0.5)
        alive = edge.caddy.poll() is None
        status = edge.send(request(b'Authorization: ' + BEARER)).status if alive else None
        forwarded = [by_name(d.fields) for d in edge.observer.dispatches()]
        self.assertEqual((before, delivered, alive, path is not None and state(path) == identity, status,
                          forwarded, edge.gate()),
                         (True, True, True, True, 200, [expected((b'Authorization', BEARER))], True))

    def test_g8a4_unknown_pingback(self):  # SC row G8a-4
        pid, env = self.edge.caddy.pid, self.edge.env
        with socket.create_connection(self.edge.pingback.getsockname(), timeout=5):  # foreign client
            foreign = accept_ping(self.edge.pingback, self.edge.caddy)
            refused = verdict(pid, foreign, env)
            if foreign is not None:
                foreign.close()
        # The foreign connection reached the harness (V593T-3) before its verdict.
        self.assertEqual((self.ready, foreign is not None, refused, verdict(pid, None, env)),
                         (True, True, False, False))


class Artifact(unittest.TestCase):
    def test_build_info(self):  # 593.2 Q6; ST l.157-158
        caddy = os.environ['SUBATHON_SESSION010_CADDY']
        home = os.environ.get('TMPDIR', '')
        out = subprocess.run([caddy, 'build-info'], env={'PATH': '/usr/bin:/bin', 'HOME': home},
                             capture_output=True, timeout=10).stdout.decode().splitlines()
        wanted = ['go\tgo1.25.0', f'build\tvcs.revision={REVISION}', 'build\tvcs.modified=false']
        self.assertEqual([line for line in wanted if line not in out], [])


if __name__ == '__main__':
    unittest.main()
