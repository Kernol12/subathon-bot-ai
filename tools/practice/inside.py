#!/usr/bin/python3 -IB
# SPDX-License-Identifier: GPL-3.0-or-later
"""inside.py: runs in the closed area that ./try start made (copy at /r, its data at /r/state).

It first proves that the area has no way out. Only then it makes the TEST data (first start), starts the
invented services, edge, server and desktop program, and runs the lines that ./try passes on. The end of
the input stops everything. This is a practice area, never an example of a real installation.
"""
import array
from contextlib import contextmanager
import fcntl
import http.client
import ipaddress
import json
import os
from pathlib import Path
import re
import select
import socket
import struct
import subprocess
import sys
import time
import urllib.parse
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # the checked copy only
import services

R, S = Path("/r"), Path("/r/state")
HOST, INSTALLATION = "test.example", "TEST-practice"
SERVER_RUN, EDGE_RUN, WORK = Path("/tmp/server"), Path("/tmp/edge"), Path("/tmp/pki")
SERVER = "/r/bin/subathon-server"
DAYS = "365"
LIMIT = {"obs": 20, "desktop": 10, "edge": 10, "server": 20}  # the order and the seconds of an orderly end
USAGE = "Commands: sub, gift, resub, cheer, tip, repeat, cut twitch, cut se, b (open OBS), c (new setup code)."
DRAWING = {"QT_QPA_PLATFORM": "wayland", "QT_QUICK_BACKEND": "software", "LIBGL_ALWAYS_SOFTWARE": "1",
           "__EGL_VENDOR_LIBRARY_FILENAMES": "/usr/share/glvnd/egl_vendor.d/50_mesa.json",
           "__GLX_VENDOR_LIBRARY_NAME": "mesa"}  # without a graphics card
PROCS = {}


class Failed(Exception):
    """One fixed sentence for the owner's terminal, never the output of a program."""


@contextmanager
def step(name):
    """Any failure in here ends the start with the name of the step and nothing about the cause."""
    try:
        yield
    except Exception:
        raise Failed(f"The practice did not start. The failed step is: {name}.") from None


def say(text):
    print(text, flush=True)


def evidence():
    """The raw facts about this network, read from the kernel. Nothing here sends anything."""
    sockets = [fd for fd in os.listdir("/proc/self/fd") if os.path.exists(f"/proc/self/fd/{fd}")
               and os.readlink(f"/proc/self/fd/{fd}").startswith("socket:")]
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        flags = {}
        for _, name in socket.if_nameindex():  # SIOCGIFFLAGS, also of interfaces that are down
            answer = fcntl.ioctl(probe, 0x8913, struct.pack("16s24x", name.encode()))
            flags[name], = struct.unpack_from("H", answer, 16)
        room = array.array("B", bytes(40 * 256))  # SIOCGIFCONF: every IPv4 address, also of those
        size = struct.unpack_from("i", fcntl.ioctl(probe, 0x8912, struct.pack("iL", len(room), room.buffer_info()[0])))[0]
    if size >= len(room):
        raise ValueError
    addresses = [(room[at:at + 16].tobytes().split(b"\0")[0].decode(), room[at + 20:at + 24].tobytes())
                 for at in range(0, size, 40)]
    for line in Path("/proc/net/if_inet6").read_text().splitlines():
        addresses.append((line.split()[5], bytes.fromhex(line.split()[0])))
    return {"parent": os.environ.get("PRACTICE_PARENT_NETWORK", ""), "own": os.readlink("/proc/self/ns/net"),
            "sockets": sockets, "flags": flags, "addresses": addresses,
            "ipv4": Path("/proc/net/route").read_text(), "ipv6": Path("/proc/net/ipv6_route").read_text()}


def isolated(facts):
    """True only for a network of its own with an active loopback, nothing else in use and no route out.

    Some kernels add tunnels to every new network. They may stay while they are down and have no address.
    """
    name = re.compile(r"net:\[[0-9]+\]")
    if (not name.fullmatch(facts["parent"]) or not name.fullmatch(facts["own"])
            or facts["parent"] == facts["own"] or facts["sockets"]):
        return False
    if (facts["flags"].get("lo", 0) & 9 != 9  # IFF_UP and IFF_LOOPBACK
            or any(flags & 1 for name, flags in facts["flags"].items() if name != "lo")
            or any(name != "lo" or not ipaddress.ip_address(raw).is_loopback for name, raw in facts["addresses"])):
        return False
    if [line.split()[:3] for line in facts["ipv4"].splitlines()] != [["Iface", "Destination", "Gateway"]]:
        return False
    for line in facts["ipv6"].splitlines():  # ::1 itself, or an entry that refuses (RTF_REJECT)
        target, length, *_, flags, interface = line.split()
        if interface != "lo" or not (int(flags, 16) & 0x200 or (int(target, 16), length) == (1, "80")):
            return False
    return True


def check_names():
    """The five names lead to this area. The files of the area answer, there is no other resolver."""
    for name, address in {HOST: "127.0.0.1", **services.ADDRESSES}.items():
        if {item[4][0] for item in socket.getaddrinfo(name, 443, type=socket.SOCK_STREAM)} != {address}:
            raise ValueError(name)


def tool(*arguments):
    """Run openssl or certutil; a failure ends the start."""
    return subprocess.run(arguments, cwd=WORK, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=60,
                          check=True).stdout


def certificate_files():
    yield HOST, S / "edge/tls/fullchain.pem", S / "edge/tls/privkey.pem"
    for name in services.ADDRESSES:
        yield name, S / f"services/{name}.pem", S / f"services/{name}.key"


def make_certificates():
    """One authority for this copy and five leaves. The key of the authority is gone after this."""
    new = ("openssl", "req", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes")
    tool(*new, "-x509", "-keyout", "ca.key", "-out", "ca.pem", "-days", DAYS, "-subj", "/CN=TEST practice CA",
         "-addext", "basicConstraints=critical,CA:TRUE", "-addext", "keyUsage=critical,keyCertSign,cRLSign",
         "-addext", "subjectKeyIdentifier=hash")
    for name, chain, key in certificate_files():
        (WORK / "leaf.ext").write_text(
            "basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=serverAuth\n"
            f"subjectAltName=DNS:{name}\nsubjectKeyIdentifier=hash\nauthorityKeyIdentifier=keyid\n")
        tool(*new, "-keyout", "leaf.key", "-out", "leaf.csr", "-subj", f"/CN={name}")
        tool("openssl", "x509", "-req", "-in", "leaf.csr", "-CA", "ca.pem", "-CAkey", "ca.key", "-days", DAYS,
             "-set_serial", "0x" + os.urandom(8).hex(), "-extfile", "leaf.ext", "-out", "leaf.pem")
        chain.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        for source, target in (("leaf.pem", chain), ("leaf.key", key)):
            write(target, (WORK / source).read_bytes(), 0o400)
    (WORK / "ca.key").unlink()
    authority = (WORK / "ca.pem").read_bytes()
    digest = tool("openssl", "x509", "-hash", "-noout", "-in", "ca.pem").strip()
    write(S / "ca.pem", authority, 0o400)
    for name in (f"certs/{digest}.0", "certs/ca-certificates.crt", "cert.pem"):  # /etc/ssl of this area
        write(S / "ssl" / name, authority, 0o444)
    store = S / "home/.pki/nssdb"
    store.mkdir(mode=0o700, parents=True)
    tool("certutil", "-N", "-d", f"sql:{store}", "--empty-password")
    tool("certutil", "-A", "-d", f"sql:{store}", "-n", "TEST-practice-ca", "-t", "C,,", "-i", "ca.pem")


def write(path, data, mode):
    """A new file with exactly this mode, safe on the disk; an existing one is never replaced."""
    with open(path, "xb") as out:
        out.write(data)
        out.flush()
        os.fsync(out.fileno())
    path.chmod(mode)


def server_file(example):
    """The practice settings: the shipped example with TEST names, three targets and one amount per event."""
    def action(name, unit, target, fixed):
        return {"action_ref": name, "version_ref": "1",
                "delta": {"unit": unit, "target_ref": target, "fixed": fixed}}
    actions = [action("TEST-time", "milliseconds", "TEST-timer", "60000"),
               action("TEST-points", "micro_points", "TEST-track", "1000000")]
    example["timer"]["timer_ref"] = "TEST-timer"
    example["providers"] = {"streamelements": {"settlement_policy": "accept_provider_settlement",
                                               "channel_id": services.ROOM},
                            "twitch": {"installation_callback_url": services.CALLBACK}}
    example["milestones"] = {"track_ref": "TEST-track", "targets": [
        {"milestone_ref": f"TEST-target-{points}", "target_points": points} for points in ("5", "20", "100")]}
    support, = example["rules"]["definitions"]
    support.update(rule_ref="TEST-support", name="TEST support", actions=actions,
                   description="One minute and one point for a sub, a gift, a resub or 100 Bits")
    support["triggers"].append({"kind": "gift_bundle", "condition": [
        {"count": {"field": "gift_count", "op": "at_least", "value": 1}}]})
    tip = support | {"rule_ref": "TEST-tip", "name": "TEST tip", "triggers": [
        {"kind": "payment_received", "condition": [
            {"all": [1, 2]}, {"text": {"field": "payment_kind", "op": "equal", "value": "tip"}},
            {"money": {"field": "source_amount", "op": "at_least", "amount": "1", "currency": "EUR"}}]}],
        "description": "One minute and one point for a tip, once the server counts tips"}
    example["rules"]["definitions"].append(tip)
    return example


def deployment_record(template):
    """The record of the same build with its three open fields filled; every other line stays."""
    fields = {"installation_ref": INSTALLATION.encode().hex(), "authority": HOST, "isolation": "10001"}
    for name, value in fields.items():
        if template.count(f"\n{name}=<required>\n") != 1:
            raise ValueError(name)
        template = template.replace(f"\n{name}=<required>\n", f"\n{name}={value}\n")
    return template


def make_site():
    """Settings, record, credential key, empty store, OBS settings and the counter of the starts."""
    for name in ("server", "keys"):
        (S / name).mkdir(mode=0o700)
    settings = server_file(json.loads((R / "server.example.json").read_bytes()))
    write(S / "server/server.json", (json.dumps(settings, indent=2) + "\n").encode(), 0o400)
    write(S / "server/record", deployment_record((R / "bin/deployment.release").read_text()).encode(), 0o400)
    write(S / "keys/credential.key", b"SKP1" + os.urandom(16) + os.urandom(32), 0o400)
    write(S / "server/store.sqlite", b"", 0o600)
    obs = S / "home/.config/obs-studio"  # its parent exists: the browser profile below it is in memory
    obs.mkdir(parents=True, exist_ok=True)
    write(obs / "global.ini", b"[General]\nBrowserHWAccel=false\n", 0o600)
    write(S / "generation", b"0\n", 0o600)


def next_generation():
    """Reserve a number that no start of this copy has used, before anything can use it."""
    number = int((S / "generation").read_text()) + 1
    pending = S / "generation.new"
    pending.unlink(missing_ok=True)  # left by a start that was cut off here
    write(pending, f"{number}\n".encode(), 0o600)
    os.replace(pending, S / "generation")
    return number


def runtime(name, **more):
    return dict(os.environ, LD_LIBRARY_PATH=f"/r/{name}/lib", QT_PLUGIN_PATH=f"/r/{name}/plugins", **more)


def spawn(name, arguments, environment):
    PROCS[name] = subprocess.Popen(arguments, env=environment, stdin=subprocess.DEVNULL,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def running(name):
    return name in PROCS and PROCS[name].poll() is None


def start_edge():
    """The shipped gate starts and admits Caddy; only the name in the example settings changes."""
    EDGE_RUN.mkdir(mode=0o700)
    sys.path.insert(0, str(R / "native"))
    import edge_start
    helpers = []

    def popen(*arguments, **options):
        helpers.append(subprocess.Popen(*arguments, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **options))
        return helpers[-1]
    settings = json.loads((R / "native/edge.example.json").read_text()) | {"authority": HOST}
    if not edge_start.start(settings, runtime=EDGE_RUN, tls=S / "edge/tls", profile=R / "caddy",
                            caddy=R / "bin/caddy", timeout=15, popen=popen):
        raise ValueError("not admitted")
    pid = int((EDGE_RUN / "caddy.pid").read_text())
    PROCS["edge"] = next(child for child in helpers if child.pid == pid)


def negotiate():
    """True when the server answers through the edge with the certificate of this copy."""
    body = json.dumps({"supported_versions": ["api.v1"], "required_capabilities": []}).encode()
    request = urllib.request.Request(f"https://{HOST}/api/v1/negotiate", body,
                                     {"Content-Type": "application/json", "Origin": "https://" + HOST})
    try:  # /etc/ssl of this area holds only the authority of this copy
        with urllib.request.urlopen(request, timeout=5) as answer:
            return answer.status == 200
    except (OSError, http.client.HTTPException):
        return False


def start_server():
    SERVER_RUN.mkdir(mode=0o700)
    spawn("server", [SERVER, "--configuration", str(S / "server/server.json"),
                     "--database", str(S / "server/store.sqlite"), "--installation", INSTALLATION,
                     "--credential-key", str(S / "keys/credential.key"), "--runtime-directory", str(SERVER_RUN),
                     "--deployment", str(S / "server/record")], runtime("server"))
    wait_for(negotiate)


def wait_for(check, seconds=30):
    end = time.monotonic() + seconds
    while not check():
        if time.monotonic() > end or not running("server"):
            raise TimeoutError
        time.sleep(0.5)


def console(command, *values):
    """The answer of one console command. Values go only to its private input, one per line."""
    try:
        return subprocess.run([SERVER, command, "--runtime-directory", str(SERVER_RUN)], env=runtime("server"),
                              input="".join(value + "\n" for value in values), stdout=subprocess.PIPE,
                              stderr=subprocess.DEVNULL, text=True, timeout=40).stdout
    except subprocess.TimeoutExpired:
        return ""


def callback(answer):
    """What the browser would bring back from Twitch for this sign-in address. It is never opened."""
    address = urllib.parse.urlsplit(answer.removeprefix("authorize: ").rstrip("\n"))
    query = dict(pairs := urllib.parse.parse_qsl(address.query, strict_parsing=True))
    state = query.pop("state", "")
    if (address[:3] != ("https", "id.twitch.tv", "/oauth2/authorize") or len(pairs) != 6 or not state
            or query != {"client_id": services.CLIENT, "force_verify": "true", "response_type": "code",
                         "redirect_uri": services.CALLBACK, "scope": " ".join(services.SCOPES)}):
        raise ValueError("sign-in address")
    return services.CALLBACK + "?" + urllib.parse.urlencode({"code": services.CODE, "state": state})


def expect(want, command, *values):
    if console(command, *values) != want:
        raise ValueError(command)


def provision(first):
    """Connect the invented accounts once; every start then waits until the saved Twitch link is healthy."""
    def status(application, broadcaster, login=""):
        want = f"application: {application}\ncallback: configured\nbroadcaster: {broadcaster}\n{login}"
        wait_for(lambda: console("twitch-status") == want)

    with step("Twitch setup"):
        if first:
            status("absent", "absent")
            expect("validated\n", "twitch-application", services.CLIENT, services.CLIENT_PROOF)
            expect(f"linked: {services.LOGIN}\n", "twitch-complete", callback(console("twitch-link")))
        status("validated", "healthy", f"login: {services.LOGIN}\n")
    if first:
        with step("StreamElements setup"):
            expect("stored\n", "streamelements-jwt", services.SE_ACCESS)


def setup_code():
    answer = console("issue-setup-code")
    if answer.startswith("setup code: "):
        say(answer.rstrip("\n"))
        say("Private: enter it in the desktop program under \"Initial owner setup\". Type c for a new one.")
    elif answer == "owner exists\n":
        say("The TEST owner exists already: sign in with its name and password.")
    else:
        say("No setup code was issued. Type c to try again.")


def dispatch(word, world):
    """Run one line of the owner."""
    if word == "c":
        setup_code()
    elif word == "b" and running("obs"):
        say("OBS is already open.")
    elif word == "b":
        spawn("obs", ["/usr/bin/obs", "--disable-updater"], dict(os.environ, **DRAWING))
        say("OBS is opening. This can take a while: it draws without the graphics card.")
    else:
        say(world.command(word) or USAGE)


def serve(world):
    """Run the lines until the input ends; without edge, server or services nothing may go on."""
    pending = b""
    while True:
        readable = select.select([0], [], [], 1.0)[0]
        if world.failed or not running("edge") or not running("server"):
            raise Failed("The edge, the server or a TEST service has ended by itself.")
        for name, again in (("obs", "Type b"), ("desktop", "Run ./try stop and ./try start")):
            if name in PROCS and not running(name):
                del PROCS[name]
                say(f"The {name} window was closed. {again} to open it again.")
        if readable:
            data = os.read(0, 4096)
            if not data:
                return
            *lines, pending = (pending + data).split(b"\n")
            for line in lines:
                dispatch(line.decode("ascii", "replace"), world)


def end_all(world):
    for name, limit in LIMIT.items():
        if running(name):
            PROCS[name].terminate()
            try:
                PROCS[name].wait(limit)
            except subprocess.TimeoutExpired:
                say(f"The {name} did not end in time and was ended.")
                PROCS[name].kill()
                PROCS[name].wait()
    if world:
        world.stop()


def practice():
    """Everything after the proof of isolation."""
    world = None
    try:
        with step("names of this area"):
            check_names()
        first = not (S / "COMPLETE").exists()
        with step("certificates"):
            WORK.mkdir(mode=0o700)
            if first:
                say("First start: making the TEST certificates (365 days), the store and the TEST accounts …")
                make_certificates()
            for name, chain, _ in certificate_files():
                tool("openssl", "verify", "-CAfile", str(S / "ca.pem"), "-verify_hostname", name, str(chain))
        with step("settings and practice data"):
            if first:
                make_site()
            world = services.Services(next_generation())
        with step("invented Twitch and StreamElements"):
            world.start(S / "services")
        with step("web access (Caddy)"):
            start_edge()
        with step("server program"):
            start_server()
        provision(first)
        if first:
            write(S / "COMPLETE", b"TEST practice first start complete\n", 0o400)
        say(f"TEST practice server ready at https://{HOST} (only in this area).")
        setup_code()
        with step("desktop program"):
            spawn("desktop", ["/r/bin/subathon_desktop"],
                  runtime("desktop", QML_IMPORT_PATH="/r/desktop/qml", **DRAWING))
        say(USAGE + " Ctrl+C or ./try stop ends everything.")
        serve(world)
        return 0
    except Failed as failure:
        say(str(failure))
    except (OSError, ValueError):
        say("The practice ended because a program or a file of it failed.")
    finally:
        end_all(world)
    return 1


def main():
    try:
        closed = isolated(evidence())
    except (OSError, ValueError, IndexError):
        closed = False
    if not closed:
        say("Refused: this is not a closed area without a network. Start it only with ./try start.")
        return 1
    os.umask(0o077)
    return practice()


if __name__ == "__main__":
    sys.exit(main())
