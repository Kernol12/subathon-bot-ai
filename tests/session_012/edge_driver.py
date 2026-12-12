#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""SESSION-012 (#606) T2 real-edge driver: one row of session_012_edge_host per process
behind the pinned Caddy 2.10.2 with deploy/caddy/caddy.json (D1 template e0f06e6e...),
started through tests/deployment_007/edge_harness.py unchanged.

The driver starts the producer, reads its READY line, starts the edge in front of the
producer's HTTP listener, sends the row's one request over verified TLS 1.3 / HTTP/1.1,
checks the client's reply (606.15: a refusal's status is unspecified, #1290), writes 'S'
and requires the producer's own exit status. RE09 also scans the producer's output and
Caddy's work tree for the synthetic password and RE05's time values. All data is
synthetic; nothing here prints request bytes or child output.
"""
import argparse
import importlib.util
from pathlib import Path
import queue
import re
import subprocess
import sys
import threading

HERE = Path(__file__).resolve().parent
_spec = importlib.util.spec_from_file_location(
    'edge_harness', HERE.parent / 'deployment_007' / 'edge_harness.py')
harness = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(harness)

PASSWORD = b'synthetic-pw'  # T1's simulated password producer
# RE05: client-supplied times naming later instants; the producer must not read them (TB11).
TIMES = (b'Date: Fri, 01 Jan 2027 00:00:59 GMT', b'X-Request-Start: t=99000',
         b'Cookie: started=99000')
ADMITTED = {'RE01_admitted', 'RE03c_shipped_control'}  # 200 with the consumer's reply
TIMED = {'RE05_client_time_input', 'RE09_no_copy_in_output'}


class Failure(Exception):
    pass


def require(condition, message):
    if not condition:
        raise Failure(message)


def request(row):
    fields = [b'Authorization: ' + harness.BEARER]
    if row in TIMED:
        fields.extend(TIMES)
    return harness.request(*fields)


def lines_of(stream, sink):
    for raw in stream:
        sink.put(raw)


def scan(blobs, needles):  # PASSWORD anywhere; time values as whole [A-Za-z0-9_-] tokens
    return [n for n in needles for blob in blobs
            if n in (blob if n == PASSWORD else re.split(rb'[^A-Za-z0-9_-]+', blob))]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--producer', required=True)
    parser.add_argument('--row', required=True)
    args = parser.parse_args()
    child = subprocess.Popen([args.producer, args.row], stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    out, err = queue.Queue(), queue.Queue()  # each pipe has one reader only (T606T2B-6)
    readers = [threading.Thread(target=lines_of, args=pipe, daemon=True)
               for pipe in ((child.stdout, out), (child.stderr, err))]
    for thread in readers:
        thread.start()
    edge = None
    seen = []
    try:
        port = None
        while port is None:
            line = out.get(timeout=30)
            seen.append(line)
            if line.startswith(b'SESSION012_READY ' + args.row.encode() + b' http='):
                port = int(line.rsplit(b'=', 1)[1])
        edge = harness.Edge(upstream=f'{harness.ADDRESS}:{port}')
        require(edge.gate() is True, 'edge readiness')
        response = edge.send(request(args.row))
        scripted = (response.status, response.body) == (200, b'env')  # the admission's reply
        require(scripted if args.row in ADMITTED else not scripted, f'{args.row}: client reply')
        files = [p.read_bytes() for p in edge.work.rglob('*') if p.is_file()]
        child.stdin.write(b'S')
        child.stdin.close()
        child.wait(timeout=30)
        for thread in readers:  # EOF follows the exit; then both queues hold all output
            thread.join(timeout=5)
        if args.row == 'RE09_no_copy_in_output':
            require(not any(t.is_alive() for t in readers), 'FIXTURE: output capture')
            found = scan([*seen, *out.queue, *err.queue, *files], [PASSWORD, b'99000', b'2027'])
            require(not found, 'RE09_no_copy_in_output')
        require(child.returncode == 0, f'{args.row}: producer assertion')
    finally:
        if edge is not None:
            edge.close()
        if child.poll() is None:
            child.kill()
            child.wait(timeout=5)
    print(f'{args.row}: passed')


if __name__ == '__main__':
    try:
        main()
    except (Failure, queue.Empty, subprocess.TimeoutExpired) as error:
        print(f'FAILED: {error}' if isinstance(error, Failure) else f'FAILED: {type(error).__name__}')
        sys.exit(1)
