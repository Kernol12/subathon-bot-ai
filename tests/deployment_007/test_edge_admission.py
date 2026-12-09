# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENT-007 (#593) fix round 1, launcher rows (case table v3 §3-§5, §7; advisor
593.22-593.25). A refusal is exit 2 with exactly one fixed line `launch: refused: <code>` on
the launcher's own stderr (edge_admission.py _refuse), and nothing under PRIVATE when the
refusal comes before mkdir. Expected lines and values are derived from the table and its
sources, never from a run. The ancestor rule is 593.23 item 3 with 593.24 items 2 and 3:
PRIVATE canonical, and every canonical ancestor up to / a directory owned by root or the euid,
with no group or other write unless sticky; gid decides nothing."""
import hashlib
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest

from edge_harness import ADDRESS, CONFIG, DECLARED, HOST, LAUNCHER, T1206, UPSTREAM_KEYS, Edge, chain_refusal
from edge_seams import (BASE_LINE, BASE_SHA256, D1_LINE, D1_SHA256, Pin, admitted_tree, d1_tree, edge_line,
                        handlers, server, shipped)

READY = (0, b'')
ALLOWED = ('PATH', 'LANG', 'LC_ALL', 'LC_CTYPE', 'TMPDIR', 'HOME', 'XDG_DATA_HOME', 'XDG_CONFIG_HOME')
# Fills fds first..last with /dev/null, raises the soft RLIMIT_NOFILE so the launcher's file work
# before its own setrlimit can open higher fds, closes the rest and execs argv[3:] (X-null rows).
FILL = ("import os, resource, sys\n"
        "first, last = int(sys.argv[1]), int(sys.argv[2])\n"
        "soft, hard = resource.getrlimit(resource.RLIMIT_NOFILE)\n"
        "resource.setrlimit(resource.RLIMIT_NOFILE, (max(soft, min(hard, 4096)), hard))\n"
        "null = os.open('/dev/null', os.O_RDONLY)\n"
        "for fd in range(first, last + 1):\n"
        "    os.dup2(null, fd)\n"
        "    os.set_inheritable(fd, True)\n"
        "if null > last:\n"
        "    os.close(null)\n"
        "os.closerange(last + 1, 65536)\n"
        "os.execv(sys.argv[3], sys.argv[3:])\n")
# execve with a raw envp, so one entry can lack '=' (L-environ-malformed; probe-ctypes-2.log).
RAW_EXEC = ("import ctypes, sys\n"
            "libc = ctypes.CDLL(None, use_errno=True)\n"
            "arr = lambda xs: (ctypes.c_char_p * (len(xs) + 1))(*[x.encode() for x in xs], None)\n"
            "libc.execve(sys.argv[1].encode(), arr(sys.argv[1:4]), arr(sys.argv[4:]))\n"
            "sys.exit(127)\n")
# Closes fds 0 and 1, then execs argv[1:] (X-fd01, V593I-2).
CLOSE_01 = ("import os, sys\n"
            "os.close(0)\n"
            "os.close(1)\n"
            "os.execv(sys.argv[1], sys.argv[1:])\n")
# A launcher for the swap row (V593I-1): the shipped edge_admission.py, unchanged, with only its
# `hashlib` name replaced. When a digest equal to the pinned Caddy digest is read, SWAP is renamed
# over TARGET (the CADDY path) before the digest is returned. Then the real `launch` runs.
SWAP_LAUNCHER = """#!/usr/bin/python3 -IB
import hashlib, importlib.util, os, sys
spec = importlib.util.spec_from_file_location('edge_admission', {module!r})
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
SWAP, TARGET = {swap!r}, {target!r}


class Digest:
    def __init__(self, inner):
        self.inner = inner

    def update(self, data):
        self.inner.update(data)

    def hexdigest(self):
        value = self.inner.hexdigest()
        if value == module.CADDY_SHA256 and os.path.exists(SWAP):
            os.rename(SWAP, TARGET)
        return value


class Hashlib:
    def sha256(self, data=b''):
        return Digest(hashlib.sha256(data))

    def __getattr__(self, name):
        return getattr(hashlib, name)


module.hashlib = Hashlib()
sys.exit(module.launch(sys.argv))
"""
SWAPPED = b'#!/bin/sh\nexit 0\n'  # non-admitted bytes: if they run, Caddy never pings


def line(code):
    return 2, f'launch: refused: {code}\n'.encode()


def caddy():
    return os.environ['SUBATHON_SESSION010_CADDY']


class Launcher(unittest.TestCase):
    def work(self):
        """A fresh canonical scratch dir under the work root (TMPDIR), removed after the row."""
        directory = Path(os.path.realpath(tempfile.mkdtemp(prefix='admission-')))
        self.addCleanup(shutil.rmtree, directory, True)
        return directory

    def env(self, work, **change):
        """A complete declared environment for a launch that is refused before exec; a value of
        None removes that name. Never-listening ports, so a launch that wrongly execs ends."""
        env = {'PATH': '/usr/bin:/bin', 'SUBATHON_EDGE_BIND': ADDRESS, 'SUBATHON_EDGE_PORT': str(Edge._free_port()),
               'SUBATHON_EDGE_AUTHORITY': HOST, 'SUBATHON_EDGE_CERT': str(work / 'leaf.crt.pem'),
               'SUBATHON_EDGE_KEY': str(work / 'leaf.key.pem'), 'SUBATHON_EDGE_UPSTREAM': f'{ADDRESS}:9',
               'SUBATHON_EDGE_PINGBACK': f'{ADDRESS}:{Edge._free_port()}',
               'SUBATHON_EDGE_PRIVATE': str(work / 'private'), **DECLARED}
        env.update(change)
        return {k: v for k, v in env.items() if v is not None}

    def launch(self, env, args=None, launcher=LAUNCHER, command=None, **kwargs):
        """(exit, stderr bytes) of the launcher; (None, b'') without an exit in time."""
        command = command or [str(launcher), *(args if args is not None else [caddy(), str(CONFIG)])]
        try:
            done = subprocess.run(command, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                  stderr=subprocess.PIPE, timeout=20, **kwargs)
        except subprocess.TimeoutExpired:
            return None, b''
        return done.returncode, done.stderr

    def edge(self, **kwargs):
        edge = Edge(require_ready=False, **kwargs)
        self.addCleanup(edge.close)
        return edge


class Refusals(Launcher):
    """§3: one row per refusal leaf (R593I-3), each alone."""

    def test_l_environment_and_validators(self):  # L-usage, L-env-unknown, L-v-*
        work = self.work()
        long = '.'.join(['a' * 63] * 3 + ['a' * 62])  # 254 bytes of valid labels: only the length refuses
        rows = {'L-usage': ({}, [caddy()], 'usage'),
                'L-env-unknown': ({'GODEBUG': 'x'}, None, 'environ-unknown'),
                'L-v-BIND': ({'SUBATHON_EDGE_BIND': '010.0.0.1'}, None, 'declared-malformed'),
                'L-v-PORT-0': ({'SUBATHON_EDGE_PORT': '0'}, None, 'declared-malformed'),
                'L-v-PORT-max': ({'SUBATHON_EDGE_PORT': '65536'}, None, 'declared-malformed'),
                'L-v-AUTH-wild': ({'SUBATHON_EDGE_AUTHORITY': '*.example'}, None, 'declared-malformed'),
                'L-v-AUTH-case': ({'SUBATHON_EDGE_AUTHORITY': 'Timer.example'}, None, 'declared-malformed'),
                'L-v-AUTH-len': ({'SUBATHON_EDGE_AUTHORITY': long}, None, 'declared-malformed'),
                'L-v-CERT': ({'SUBATHON_EDGE_CERT': 'cert.pem'}, None, 'declared-malformed'),
                'L-v-KEY': ({'SUBATHON_EDGE_KEY': '/a/../b'}, None, 'declared-malformed'),
                'L-v-UPSTREAM-host': ({'SUBATHON_EDGE_UPSTREAM': 'localhost:8080'}, None, 'declared-malformed'),
                'L-v-UPSTREAM-port': ({'SUBATHON_EDGE_UPSTREAM': f'{ADDRESS}:0'}, None, 'declared-malformed'),
                'L-v-PINGBACK': ({'SUBATHON_EDGE_PINGBACK': f'127.0.0.2:{Edge._free_port()}'}, None,
                                 'declared-malformed'),
                'L-v-NOFILE': ({'SUBATHON_EDGE_NOFILE': '0300'}, None, 'declared-malformed'),
                'L-v-NOFILE-floor': ({'SUBATHON_EDGE_NOFILE': '255'}, None, 'declared-malformed'),
                'L-v-MEMORY': ({'SUBATHON_EDGE_MEMORY_MAX': '1e9'}, None, 'declared-malformed'),
                'L-v-THREADS': ({'SUBATHON_EDGE_THREADS_MAX': '-1'}, None, 'declared-malformed')}
        found, made = {}, []
        for name, (change, args, _) in rows.items():  # one PRIVATE path per row
            found[name] = self.launch(self.env(work, SUBATHON_EDGE_PRIVATE=str(work / name), **change), args)
            made += [name] if (work / name).exists() else []
        # PRIVATE '/' passes the regex and normpath and fails only `!= '/'`; '/' exists, so it
        # is not part of the nothing-created check.
        found['L-v-PRIVATE'] = self.launch(self.env(work, SUBATHON_EDGE_PRIVATE='/'))
        wanted = {name: line(code) for name, (_, _, code) in rows.items()}
        wanted['L-v-PRIVATE'] = line('declared-malformed')
        self.assertEqual((len(long), found, made), (254, wanted, []))

    def test_l_environ_malformed(self):  # L-environ-malformed: an envp entry with no '='
        work = self.work()
        entries = [f'{k}={v}' for k, v in self.env(work).items()] + ['SUBATHON_EDGE_X']
        found = self.launch(None, command=[sys.executable, '-I', '-c', RAW_EXEC, str(LAUNCHER), caddy(),
                                           str(CONFIG), *entries])
        self.assertEqual((found, (work / 'private').exists()), (line('environ-malformed'), False))

    def test_l_artifact(self):  # L-artifact, L-isabs
        work = self.work()
        found = {'L-artifact': self.launch(self.env(work), ['/usr/bin/true', str(CONFIG)]),
                 'L-isabs': self.launch(self.env(work), [os.path.basename(caddy()), str(CONFIG)],
                                        cwd=os.path.dirname(caddy()))}
        self.assertEqual((found, (work / 'private').exists()),
                         ({'L-artifact': line('artifact-unadmitted'), 'L-isabs': line('artifact-unadmitted')}, False))

    def test_l_config(self):  # L-template-pin, L-unparsed, L-constant, L-dup-key, L-placeholder(-2), L-C9
        work = self.work()
        raw = CONFIG.read_bytes()
        body = raw[raw.index(b'{') + 1:]
        files = {'L-unparsed': raw.replace(b'"discard"', b'"disc\xffard"', 1),
                 'L-constant': raw.replace(b'32768', b'NaN', 1),
                 'L-dup-key': b'{"admin": {"disabled": false}, ' + body,  # the last `admin` is the admitted one
                 'L-placeholder': b'{"zz": "{env.UNDECLARED}", ' + body,
                 'L-placeholder-2': b'{"zz": "{env.A-B}", ' + body}  # `_PLACE` does not match A-B
        found = {}
        for name, data in files.items():  # one PRIVATE path per row
            (work / (name + '.json')).write_bytes(data)
            found[name] = self.launch(self.env(work, SUBATHON_EDGE_PRIVATE=str(work / name)),
                                      [caddy(), str(work / (name + '.json'))])
        changed = admitted_tree()
        changed['apps']['http']['grace_period'] = 1234567891
        unpinned = Pin(self.work(), changed, repin=False)
        found['L-template-pin'] = self.launch(self.env(work, SUBATHON_EDGE_PRIVATE=str(work / 'L-template-pin')),
                                              [caddy(), str(unpinned.template)], unpinned.launch)
        outside = admitted_tree()
        outside['storage']['root'] = '{env.SUBATHON_EDGE_PRIVATE}/../storage'
        pinned = Pin(self.work(), outside)
        found['L-C9'] = self.launch(self.env(work, SUBATHON_EDGE_PRIVATE=str(work / 'L-C9')),
                                    [caddy(), str(pinned.template)], pinned.launch)
        made = [name for name in found if (work / name).exists()]
        self.assertEqual((raw.count(b'32768'), found, made),
                         (1, {'L-unparsed': line('config-unparsed'), 'L-constant': line('config-constant'),
                              'L-dup-key': line('config-duplicate-key'), 'L-placeholder': line('config-placeholder'),
                              'L-placeholder-2': line('config-placeholder'),
                              'L-template-pin': line('template-unadmitted'), 'L-C9': line('config-storage')}, []))

    def test_l_private_state(self):  # L-not-empty, L-unowned-mode
        work = self.work()
        (work / 'private').mkdir(mode=0o700)
        (work / 'private' / 'stale').write_bytes(b'')
        other = self.work()
        (other / 'private').mkdir()
        (other / 'private').chmod(0o750)
        self.assertEqual((self.launch(self.env(work)), self.launch(self.env(other)),
                          sorted(os.listdir(work / 'private')), os.listdir(other / 'private')),
                         (line('private-not-empty'), line('private-unowned'), ['stale'], []))

    def test_l_accepted_bounds(self):  # L-v-AUTH-253, L-v-NOFILE-256: both bounds are inclusive
        authority = '.'.join(['a' * 63] * 3 + ['a' * 61])
        lines = {'auth-253': edge_line(self.edge(extra={'SUBATHON_EDGE_AUTHORITY': authority})),
                 'nofile-256': edge_line(self.edge(extra={'SUBATHON_EDGE_NOFILE': '256'}))}
        self.assertEqual((len(authority), lines), (253, {'auth-253': READY, 'nofile-256': READY}))

    def test_l_fd0_redirect(self):  # L-fd0 (ST l.290-292): Caddy's stdin is /dev/null, not the caller's
        read_end, write_end = os.pipe()
        self.addCleanup(os.close, write_end)
        edge = self.edge(stdin=read_end)
        os.close(read_end)
        result = edge_line(edge)
        target = os.readlink(f'/proc/{edge.caddy.pid}/fd/0') if edge.caddy.poll() is None else None
        self.assertEqual((result, target), (READY, '/dev/null'))


class Artifact(Launcher):
    """V593I-1 (advisor 593.30): the launcher runs exactly the bytes it hashed, and only from a
    file that no group or other user can write."""

    def test_a_swap_after_hash(self):  # A-swap: CADDY renamed to other bytes once hashed, before exec
        scratch = self.work()
        copy, swap, launcher = scratch / 'caddy', scratch / 'swap', scratch / 'launch'
        shutil.copyfile(caddy(), copy)
        copy.chmod(0o755)
        swap.write_bytes(SWAPPED)
        swap.chmod(0o755)
        launcher.write_text(SWAP_LAUNCHER.format(module=str(CONFIG.parent / 'edge_admission.py'),
                                                 swap=str(swap), target=str(copy)))
        launcher.chmod(0o755)
        result = edge_line(self.edge(launcher=launcher, caddy=copy))
        self.assertEqual((result, copy.read_bytes() == SWAPPED), (READY, True))

    def test_a_group_writable(self):  # A-writable: the admitted bytes in a group-writable file
        work = self.work()
        copy = work / 'caddy'
        shutil.copyfile(caddy(), copy)
        copy.chmod(0o775)
        found = self.launch(self.env(work), [str(copy), str(CONFIG)])
        self.assertEqual((found, (work / 'private').exists()), (line('artifact-unadmitted'), False))


class Ancestors(Launcher):
    """§3 writable ancestors end to end (593.23 item 3; 593.24 items 2-3) and §7 P-dirswap."""

    def refused_under(self, setup):
        """Launch with PRIVATE as `setup(work)` returns it; (exit, stderr, PRIVATE exists)."""
        work = self.work()
        private = setup(work)
        found = self.launch(self.env(work, SUBATHON_EDGE_PRIVATE=str(private)))
        return (*found, os.path.lexists(private) and not os.path.islink(private))

    @staticmethod
    def under(mode, *inner):
        def setup(work):
            parent = work / 's'
            parent.mkdir()
            for name in inner:
                parent = parent / name
                parent.mkdir(mode=0o755)
            (work / 's').chmod(mode)
            return parent / 'p'
        return setup

    @staticmethod
    def symlinked(work):  # W-symlink: an ancestor is a symlink to a 0755 dir of the euid
        (work / 'target').mkdir(mode=0o755)
        (work / 'link').symlink_to(work / 'target')
        return work / 'link' / 'p'

    @staticmethod
    def final_link(work):  # W-final-link: PRIVATE itself links to an empty 0700 dir (re-derivation R2)
        (work / 't').mkdir(mode=0o700)
        (work / 'p').symlink_to(work / 't')
        return work / 'p'

    def test_w_refused(self):  # W-group, W-other, W-higher, W-symlink, W-final-link, P-dirswap
        rows = {'W-group': self.under(0o770), 'W-other': self.under(0o707), 'W-higher': self.under(0o707, 'x'),
                'W-symlink': self.symlinked, 'W-final-link': self.final_link, 'P-dirswap': self.under(0o777)}
        found = {name: self.refused_under(setup) for name, setup in rows.items()}
        self.assertEqual(found, {name: (*line('private-ancestor'), False) for name in rows})

    def test_w_sticky_accepted(self):  # W-other-sticky, W-group-sticky
        lines = {}
        for name, mode in (('W-other-sticky', 0o1777), ('W-group-sticky', 0o1770)):
            parent = self.work() / 's'
            parent.mkdir()
            parent.chmod(mode)
            lines[name] = edge_line(self.edge(private=parent / 'p'))
        self.assertEqual(lines, {'W-other-sticky': READY, 'W-group-sticky': READY})


class Predicate(unittest.TestCase):
    """593.24 item 3: the shipped pure predicate `ancestor_ok(uid, gid, mode, euid)`, one row
    per leaf with constructed stat values (no file system); U4 is the end-to-end limit."""

    def test_pu_rows(self):
        rule = getattr(shipped(), 'ancestor_ok', None)  # T593F3-2: no rule fails at the assertion
        d, own_uid, own_gid = stat.S_IFDIR, os.geteuid(), os.getegid()
        rows = {'PU-root': ((0, 0, d | 0o755, 1000), True), 'PU-euid': ((1000, 1000, d | 0o700, 1000), True),
                'PU-0755': ((1000, 1000, d | 0o755, 1000), True), 'PU-01777': ((0, 0, d | 0o1777, 1000), True),
                'PU-01770': ((0, 0, d | 0o1770, 1000), True), 'PU-third': ((4242, 4242, d | 0o755, 1000), False),
                'PU-third-sticky': ((4242, 4242, d | 0o1777, 1000), False),
                'PU-0770': ((1000, 1000, d | 0o770, 1000), False), 'PU-0707': ((1000, 1000, d | 0o707, 1000), False),
                'PU-lnk': ((1000, 1000, stat.S_IFLNK | 0o755, 1000), False),
                'PU-reg': ((1000, 1000, stat.S_IFREG | 0o755, 1000), False),
                'PU-gid-egid': ((own_uid, own_gid, d | 0o770, own_uid), False),  # T593F2-7: the real egid
                'PU-gid-root': ((1000, 0, d | 0o770, 1000), False)}
        self.assertEqual({name: rule(*args) if rule else None for name, (args, _) in rows.items()},
                         {name: ok for name, (_, ok) in rows.items()})

    def test_ci_a_work_root_precheck_is_live(self):  # T593F2-1 (a): the pre-check uses the shipped rule
        self.assertEqual((hasattr(shipped(), 'ancestor_ok'), chain_refusal()), (True, None))

    def test_ci_a_refused_root_is_reported(self):  # T593F3-1: the pre-check refuses a refused root
        root = Path(os.path.realpath(tempfile.mkdtemp(prefix='ci-a-')))  # fresh, under the work root
        self.addCleanup(os.rmdir, root)
        root.chmod(0o777)  # other write without sticky: refused for any owner (593.23 item 3)
        harness = Path(__file__).resolve().parent
        code = f'import sys; sys.path.insert(0, {str(harness)!r}); import edge_harness'
        done = subprocess.run([sys.executable, '-I', '-B', '-c', code], capture_output=True, timeout=30,
                              env={'PATH': '/usr/bin:/bin', 'TMPDIR': str(root)})
        lines = done.stderr.decode().splitlines()
        self.assertEqual((chain_refusal(root), done.returncode, lines[-1:]), (root, 1, [
            f'RuntimeError: deployment-007 work root refused by the launcher ancestor rule at {root}; '
            'configure SUBATHON_D007_TMPDIR (case table v3, T593F2-1 (c))']))


class ExecFailures(Launcher):
    """§4 R593I-7: failures after the fd redirect exit 2 with the fixed line through the saved
    CLOEXEC dup of the original stderr (593.22)."""

    def test_x_null_opens(self):  # X-null-1 (binary 255, dup 256), X-null-2 (binary 253, dup 254, open 255)
        work = self.work()
        found = {}
        for name, last in (('X-null-1', 254), ('X-null-2', 252)):
            env = self.env(work, SUBATHON_EDGE_NOFILE='256', SUBATHON_EDGE_PRIVATE=str(work / name))
            found[name] = self.launch(env, command=[sys.executable, '-I', '-c', FILL, '3', str(last),
                                                    str(LAUNCHER), caddy(), str(CONFIG)])
        self.assertEqual(found, {'X-null-1': line('exec-failed'), 'X-null-2': line('exec-failed')})

    def test_x_null_dup_before_setrlimit(self):  # X-null-0 (R593F1-1): fds 3..255 taken, the dup is 256
        # The saved dup must come before setrlimit(256): then it takes fd 256 and the first open
        # fails with EMFILE (exec-failed). Taken after setrlimit, the dup itself fails (`failed`).
        work = self.work()
        env = self.env(work, SUBATHON_EDGE_NOFILE='256', SUBATHON_EDGE_PRIVATE=str(work / 'X-null-0'))
        found = self.launch(env, command=[sys.executable, '-I', '-c', FILL, '3', '255',
                                          str(LAUNCHER), caddy(), str(CONFIG)])
        self.assertEqual(found, line('exec-failed'))

    def test_x_low_fds_closed_ready(self):  # X-fd01-ready (593.32): fds 0 and 1 closed, admitted binary
        # Neither the saved stderr nor the binary fd may land on fd 0 or 1, where the /dev/null
        # dup2 would overwrite it before exec.
        scratch = self.work()
        launcher = scratch / 'launch'
        launcher.write_text(f'#!/usr/bin/python3 -I\nimport os, sys\nos.close(0)\nos.close(1)\n'
                            f'os.execv({str(LAUNCHER)!r}, [{str(LAUNCHER)!r}, *sys.argv[1:]])\n')
        launcher.chmod(0o755)
        self.assertEqual(edge_line(self.edge(launcher=launcher)), READY)

    def test_x_low_fds_closed(self):  # X-fd01 (V593I-2): the caller leaves fds 0 and 1 closed
        # The saved stderr must not land on fd 0 or 1, where the /dev/null dup2 would overwrite it.
        work = self.work()
        copy = work / 'caddy'
        shutil.copyfile(caddy(), copy)
        copy.chmod(0o600)  # execve fails with EACCES, as in X-exec
        found = self.launch(self.env(work), command=[sys.executable, '-I', '-c', CLOSE_01, str(LAUNCHER),
                                                     str(copy), str(CONFIG)])
        self.assertEqual(found, line('exec-failed'))

    def test_x_exec(self):  # X-exec: the pinned bytes at mode 0600, so execve fails with EACCES
        work = self.work()
        copy = work / 'caddy'
        shutil.copyfile(caddy(), copy)
        copy.chmod(0o600)
        self.assertEqual((self.launch(self.env(work), [str(copy), str(CONFIG)]), (work / 'private').is_dir()),
                         (line('exec-failed'), True))

    def test_x_cloexec(self):  # X-cloexec: Caddy holds no fd on the launcher's own stderr file
        edge = self.edge()
        result = edge_line(edge)
        sink = str(edge.work / 'caddy.stderr')
        held = [fd for fd in os.listdir(f'/proc/{edge.caddy.pid}/fd')
                if os.readlink(f'/proc/{edge.caddy.pid}/fd/{fd}') == sink]
        self.assertEqual((result, held), (READY, []))


class Environment(Launcher):
    """§5 R593I-8 (593.24 item 4; SC P5, P9): the launcher sets HOME, XDG_DATA_HOME,
    XDG_CONFIG_HOME, TMPDIR and PATH itself, whether or not the caller supplied them, and
    never passes LANG or LC_*."""

    def environ(self, edge):
        raw = Path(f'/proc/{edge.caddy.pid}/environ').read_bytes().split(b'\0')
        return dict(entry.decode().split('=', 1) for entry in raw if entry)

    def wanted(self, edge):
        private = str(edge.private)
        return {'HOME': private + '/home', 'XDG_DATA_HOME': private + '/data', 'XDG_CONFIG_HOME': private + '/config',
                'TMPDIR': private + '/tmp', 'PATH': '/usr/bin:/bin', 'LANG': None, 'LC_ALL': None, 'LC_CTYPE': None}

    def test_e_caller_values_replaced(self):  # E-HOME ... E-LC_CTYPE, E-V1
        caller = {name: '/srv/caller-' + name for name in ALLOWED}
        edge = self.edge(extra=caller)
        result = edge_line(edge)  # E-V1: the gate's environment holds the caller values
        environ = self.environ(edge)
        config = os.path.normpath(environ.get('XDG_CONFIG_HOME', ''))
        self.assertEqual((result, {name: environ.get(name) for name in ALLOWED},
                          [v for v in environ.values() if v.startswith('/srv/caller-')],
                          config.startswith(str(edge.private) + '/')),
                         (READY, self.wanted(edge), [], True))

    def test_e_declared_passed(self):  # E-declared (R593F1-2, SC P9): every declared input reaches Caddy
        edge = self.edge()
        result = edge_line(edge)
        environ = self.environ(edge)
        names = ('SUBATHON_EDGE_BIND', 'SUBATHON_EDGE_PORT', 'SUBATHON_EDGE_AUTHORITY', 'SUBATHON_EDGE_CERT',
                 'SUBATHON_EDGE_KEY', 'SUBATHON_EDGE_UPSTREAM', 'SUBATHON_EDGE_PINGBACK', 'SUBATHON_EDGE_PRIVATE',
                 'SUBATHON_EDGE_NOFILE', 'SUBATHON_EDGE_MEMORY_MAX', 'SUBATHON_EDGE_THREADS_MAX')
        self.assertEqual((result, {name: environ.get(name) for name in names}),
                         (READY, {name: edge.env[name] for name in names}))

    def test_e_absent(self):  # E-absent: the caller passes no ALLOWED name
        edge = self.edge(omit=ALLOWED)
        result = edge_line(edge)
        environ = self.environ(edge)
        self.assertEqual((result, {name: environ.get(name) for name in ALLOWED}), (READY, self.wanted(edge)))


class UpstreamAdmission(Launcher):
    """#1206 (bundled-edge-upstream-v1 §5; §6 E15-E17): D1 is the admitted template, the base
    template no longer launches, and C12 on the shipped `_facts` (pure; U17: Caddy's own key
    matching is not traced, so the near-miss keys are not loaded)."""

    maxDiff = None

    def test_e15_d1_ready(self):  # E15: `launch` with the D1 caddy.json, then `ready`
        self.assertEqual((hashlib.sha256(CONFIG.read_bytes()).hexdigest(), shipped().TEMPLATE_SHA256,
                          edge_line(self.edge())), (D1_SHA256, D1_SHA256, READY))

    def test_e16_base_config(self):  # E16: the base caddy.json (D1's l.46 and l.48 edits undone) as CONFIG
        work = self.work()
        base, text = work / 'base.json', CONFIG.read_bytes()
        for d1, original in zip(D1_LINE, BASE_LINE):
            text = text.replace(d1, original)
        base.write_bytes(text)
        self.assertEqual((hashlib.sha256(base.read_bytes()).hexdigest(), self.launch(self.env(work), [caddy(), str(base)])),
                         (BASE_SHA256, line('config-unadmitted')))

    def test_e17_c12_keys(self):  # E17: one transport key set per row; the whole failed-check list
        facts = shipped()._facts

        def run(change):
            tree = d1_tree()
            change(handlers(tree, 'reverse_proxy')[0][1]['transport'], tree)
            return facts(tree, '{env.SUBATHON_EDGE_PRIVATE}')  # unrendered, so C9's storage root is inside

        def second(transport, tree, extra=(('read_timeout', '15s'),)):  # a second reverse_proxy
            proxy = {'handler': 'reverse_proxy', 'upstreams': [{'dial': '127.0.0.1:9'}],
                     'transport': {**transport, **dict(extra)}}
            server(tree)['routes'].insert(-1, {'handle': [proxy], 'terminal': True})

        rows = {'exact': (lambda p, t: None, [])}
        for key in UPSTREAM_KEYS:  # each 9-key subset; a missing max_conns_per_host is C6's (§5)
            rows['minus ' + key] = ((lambda k: lambda p, t: p.pop(k))(key), ['C6'] if key == 'max_conns_per_host' else [])
        # §5 near-miss keys, then other keys: case and trailing-space variants of an admitted key
        # (no folding or trimming on the allowlist side), a prefix of one (whole strings, l.152),
        # one with a fullwidth U+FF57 (code points, no normalization) and a Caddy key outside it.
        for key in ('Read_Timeout', 'READ_TIMEOUT', 'read_timeout ', 'read-timeout', 'readtimeout',
                    'Write_Timeout', 'write_timeout ', 'write_time', '\uff57rite_timeout', 'dial_fallback_delay'):
            rows['plus ' + repr(key)] = ((lambda k: lambda p, t: p.update({k: '15s'}))(key), ['C12'])
        for name, value in (('15s', '15s'), ('0s', '0s'), ('number 0', 0)):
            rows['read_timeout ' + name] = ((lambda v: lambda p, t: p.update(read_timeout=v))(value), ['C12'])
        rows['keep_alive'] = (lambda p, t: p.update(keep_alive={'enabled': False}), ['C12'])
        rows['keep_alive enabled'] = (lambda p, t: p.update(keep_alive={'enabled': True}), ['C12'])  # l.157-158
        rows['keep_alive, no protocol'] = (lambda p, t: (p.pop('protocol'), p.update(keep_alive={'enabled': False})),
                                           ['C12'])  # every proxy (l.151), whatever its `protocol`
        # C12 reads keys only (l.151-153): an admitted key with another value, or alone, holds (l.155)
        rows['write_timeout 5s'] = (lambda p, t: p.update(write_timeout='5s'), [])
        rows['only max_conns_per_host'] = (lambda p, t: [p.pop(k) for k in list(p) if k != 'max_conns_per_host'], [])
        rows['second proxy'] = (second, ['C12'])
        rows['first proxy'] = (lambda p, t: (second(p, t, ()), p.update(read_timeout='15s')), ['C12'])
        # every proxy (l.151): clean, dirty, clean in walk order; a proxy without transport has no
        # keys (l.153) but leaves C6 failing (l.155-156), and C6 comes before C12 (l.161-162)
        rows['middle of three'] = (lambda p, t: (second(p, t), second(p, t, ())), ['C12'])
        rows['transportless first'] = (lambda p, t: (second(p, t), handlers(t, 'reverse_proxy')[0][1].pop('transport')),
                                       ['C6', 'C12'])
        rows['transportless second'] = (lambda p, t: (second(p, t, ()), p.update(read_timeout='15s'),
                                                      handlers(t, 'reverse_proxy')[1][1].pop('transport')),
                                        ['C6', 'C12'])
        # only `reverse_proxy` handlers count (l.151): a `transport` on another handler is not read
        rows['non-proxy transport'] = (lambda p, t: server(t)['routes'].insert(-1, {'handle': [
            {'handler': 'static_response', 'transport': {'read_timeout': '15s'}}]}), [])
        # §5 order: C12 directly after C7, so before `servers` (the proxy kept outside `servers`)
        rows['order'] = (lambda p, t: (p.update(read_timeout='15s'), t.update(moved=t['apps']['http'].pop('servers')),
                                       t['apps']['http'].update(servers={})), ['C12', 'servers'])
        rows['no transport'] = (lambda p, t: handlers(t, 'reverse_proxy')[0][1].pop('transport'), ['C6'])
        rows['empty transport'] = (lambda p, t: p.clear(), ['C6'])  # no keys (l.152-153); C6 (l.155-156)
        self.assertEqual({name: run(change) for name, (change, _) in rows.items()},
                         {name: wanted for name, (_, wanted) in rows.items()})


if not T1206:
    del UpstreamAdmission


if __name__ == '__main__':
    unittest.main()
