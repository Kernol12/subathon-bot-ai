# SPDX-License-Identifier: GPL-3.0-or-later
"""Admit one Caddy process, hand its PID to systemd and exit."""
import ipaddress
import json
from pathlib import Path
import re
import resource
import socket
import subprocess
import time

import preflight

EDGE = Path("/etc/subathon/edge")
RUNTIME = Path("/run/subathon-edge")
CAPS = {"nofile", "memory_max", "threads_max"}
LABEL = r"[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?"


def valid(settings, *, limits, isolated):
    if (isolated is not True or not isinstance(settings, dict) or not isinstance(limits, dict)
            or settings.keys() != CAPS | {"authority", "bind", "port", "upstream"}):
        return False
    for cap in CAPS:
        if (type(settings[cap]) is not int or settings[cap] <= 0
                or type(limits.get(cap)) is not int or settings[cap] != limits[cap]):
            return False
    host = settings["authority"]
    try:
        bind = str(ipaddress.IPv4Address(settings["bind"]))
    except ValueError:
        return False
    return (isinstance(host, str) and len(host) <= 253
            and re.fullmatch(rf"{LABEL}(?:\.{LABEL})+", host) is not None
            and bind == settings["bind"] and type(settings["port"]) is int
            and settings["port"] == 443 and settings["upstream"] == "127.0.0.1:18080"
            and settings["nofile"] >= 256)


def service_limits():
    """Require unified cgroups with all three controllers and a one-CPU quota."""
    soft, hard = resource.getrlimit(resource.RLIMIT_NOFILE)
    group = Path("/sys/fs/cgroup/system.slice/subathon-edge.service")
    if soft != hard or "0::/system.slice/subathon-edge.service" not in (
            Path("/proc/self/cgroup").read_text().splitlines()):
        raise ValueError("unexpected service limits")
    memory = int((group / "memory.max").read_text())
    tasks = int((group / "pids.max").read_text())
    quota, period = map(int, (group / "cpu.max").read_text().split())
    if quota != period or period <= 0:
        raise ValueError("unexpected CPU quota")
    # A stricter slice also constrains this service.
    for name, limit in (("memory.max", memory), ("pids.max", tasks)):
        parent = (group.parent / name).read_text().strip()
        if parent != "max" and int(parent) < limit:
            raise ValueError("stricter slice limit")
    quota, period = (group.parent / "cpu.max").read_text().split()
    if quota != "max" and int(quota) < int(period):
        raise ValueError("stricter slice quota")
    return {"nofile": soft, "memory_max": memory, "threads_max": tasks}


def start(settings, *, runtime, tls, profile, caddy, timeout, popen):
    """Run the admitted launch/ready pair with already checked deployment inputs."""
    deadline = time.monotonic() + timeout
    launch = gate = None
    published = False
    try:
        if any(runtime.iterdir()):
            return False
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            pingback = f"127.0.0.1:{listener.getsockname()[1]}"
            if pingback == settings["upstream"]:
                return False
            env = {"SUBATHON_EDGE_" + name.upper(): str(value)
                   for name, value in settings.items()}
            env.update(SUBATHON_EDGE_CERT=str(tls / "fullchain.pem"),
                       SUBATHON_EDGE_KEY=str(tls / "privkey.pem"),
                       SUBATHON_EDGE_PRIVATE=str(runtime / "private"),
                       SUBATHON_EDGE_PINGBACK=pingback)
            launch = popen([profile / "launch", caddy, profile / "caddy.json"],
                           env=env, stdin=subprocess.DEVNULL)
            while launch.poll() is None:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    return False
                listener.settimeout(min(0.1, remaining))
                try:
                    connection, _ = listener.accept()
                    break
                except TimeoutError:
                    continue
            else:
                return False

        with connection:
            gate = popen([profile / "ready", str(launch.pid)], env=env, stdin=connection)
            if gate.wait(timeout=deadline - time.monotonic()) != 0:
                return False
        pending = runtime / "caddy.pid.new"
        with pending.open("x") as pidfile:
            pidfile.write(f"{launch.pid}\n")
        if launch.poll() is not None or time.monotonic() >= deadline:
            return False
        pending.rename(runtime / "caddy.pid")
        published = True
        return True
    except (OSError, subprocess.TimeoutExpired):
        return False
    finally:
        if not published:
            for child in (gate, launch):
                if child is not None and child.poll() is None:
                    child.kill()
                    child.wait()


def unique(pairs):
    obj = dict(pairs)
    if len(obj) != len(pairs):
        raise ValueError("duplicate setting")
    return obj


def main():
    with (EDGE / "edge.json").open("rb") as source:
        raw = source.read(4097)
    if len(raw) > 4096:
        return False
    settings = json.loads(raw.decode("utf-8"), object_pairs_hook=unique)
    if not valid(settings, limits=service_limits(), isolated=preflight.isolated()):
        return False
    return start(settings, runtime=RUNTIME, tls=EDGE / "tls", profile=preflight.RELEASE / "caddy",
                 caddy=preflight.RELEASE / "bin/caddy", timeout=15, popen=subprocess.Popen)


if __name__ == "__main__":
    try:
        accepted = main()
    except (OSError, ValueError, RecursionError):
        accepted = False
    if not accepted:
        raise SystemExit("edge startup refused")
