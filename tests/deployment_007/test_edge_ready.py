# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENT-007 (#593) readiness rows under advisor ruling 593.2 and the G8-a source check
at Caddy 551f793 (build/evidence/593/plan/g8a-source-check-551f793.md, "SC" below).

G8-a mechanism C+ (Q1): the launcher copies the admitted JSON into an owned 0700 private
dir, makes the copy read-only, checks its sha256 and execs `caddy run --config <copy>.json
--pingback 127.0.0.1:<port>`. Readiness is the gate's verdict on that pingback (AI
l.331-333, 592.3), never the listener: the consumer (here the harness) holds it. Each
negative row carries the class's admitted positive control in its own comparison."""
import hashlib
import json
import os
from pathlib import Path
import resource
import shutil
import signal
import socket
import subprocess
import tempfile
import time
import unittest

from edge_harness import (ADDRESS, BEARER, CONFIG, DECLARED, HOST, Edge, accept_ping, argv, by_name,
                          expected, request, tcp_sockets, verdict)

RLIMITS = [getattr(resource, name) for name in dir(resource) if name.startswith('RLIMIT_')]

REVISION = '551f793700fe1550845c824470b623fd1aa03d36'  # ST l.158; 593.2 Q6
CLOSED_ADMIN = {'disabled': True, 'config': {'persist': False}}  # SC "Verdict"
DISCARD = {'writer': {'output': 'discard'}}  # ST l.285-287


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


def direct(edge, args, process_state):
    """Start Caddy itself with `args` and the stopped Caddy's exact environ, rlimits and cwd
    (T593D-1), so argv is the only difference; the gate's verdict on it."""
    environ, rlimits, cwd = process_state

    def apply_rlimits():
        for kind, value in rlimits.items():
            resource.setrlimit(kind, value)
    process = subprocess.Popen([os.environ['SUBATHON_SESSION010_CADDY'], *args], env=environ, cwd=cwd,
                               stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, preexec_fn=apply_rlimits)
    try:
        connection = accept_ping(edge.pingback, process) if '--pingback' in args else None
        result = connection is not None and verdict(process.pid, connection, edge.env)
        if connection is not None:
            connection.close()
        return result
    finally:
        process.terminate()
        process.wait(timeout=10)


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

    def scratch(self):
        directory = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, directory, True)
        return directory

    def gated(self, **kwargs):
        edge = Edge(require_ready=False, **kwargs)
        self.addCleanup(edge.close)
        return edge, edge.gate()

    def test_g8a1_ready_for_the_verified_copy(self):  # SC row G8a-1 (positive control)
        edge, pid = self.edge, self.edge.caddy.pid
        path = edge.copy()
        mode = lambda p: oct(p.stat().st_mode & 0o777) if p and p.exists() else None
        pair = (edge.ping.getpeername()[1], edge.pingback.getsockname()[1]) if edge.ping else None
        pinged = pair in tcp_sockets(pid, '01')  # the pingback socket, both ports, is Caddy's own
        self.assertEqual((self.ready, pinged, argv(pid)[1:], mode(edge.private), mode(path),
                          (loaded(edge) or {}).get('admin')),
                         (True, True, ['run', '--config', str(path), '--pingback', edge.env['SUBATHON_EDGE_PINGBACK']],
                          '0o700', '0o400', CLOSED_ADMIN))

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
        config = loaded(self.edge)
        strings = [value for _, value in walk(config) if isinstance(value, str)]
        wanted = (HOST, f'{ADDRESS}:{self.edge.port}', f'{ADDRESS}:{self.edge.observer.port}',
                  str(self.edge.work / 'leaf.crt.pem'), str(self.edge.work / 'leaf.key.pem'))
        self.assertEqual((config is not None, [s for s in strings if '{env.' in s],
                          [value for value in wanted if value not in strings]), (True, [], []))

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
        verdicts = {name: self.gated(omit=(name,))[1] for name in DECLARED}
        self.assertEqual((self.ready, verdicts), (True, {name: False for name in DECLARED}))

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
        for change in ('rewritten-and-restored', 'replaced'):
            edge, before = self.gated()
            path, after = edge.copy(), None
            if path:
                data, st = path.read_bytes(), path.stat()
                if change == 'replaced':  # same bytes, new inode
                    spare = path.with_name('spare')
                    spare.write_bytes(data)
                    spare.chmod(0o400)
                    os.replace(spare, path)
                else:  # same inode, bytes and mtime; only ctime moves
                    path.chmod(0o600)
                    path.write_bytes(data)
                    path.chmod(0o400)
                    os.utime(path, ns=(st.st_atime_ns, st.st_mtime_ns))
                after = edge.gate()
            results[change] = (before, after)
        self.assertEqual(results, {'rewritten-and-restored': (True, False), 'replaced': (True, False)})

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
            verdicts[name] = self.gated(config=variant(directory, name + '.json', config))[1]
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

    def test_g8a3b_signals_change_nothing(self):  # SC row G8a-3b, (b) P6
        edge, before = self.gated()
        path = edge.copy()
        identity = state(path) if path else None
        for number in (signal.SIGUSR1, signal.SIGUSR2, signal.SIGHUP):
            edge.caddy.send_signal(number)
        time.sleep(0.5)
        alive = edge.caddy.poll() is None
        status = edge.send(request(b'Authorization: ' + BEARER)).status if alive else None
        forwarded = [by_name(d.fields) for d in edge.observer.dispatches()]
        self.assertEqual((before, alive, path is not None and state(path) == identity, status, forwarded,
                          edge.gate()),
                         (True, True, True, 200, [expected((b'Authorization', BEARER))], True))

    def test_g8a4_unknown_pingback(self):  # SC row G8a-4
        pid, env = self.edge.caddy.pid, self.edge.env
        with socket.create_connection(self.edge.pingback.getsockname(), timeout=5):  # foreign client
            foreign = accept_ping(self.edge.pingback, self.edge.caddy)
            refused = verdict(pid, foreign, env)
            if foreign is not None:
                foreign.close()
        self.assertEqual((self.ready, refused, verdict(pid, None, env)), (True, False, False))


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
