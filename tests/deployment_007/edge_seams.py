# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENT-007 (#593) fix round 1 test-only seams (advisor 593.24 item 8; case table v3).
They live under tests/ only and are never shipped.

- S-pin `Pin`: a scratch copy of deploy/caddy whose template is changed and, in the copied
  module only, re-pinned. It reproduces a reviewed template change, so the gate's fact audit
  decides alone.
- S-rec `rewrite_record`: the trusted edge uid (593.23 item 1) rewrites record.json, so one
  gate conjunct decides alone. It models nothing beyond that uid.
- S-exec `restart`: the pinned Caddy started by hand with a stopped Caddy's exact argv,
  environ, rlimits and cwd, and one chosen difference (fd 1, fd 2 or the copy).
"""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import resource
import shutil
import subprocess

from edge_harness import CONFIG, GATE, accept_ping

FILES = ('launch', 'ready', 'edge_admission.py')
PIN = re.compile(r"^TEMPLATE_SHA256 = '[0-9a-f]{64}'$", re.M)


def shipped(directory=CONFIG.parent):
    """The admission module of `directory` (the shipped one by default), loaded, main not run."""
    spec = importlib.util.spec_from_file_location('edge_admission_under_test', Path(directory) / 'edge_admission.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def gate_line(pid, connection, env, gate=GATE, args=None):
    """(exit code, stderr bytes) of `gate PID` (or `gate *args`) with `connection` on stdin;
    (None, b'') without an exit in time."""
    stdin = connection if connection is not None else subprocess.DEVNULL
    command = [str(gate), *(args if args is not None else [str(pid)])]
    try:
        done = subprocess.run(command, stdin=stdin, env=env, timeout=10,
                              stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    except subprocess.TimeoutExpired:
        return None, b''
    return done.returncode, done.stderr


def edge_line(edge, gate=GATE, connection=None):
    """The gate's (exit, stderr) on the edge's own pingback (accepted once, then reused), or on
    `connection` when given."""
    if edge.ping is None:
        edge.ping = accept_ping(edge.pingback, edge.caddy)
    if connection is None and edge.ping is None:
        return None, b''
    return gate_line(edge.caddy.pid, connection or edge.ping, edge.env, gate)


class Pin:
    """S-pin: deploy/caddy's launch, ready and edge_admission.py copied into `directory`, with
    `config` (a JSON tree) as caddy.json. `repin` replaces the TEMPLATE_SHA256 line of the
    copied module with the new template's sha256; without it the copy keeps the shipped pin."""

    def __init__(self, directory, config, repin=True):
        root = Path(directory)
        for name in FILES:
            shutil.copy2(CONFIG.parent / name, root / name)
        self.template = root / 'caddy.json'
        self.template.write_text(json.dumps(config, indent=1))
        if repin:
            module = root / 'edge_admission.py'
            digest = hashlib.sha256(self.template.read_bytes()).hexdigest()
            text, count = PIN.subn(f"TEMPLATE_SHA256 = '{digest}'", module.read_text())
            if count != 1:
                raise RuntimeError('S-pin: the template pin line was not found exactly once')
            module.write_text(text)
        self.launch, self.ready, self.root = root / 'launch', root / 'ready', root


def admitted_tree():
    """The shipped template as a JSON tree (placeholders unrendered), for S-pin variants."""
    return json.loads(CONFIG.read_text())


# bundled-edge-upstream-v1 §3 D1: the two edits of caddy.json, as (l.46, l.48) line pairs
# (l.46 `response_header_timeout` 15s -> 16s; l.48 drops `read_timeout`), and the sha256 of
# the base template (E14) and of the D1 template (D1), both stated in the contract.
BASE_LINE = (b'"dial_timeout": "3s", "response_header_timeout": "15s",',
             b'"max_conns_per_host": 64, "read_timeout": "15s", "write_timeout": "15s",')
D1_LINE = (b'"dial_timeout": "3s", "response_header_timeout": "16s",',
           b'"max_conns_per_host": 64, "write_timeout": "15s",')
BASE_SHA256 = 'fe400a33d0d777791c8e6136ecba873806bcd56e124d0eb446f87a47dc086590'
D1_SHA256 = 'e0f06e6e1d0a49bb9bc1564d576063ebf91a7f91c7a1a5f0c82ac19a3188fcad'


def d1_tree():
    """The shipped template's tree without `read_timeout` (D1's transport key set; C12 reads keys
    only, so the l.46 value is not set); once the shipped template is D1 the edit changes nothing."""
    tree = admitted_tree()
    handlers(tree, 'reverse_proxy')[0][1]['transport'].pop('read_timeout', None)
    return tree


def server(tree):
    return tree['apps']['http']['servers']['account']


def handlers(tree, name):
    """Every handler object named `name` in the server's routes, with the list holding it."""
    return [(route['handle'], h) for route in server(tree)['routes'] for h in route.get('handle', [])
            if h.get('handler') == name]


def write_new(path, data):
    """A fresh 0400 file, written as the launcher writes its copy and record (O_EXCL)."""
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o400)
    with os.fdopen(fd, 'wb') as out:
        out.write(data)


def rewrite_record(private, bump=None, sha256=None):
    """S-rec: record.json rewritten with the copy's current identity and sha256, then one
    field moved by one (`bump`) or the digest replaced (`sha256`)."""
    private = Path(private)
    copy = private / 'edge.json'
    record = json.loads((private / 'record.json').read_bytes())
    st = os.lstat(copy)
    record.update(dev=st.st_dev, ino=st.st_ino, size=st.st_size, mtime_ns=st.st_mtime_ns,
                  ctime_ns=st.st_ctime_ns, sha256=hashlib.sha256(copy.read_bytes()).hexdigest())
    if bump:
        record[bump] += 1
    if sha256:
        record['sha256'] = sha256
    (private / 'record.json').unlink()
    write_new(private / 'record.json', json.dumps(record, sort_keys=True).encode())


def replace_copy(private, data):
    """The trusted edge uid replaces the copy with `data` (0400, one link), then S-rec."""
    (Path(private) / 'edge.json').unlink()
    write_new(Path(private) / 'edge.json', data)
    rewrite_record(private)


def restart(edge, args, process_state, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, gate=GATE):
    """S-exec: the pinned Caddy started with `args` (argv[1:]) and a stopped Caddy's exact
    environ, rlimits and cwd, fds 1 and 2 as given; the gate's (exit, stderr) on its pingback,
    (None, b'') when it never pinged."""
    environ, rlimits, cwd = process_state

    def apply_rlimits():
        for kind, value in rlimits.items():
            resource.setrlimit(kind, value)
    process = subprocess.Popen([os.environ['SUBATHON_SESSION010_CADDY'], *args], env=environ, cwd=cwd,
                               stdin=subprocess.DEVNULL, stdout=stdout, stderr=stderr, preexec_fn=apply_rlimits)
    try:
        connection = accept_ping(edge.pingback, process)
        if connection is None:
            return None, b''
        with connection:
            return gate_line(process.pid, connection, edge.env, gate)
    finally:
        process.terminate()
        process.wait(timeout=10)
