# SPDX-License-Identifier: GPL-3.0-or-later
"""Admission of the bundled Caddy account edge (DEPLOYMENT-007, #593), shared by `launch`
and `ready`. Python 3 standard library only.

Mechanism C+ (advisor 593.2 Q1, 593.3; G8-a source check at Caddy 551f793, "SC"):
- `launch CADDY CONFIG` admits CONFIG by content: rendered with the declared inputs it must
  equal the pinned admitted template `caddy.json` rendered the same way (593.5). It then
  writes that rendering as a 0400 copy into the owned 0700 private dir, records the copy's
  identity, sets the limits and execs `CADDY run --config <copy> --pingback <gate address>`.
  Every refusal happens before exec, with a fixed line on the launcher's own stderr.
- `ready PID`, with Caddy's accepted pingback connection on stdin, re-checks at pingback
  what Caddy loaded (SC "The gate verifies, at pingback", checks 1-6, and the Q5 facts).
  Exit 0 is ready; 1 is refused. The consumer holds readiness until then (AI l.331-336).

Rendering: the template is parsed as strict JSON (no duplicate keys, no NaN), every
`{env.NAME}` of a declared input is replaced inside keys and strings, and the result is
serialized canonically. Declared values are validated first, so none adds a placeholder,
quote or control byte. Output never names a declared value: refusals are fixed codes.
"""
import fcntl
import hashlib
import ipaddress
import json
import os
import re
import resource
import socket
import stat
import struct
import sys

# The admitted artifact and configuration (593.2 Q6; THIRD_PARTY_NOTICES.md). A change to
# either is a new admission (ST l.157-162): the template pin moves with its review.
CADDY_SHA256 = '4ef1f68c70219536b2711fd16547a79841a2dec2d6b4e56b1e3e5e9da76028e6'  # 2.10.2
TEMPLATE_SHA256 = 'e0f06e6e1d0a49bb9bc1564d576063ebf91a7f91c7a1a5f0c82ac19a3188fcad'
TEMPLATE = os.path.join(os.path.dirname(os.path.realpath(__file__)), 'caddy.json')
COPY, RECORD = 'edge.json', 'record.json'  # inside SUBATHON_EDGE_PRIVATE; `.json` forces no adapter

_PATH = re.compile(r'/[A-Za-z0-9._+/-]*')
_NUMBER = re.compile(r'[1-9][0-9]{0,18}')
_LABEL = r'[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?'
_AUTHORITY = re.compile(rf'{_LABEL}(?:\.{_LABEL})+')
_PLACE = re.compile(r'\{env\.([A-Za-z0-9_]+)\}')


def _path(value):
    return bool(_PATH.fullmatch(value)) and os.path.normpath(value) == value and value != '/'


def _ipv4(value):
    try:
        return str(ipaddress.IPv4Address(value)) == value
    except ValueError:
        return False


def _port(value):
    return bool(_NUMBER.fullmatch(value)) and int(value) <= 65535


def _hostport(value, loopback=False):
    host, _, port = value.rpartition(':')
    return _ipv4(host) and _port(port) and (not loopback or host == '127.0.0.1')


# The least RLIMIT_NOFILE (593.24 item 5): the 64 upstream connections per host
# (`max_conns_per_host`), the inbound connections they serve and Caddy's own files.
NOFILE_FLOOR = 256


def _nofile(value):
    return bool(_NUMBER.fullmatch(value)) and int(value) >= NOFILE_FLOOR


# Declared inputs (593.2 Q2, Q5; 593.3): every one is required, and absent or malformed
# keeps readiness closed. NOFILE is applied by the launcher; MEMORY_MAX and THREADS_MAX
# are caps the deployment owner enforces (cgroup) and declares; they are not inferred.
DECLARED = {
    'SUBATHON_EDGE_BIND': _ipv4,
    'SUBATHON_EDGE_PORT': _port,
    'SUBATHON_EDGE_AUTHORITY': lambda v: len(v) <= 253 and bool(_AUTHORITY.fullmatch(v)),
    'SUBATHON_EDGE_CERT': _path,
    'SUBATHON_EDGE_KEY': _path,
    'SUBATHON_EDGE_UPSTREAM': _hostport,
    'SUBATHON_EDGE_PINGBACK': lambda v: _hostport(v, loopback=True),
    'SUBATHON_EDGE_PRIVATE': _path,
    'SUBATHON_EDGE_NOFILE': _nofile,
    'SUBATHON_EDGE_MEMORY_MAX': _NUMBER.fullmatch,
    'SUBATHON_EDGE_THREADS_MAX': _NUMBER.fullmatch,
}
# The only other variables Caddy may inherit (P9: the environment is the declared set).
# Go also reads GODEBUG, GOMAXPROCS, GOGC, GOMEMLIMIT, GOTRACEBACK, proxy and CADDY_*
# variables; none is admitted, so any of them refuses.
ALLOWED = ('PATH', 'LANG', 'LC_ALL', 'LC_CTYPE', 'TMPDIR', 'HOME', 'XDG_DATA_HOME', 'XDG_CONFIG_HOME')

CLOSED_ADMIN = {'disabled': True, 'config': {'persist': False}}  # SC "Verdict"
DISCARD = {'writer': {'output': 'discard'}}  # ST l.285-287
# The admitted upstream transport members (bundled-edge-upstream-v1 §5, C12): exactly these
# ten JSON keys. No `read_timeout` (D1) and no `keep_alive` (Caddy's default keep-alive).
UPSTREAM_KEYS = frozenset({'protocol', 'versions', 'compression', 'dial_timeout',
                           'response_header_timeout', 'read_buffer_size', 'write_buffer_size',
                           'max_conns_per_host', 'write_timeout', 'max_response_header_size'})


class Refused(Exception):
    """A fixed refusal code; never carries a declared or request value."""


def environ_of(pid='self'):
    """The process's environment as exec'd (/proc/PID/environ), so nothing the interpreter
    added later counts; a duplicate name or an entry without `=` refuses."""
    with open(f'/proc/{pid}/environ', 'rb') as source:
        entries = [e for e in source.read().split(b'\0') if e]
    env = {}
    for entry in entries:
        name, sep, value = os.fsdecode(entry).partition('=')
        if not sep or name in env:
            raise Refused('environ-malformed')
        env[name] = value
    return env


def check_environ(env):
    """Only declared and allowed names; every declared input present and well formed."""
    if any(name not in DECLARED and name not in ALLOWED for name in env):
        raise Refused('environ-unknown')
    for name, valid in DECLARED.items():
        if name not in env:
            raise Refused('declared-missing')
        if not valid(env[name]):
            raise Refused('declared-malformed')


def _strict(pairs):
    keys = [key for key, _ in pairs]
    if len(set(keys)) != len(keys):
        raise Refused('config-duplicate-key')
    return dict(pairs)


def _constant(_):
    raise Refused('config-constant')


def render(raw, env):
    """Canonical bytes of `raw` with every `{env.NAME}` of a declared input replaced."""
    try:
        tree = json.loads(raw.decode('utf-8'), object_pairs_hook=_strict, parse_constant=_constant)
    except (UnicodeDecodeError, ValueError, RecursionError):
        raise Refused('config-unparsed') from None

    def value(match):
        if match.group(1) not in DECLARED:
            raise Refused('config-placeholder')
        return env[match.group(1)]

    def substitute(node):
        if isinstance(node, str):
            return _PLACE.sub(value, node)
        if isinstance(node, list):
            return [substitute(item) for item in node]
        if isinstance(node, dict):
            return {substitute(key): substitute(item) for key, item in node.items()}
        return node

    try:
        out = json.dumps(substitute(tree), sort_keys=True, separators=(',', ':'), allow_nan=False)
    except (ValueError, RecursionError):
        raise Refused('config-unparsed') from None
    if '{env.' in out:
        raise Refused('config-placeholder')
    return out.encode('ascii')


def admitted(env):
    """The pinned admitted template, rendered with the declared inputs."""
    with open(TEMPLATE, 'rb') as source:
        raw = source.read()
    if hashlib.sha256(raw).hexdigest() != TEMPLATE_SHA256:
        raise Refused('template-unadmitted')
    return render(raw, env)


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as source:
        for block in iter(lambda: source.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def _high(fd):
    """`fd` itself when it is 3 or above, else a CLOEXEC duplicate at 3 or above with `fd`
    closed, so the binary fd never sits on fds 0-2, the targets of the /dev/null redirect before
    exec (V593I-2, 593.32)."""
    if fd >= 3:
        return fd
    try:
        return fcntl.fcntl(fd, fcntl.F_DUPFD_CLOEXEC, 3)
    finally:
        os.close(fd)


def artifact_fd(caddy):
    """V593I-1 (593.30): the CLOEXEC fd (3 or above) that `launch` execs. The file is opened
    once, checked on that fd as protected (a regular file, owned by root or the edge uid,
    writable by no group or other, as in `ancestor_ok`) and hashed from that fd, so the bytes
    that run are the bytes admitted. O_NONBLOCK keeps a FIFO from blocking the open; it is
    then refused as not regular."""
    if not os.path.isabs(caddy):
        raise Refused('artifact-unadmitted')
    fd = _high(os.open(caddy, os.O_RDONLY | os.O_CLOEXEC | os.O_NONBLOCK))
    try:
        st = os.fstat(fd)
        if not (stat.S_ISREG(st.st_mode) and st.st_uid in (0, os.geteuid()) and st.st_mode & 0o022 == 0):
            raise Refused('artifact-unadmitted')
        digest = hashlib.sha256()
        while block := os.read(fd, 1 << 20):
            digest.update(block)
        if digest.hexdigest() != CADDY_SHA256:
            raise Refused('artifact-unadmitted')
    except BaseException:
        os.close(fd)
        raise
    return fd


def private_ok(path):
    """The private dir: a real directory (no link), owned by this user, mode exactly 0700."""
    st = os.lstat(path)
    return stat.S_ISDIR(st.st_mode) and st.st_uid == os.geteuid() and stat.S_IMODE(st.st_mode) == 0o700


def ancestor_ok(uid, gid, mode, euid):
    """One ancestor directory of PRIVATE, from its lstat (593.23 item 3, 593.24 item 3): a
    directory, owned by root or the edge uid, writable by no group or other unless sticky.
    Under owner RR = B only root and the edge uid are trusted; gid decides nothing, because
    group write lets every group member other than the edge uid rename PRIVATE."""
    del gid  # deliberately unused: see above
    return stat.S_ISDIR(mode) and uid in (0, euid) and (mode & 0o022 == 0 or bool(mode & stat.S_ISVTX))


def chain_ok(private):
    """PRIVATE is canonical (no symlink in it, itself included) and every ancestor up to /
    passes `ancestor_ok`, so nobody but root and the edge uid can swap it (593.24 item 2)."""
    if os.path.realpath(private) != private:
        return False
    euid, parent = os.geteuid(), os.path.dirname(private)
    while True:
        st = os.lstat(parent)
        if not ancestor_ok(st.st_uid, st.st_gid, st.st_mode, euid):
            return False
        if parent == '/':
            return True
        parent = os.path.dirname(parent)


def storage_inside(config, private):
    """SC Q5 C9: certificate storage normalizes to a path inside PRIVATE."""
    root = config.get('storage', {}).get('root')
    return isinstance(root, str) and os.path.normpath(root).startswith(private + '/')


def caddy_environ(env):
    """Caddy's whole environment (R593I-8, 593.24 item 4): the declared inputs, and HOME,
    the XDG dirs and TMPDIR inside PRIVATE with a fixed PATH, whatever the caller passed.
    LANG and LC_* are not passed."""
    private = env['SUBATHON_EDGE_PRIVATE']
    out = {name: env[name] for name in DECLARED}
    out.update(HOME=private + '/home', XDG_DATA_HOME=private + '/data', XDG_CONFIG_HOME=private + '/config',
               TMPDIR=private + '/tmp', PATH='/usr/bin:/bin')
    return out


def _write_new(path, data):
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW | os.O_CLOEXEC, 0o400)
    try:
        os.fchmod(fd, 0o400)
        view = memoryview(data)
        while view:
            view = view[os.write(fd, view):]
        os.fsync(fd)
    finally:
        os.close(fd)


def argv_for(caddy, env):
    """SC P8: the exact argv; `run` only, no --watch, --resume, --adapter or --envfile."""
    copy = os.path.join(env['SUBATHON_EDGE_PRIVATE'], COPY)
    return [caddy, 'run', '--config', copy, '--pingback', env['SUBATHON_EDGE_PINGBACK']]


def launch(argv):
    """`launch CADDY CONFIG`: admit, write the private copy and its record, set the limits,
    then exec Caddy (T592-11: the started PID is Caddy itself). The order is fixed: usage,
    environment, artifact, config, PRIVATE's chain, PRIVATE, copy and record, the saved
    stderr, limits, then the redirect and exec. Admission keeps one fd open until exec, the
    binary's, which execve runs (593.31); the saved stderr and the /dev/null fds are
    close-on-exec."""
    try:
        if len(argv) != 3:
            raise Refused('usage')
        caddy, config = argv[1], argv[2]
        env = environ_of()
        check_environ(env)
        binary = artifact_fd(caddy)
        with open(config, 'rb') as source:
            data = render(source.read(), env)
        if data != admitted(env):
            raise Refused('config-unadmitted')
        private = env['SUBATHON_EDGE_PRIVATE']
        if not storage_inside(json.loads(data), private):
            raise Refused('config-storage')
        if not chain_ok(private):
            raise Refused('private-ancestor')
        try:
            os.mkdir(private, 0o700)
            os.chmod(private, 0o700)
        except FileExistsError:  # a supervisor-made runtime dir is accepted only empty
            if os.listdir(private):
                raise Refused('private-not-empty') from None
        if not private_ok(private):
            raise Refused('private-unowned')
        copy = os.path.join(private, COPY)
        _write_new(copy, data)
        st = os.lstat(copy)
        record = {'caddy': caddy, 'dev': st.st_dev, 'ino': st.st_ino, 'size': st.st_size,
                  'mtime_ns': st.st_mtime_ns, 'ctime_ns': st.st_ctime_ns,
                  'sha256': hashlib.sha256(data).hexdigest()}
        _write_new(os.path.join(private, RECORD), json.dumps(record, sort_keys=True).encode())
        # The original stderr, kept for the exec-failed line after the redirect below: CLOEXEC,
        # so Caddy never holds it (593.22), and at 3 or above, so the /dev/null dup2 onto 0-2
        # cannot replace it (V593I-2). Taken before setrlimit, which may leave no free fd below
        # the new limit.
        saved = fcntl.fcntl(2, fcntl.F_DUPFD_CLOEXEC, 3)
        nofile = int(env['SUBATHON_EDGE_NOFILE'])
        resource.setrlimit(resource.RLIMIT_NOFILE, (nofile, nofile))
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    except Refused as refusal:
        return _refuse('launch', str(refusal))
    except Exception:  # noqa: BLE001 - any other failure is a refusal, never a traceback
        return _refuse('launch', 'failed')
    # ST l.290-292: Caddy's stdout and stderr go to /dev/null from launch; stdin is empty,
    # so the pingback payload is empty too. A failure from here on (R593I-7) is reported on
    # the saved stderr; nothing else is refused or logged.
    try:
        null_in = os.open('/dev/null', os.O_RDONLY)
        null_out = os.open('/dev/null', os.O_WRONLY)
        os.dup2(null_in, 0)
        os.dup2(null_out, 1)
        os.dup2(null_out, 2)
        os.execve(binary, argv_for(caddy, env), caddy_environ(env))  # the admitted fd, not the path
    except OSError:
        return _refuse('launch', 'exec-failed', saved)


def _refuse(role, code, fd=2):
    try:
        os.write(fd, f'{role}: refused: {code}\n'.encode('ascii'))
    except OSError:
        pass
    return 2 if role == 'launch' else 1


def _tcp_rows(pid):
    """(local, remote, state, inode) of the IPv4 TCP sockets in PID's network namespace."""
    rows = []
    with open(f'/proc/{pid}/net/tcp') as table:
        for line in table.read().splitlines()[1:]:
            fields = line.split()
            ends = []
            for end in fields[1:3]:
                address, port = end.split(':')
                ends.append((socket.inet_ntoa(struct.pack('<I', int(address, 16))), int(port, 16)))
            rows.append((ends[0], ends[1], fields[3], fields[9]))
    return rows


def _socket_inodes(pid):
    inodes = set()
    for fd in os.listdir(f'/proc/{pid}/fd'):
        try:
            target = os.readlink(f'/proc/{pid}/fd/{fd}')
        except FileNotFoundError:  # closed since listed: not held (T593D-11, 593.5)
            continue
        if target.startswith('socket:['):
            inodes.add(target[8:-1])
    return inodes


def _pingback_held(pid, env):
    """SC 1 (593.3 (ii)): the connection on stdin reached the declared gate address, and its
    other end is an ESTABLISHED socket that PID itself holds."""
    connection = socket.socket(fileno=os.dup(0))  # not a socket: raises, so refused
    try:
        if connection.family != socket.AF_INET or connection.type != socket.SOCK_STREAM:
            return False
        local, peer = connection.getsockname(), connection.getpeername()
    finally:
        connection.close()
    host, _, port = env['SUBATHON_EDGE_PINGBACK'].rpartition(':')
    if local != (host, int(port)):
        return False
    held = _socket_inodes(pid)
    return any(row[:3] == (peer, local, '01') and row[3] in held for row in _tcp_rows(pid))


def _cmdline(pid):
    with open(f'/proc/{pid}/cmdline', 'rb') as source:
        raw = source.read()
    if not raw.endswith(b'\0'):
        return None
    return [os.fsdecode(part) for part in raw[:-1].split(b'\0')]


def _limit(pid, label):
    with open(f'/proc/{pid}/limits') as table:
        for row in table.read().splitlines()[1:]:
            if row[:26].strip() == label:
                return tuple(row[26:].split()[:2])
    return None


def _walk(node):
    yield node
    for item in node.values() if isinstance(node, dict) else node if isinstance(node, list) else ():
        yield from _walk(item)


def _facts(config, private):
    """Q5 config facts and the closed admin/logging profile, read from the loaded copy
    (SC Q5 table; ST l.251-255, l.285-290), and the upstream transport allowlist (C12,
    bundled-edge-upstream-v1 §5). The admitted template carries each; a missing fact, or an
    unadmitted transport member, keeps readiness closed even if the template itself changed.
    Failed names keep the dict order (the fixed line order in the README)."""
    failed = []
    servers = list(config.get('apps', {}).get('http', {}).get('servers', {}).values())
    nodes = list(_walk(config))
    proxies = [n for n in nodes if isinstance(n, dict) and n.get('handler') == 'reverse_proxy']
    bodies = [n for n in nodes if isinstance(n, dict) and n.get('handler') == 'request_body']
    checks = {
        'K4': config.get('admin') == CLOSED_ADMIN,
        'C10': config.get('logging') == {'sink': DISCARD, 'logs': {'default': DISCARD}},
        'C9': storage_inside(config, private),
        'C8': config.get('apps', {}).get('tls', {}).get('session_tickets') == {'disabled': True},
        'C6': bool(proxies) and all(p.get('transport', {}).get('max_conns_per_host') for p in proxies),
        'C7': bool(bodies) and all(b.get('max_size') for b in bodies),
        # C12: every key of every proxy's transport is admitted, as whole strings; a missing
        # transport has no keys. `protocol` is a key like any other: its value is not read.
        'C12': all(set(p.get('transport', {})) <= UPSTREAM_KEYS for p in proxies),
        'servers': bool(servers),
    }
    for s in servers:
        checks['C1-C5'] = checks.get('C1-C5', True) and all(
            s.get(key) for key in ('max_header_bytes', 'read_header_timeout', 'read_timeout',
                                   'write_timeout', 'idle_timeout'))
        checks['C11'] = checks.get('C11', True) and s.get('automatic_https') == {'disable': True}
        checks['h1'] = checks.get('h1', True) and s.get('protocols') == ['h1'] and 'logs' not in s
    return [name for name, ok in checks.items() if not ok]


def ready(argv):
    """`ready PID`: exit 0 only when every check holds for PID and the pingback on stdin."""
    failed = []
    try:
        if len(argv) != 2 or not _NUMBER.fullmatch(argv[1]):
            raise Refused('usage')
        pid = argv[1]
        env = environ_of()
        check_environ(env)
        private = env['SUBATHON_EDGE_PRIVATE']
        copy = os.path.join(private, COPY)
        with open(os.path.join(private, RECORD), 'rb') as source:
            record = json.loads(source.read())
        fd = os.open(copy, os.O_RDONLY | os.O_NOFOLLOW | os.O_CLOEXEC)
        try:
            st = os.fstat(fd)
            data = b''.join(iter(lambda: os.read(fd, 1 << 16), b''))
        finally:
            os.close(fd)
        config = json.loads(data)

        def check(name, test):
            try:
                ok = test()
            except Exception:  # noqa: BLE001 - an unreadable fact is an unknown fact: refused
                ok = False
            if not ok:
                failed.append(name)

        identity = (st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns, st.st_ctime_ns)
        check('K1', lambda: _pingback_held(pid, env))
        check('A1', lambda: sha256_file(f'/proc/{pid}/exe') == CADDY_SHA256)
        check('K2', lambda: _cmdline(pid) == argv_for(record['caddy'], env))
        check('K3', lambda: private_ok(private) and stat.S_ISREG(st.st_mode) and
              stat.S_IMODE(st.st_mode) == 0o400 and st.st_uid == os.geteuid() and st.st_nlink == 1)
        check('K5', lambda: identity == tuple(record[k] for k in ('dev', 'ino', 'size', 'mtime_ns',
                                                                   'ctime_ns')) and
              hashlib.sha256(data).hexdigest() == record['sha256'])
        check('K6', lambda: data == admitted(env))
        check('V1', lambda: environ_of(pid) == caddy_environ(env))
        nofile = env['SUBATHON_EDGE_NOFILE']
        check('L1', lambda: _limit(pid, 'Max open files') == (nofile, nofile))
        check('L2', lambda: _limit(pid, 'Max core file size') == ('0', '0'))
        check('L3', lambda: all(os.readlink(f'/proc/{pid}/fd/{n}') == '/dev/null' for n in (1, 2)))
        failed += _facts(config, private)
    except Refused as refusal:
        return _refuse('ready', str(refusal))
    except Exception:  # noqa: BLE001
        return _refuse('ready', 'failed')
    return _refuse('ready', ','.join(failed)) if failed else 0


def main(role):
    sys.exit(launch(sys.argv) if role == 'launch' else ready(sys.argv))
