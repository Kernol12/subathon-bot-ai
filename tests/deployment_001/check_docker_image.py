# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds the image of deploy/docker once and tries it (#1498). Only the disposable deployment-assembled VM runs this.

The log gets case names, exit codes, file names of the image, times and WORDS, never other output of a program.
"""
from collections import Counter
import contextlib
from datetime import datetime, timedelta
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import resource
import select
import shutil
import signal
import sqlite3
import subprocess
import sys
import tarfile
import tempfile
import time

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO / "deploy/docker"), str(REPO / "tests/tooling")]
import stage
from test_docker_image import EXPECTED, FOLDERS, MODES

SERVER = "/opt/subathon/bin/subathon-server"
NATIVE = {"LD_LIBRARY_PATH": "/opt/subathon/lib:/opt/subathon/qt", "QT_PLUGIN_PATH": "/opt/subathon/plugins"}
CONTAINER = "subathon-check"
# The mounts of the service: the folder of the site, its place in the container and whether it is writable.
MOUNTS = (("server", "/etc/subathon/server", False), ("keys", "/etc/subathon/keys", False),
          ("data", "/var/lib/subathon", True))
RUNTIME = "/run/subathon-server"
# Every line that the loader of glibc writes: a library that it found, the virtual one, itself or a missing one.
FOUND = re.compile(rb"\t(?:[\w.+-]+ => /[\w./+-]+|linux-vdso\.so\.1|/lib64/ld-linux-x86-64\.so\.2) \(0x[0-9a-f]+\)")
MISSING = re.compile(rb"\t([\w.+-]+) => not found")
# What `docker container inspect` must confirm before a service starts.
SETTINGS = {"image": ".Image", "program": ".Path", "arguments": ".Args", "user": ".Config.User",
            "read-only root": ".HostConfig.ReadonlyRootfs", "network": ".HostConfig.NetworkMode",
            "ports": ".HostConfig.PortBindings", "limits": ".HostConfig.Ulimits", "tmpfs": ".HostConfig.Tmpfs",
            "mounts": ".Mounts"}
# The only words of a service that a failure may show.
WORDS = (rb"container\.refused (?:identity|release|configuration|public|credential|data|store|assets|backups|runtime)\b"
         rb"|configuration\.invalid|store\.refused|installation\.missing|clock\.unavailable|startup\.unavailable"
         rb"|host\.refused|server\.ready|Could not use the encryption library|No public key is saved"
         rb"|Could not save the backup|The database cannot be backed up|Backup (?:could not be started|crashed"
         rb"|stopped after one hour|ended with the server|output refused|ended without a message)")
WAKE = 300  # The server makes its first backup so many seconds after it is ready.


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def run(step, *command, code=0, seconds=60, **options):
    """Runs a command and keeps its output private. `code` None leaves the exit code to the caller."""
    try:
        done = subprocess.run(command, stdin=subprocess.DEVNULL, capture_output=True, timeout=seconds, **options)
    except (OSError, subprocess.SubprocessError) as error:
        raise SystemExit(f"{step}: {type(error).__name__}") from None
    require(code in (None, done.returncode), f"{step}: exit {done.returncode}")
    return done


def build(work, tag):
    stage.collect(work / "flat")
    stage.stage(work / "flat", work / "image")
    # Attestations would be a second entry in the saved archive.
    run("image build", "docker", "build", "--network=none", "--pull=false", "--tag", tag,
        "--file", REPO / "deploy/docker/Dockerfile", work / "image",
        env={**os.environ, "BUILDX_NO_DEFAULT_ATTESTATIONS": "1"})
    image, user = run("image", "docker", "image", "inspect", "--format={{.Id}} {{.Config.User}}", tag).stdout.split()
    require(user == b"65532:65532", "image: wrong default user")
    return image.decode()


def check_inventory(work, image):
    """The only layer of the image holds the expected files and their folders, each once."""
    run("image save", "docker", "image", "save", "--output", work / "image.tar", image)
    with tarfile.open(work / "image.tar") as saved:
        manifest = json.load(saved.extractfile("manifest.json"))
        require(len(manifest) == 1 and len(manifest[0]["Layers"]) == 1, "inventory: not one image with one layer")
        with tarfile.open(fileobj=saved.extractfile(manifest[0]["Layers"][0])) as layer:
            entries = [(entry.name.removeprefix("./"), entry) for entry in layer]
    files, folders = (Counter(name for name, entry in entries if entry.isdir() == kind) for kind in (False, True))
    missing, unexpected = Counter(EXPECTED) - files, files - Counter(EXPECTED) + (folders - Counter(FOLDERS))
    require(not missing and not unexpected, f"inventory: missing {sorted(missing)}, unexpected {sorted(unexpected)}")
    modes = {**dict.fromkeys(FOLDERS, 0o755), **MODES}
    wrong = [name for name, entry in entries if not (entry.isdir() or entry.isreg())
             or (entry.uid, entry.gid, entry.mode & 0o7777) != (0, 0, modes[name])]
    require(not wrong, f"inventory: wrong type, owner or mode {wrong}")


def make_store(configuration, database, runtime):
    """Starts the installed server once without a deployment, provider or key and stops it when it is ready."""
    server = subprocess.Popen([SERVER, "--configuration", configuration, "--database", database, "--installation",
                               "example", "--runtime-directory", runtime], env=NATIVE, stdin=subprocess.DEVNULL,
                              stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    try:
        log, deadline = b"", time.monotonic() + 60
        while b"server.ready" not in log:
            left = deadline - time.monotonic()
            require(left > 0 and select.select([server.stderr], [], [], left)[0], "server: not ready in time")
            part = os.read(server.stderr.fileno(), 65536)
            require(part, "server: ended before it was ready")
            log += part
        server.send_signal(signal.SIGTERM)
        server.communicate(timeout=30)
        require(server.returncode == 0, f"server: exit {server.returncode}")
    finally:
        server.kill()
        server.wait()


def make_backups(work):
    """Two recovery keys and a complete and an incomplete backup for the first one."""
    site, state, runtime, own, other = (work / name for name in ("site", "state", "run", "own", "other"))
    for folder in (site, state, runtime, own, other):
        folder.mkdir()
    configuration, database, backups = site / "server.json", state / "store.sqlite", state / "backups"
    configuration.write_bytes((REPO / "deploy/server.example.json").read_bytes())
    make_store(configuration, database, runtime)
    public = re.search(rb"SBK1-\S+|$", run("own key", SERVER, "make-backup-key", cwd=own, env=NATIVE).stdout)[0]
    run("other key", SERVER, "make-backup-key", cwd=other, env=NATIVE)
    run("public key", SERVER, "set-backup-key", "--configuration", configuration, public, env=NATIVE)
    command = SERVER, "make-backup", "--configuration", configuration, "--database", database
    run("complete backup", *command, env=NATIVE)
    configuration.rename(site / "moved.json")
    run("incomplete backup", *command, code=2, env=NATIVE)
    (complete,), (incomplete,) = backups.glob("backup-*Z.sbke"), backups.glob("backup-*Z-incomplete.sbke")
    readable = work / "readable.sbke"
    readable.write_bytes(complete.read_bytes())
    readable.chmod(0o644)
    return complete, incomplete, readable, own / "backup-recovery.key", other / "backup-recovery.key"


def facts(path):
    info = path.stat()
    return (path.read_bytes() if path.is_file() else None, info.st_ino, info.st_uid, info.st_gid, info.st_mode,
            info.st_size, info.st_mtime_ns)


def snapshot(*folders):
    """The facts of every folder and of all that it holds."""
    return {path: facts(path) for folder in folders for path in (folder, *folder.rglob("*"))}


def limits(user):
    """No network, rights or writable file system except /tmp."""
    return ("--pull=never", "--network=none", "--read-only", "--cap-drop=ALL", "--security-opt=no-new-privileges",
            "--ulimit=core=0:0", "--ulimit=memlock=262144:262144", "--log-driver=none", f"--user={user}",
            "--tmpfs=/tmp:rw,noexec,nosuid,nodev,mode=1777,size=64m")


def contain(step, user, *arguments):
    """Runs the image in a fresh container with these limits."""
    return run(step, "docker", "run", "--rm", f"--name={CONTAINER}", *limits(user), *arguments, code=None)


def check_libraries(image, user):
    """The loader of the image finds every library of the program and the plugins. The log gets only missing names."""
    start, missing, unknown, failed = time.monotonic(), set(), [], []
    for file in ("bin/subathon-server", "plugins/sqldrivers/libqsqlite.so", "plugins/tls/libqopensslbackend.so"):
        # As ldd asks. With --list the loader stops at the first missing library.
        done = contain("libraries", user, "--env=LD_TRACE_LOADED_OBJECTS=1", "--entrypoint=/lib64/ld-linux-x86-64.so.2",
                       image, f"/opt/subathon/{file}")
        lines = [line for line in done.stdout.split(b"\n") if line]
        absent = [match[1].decode() for match in map(MISSING.fullmatch, lines) if match]
        found = [line for line in lines if FOUND.fullmatch(line)]
        missing.update(absent)
        if len(absent) + len(found) != len(lines):
            unknown.append(file)
        if done.returncode != 0 or not any(line.startswith(b"\tlibc.so.6 => /") for line in found):
            failed.append(f"{file} exit {done.returncode}")
    require(not missing, f"libraries: the loader does not find {', '.join(sorted(missing))}")
    require(not unknown, f"libraries: unknown line for {', '.join(unknown)}")
    require(not failed, f"libraries: no complete answer for {', '.join(failed)}")
    print(f"libraries: ok, {time.monotonic() - start:.1f} s", flush=True)


def check(image, case, archive, key, user, code, out="", err=""):
    """One offline run in a fresh container with exactly this result and both files unchanged."""
    before, start = (facts(archive), facts(key)), time.monotonic()
    done = contain(case, user, f"--mount=type=bind,src={archive},dst=/archive,readonly",
                   f"--mount=type=bind,src={key},dst=/recovery,readonly",
                   image, "/archive", "--recovery-key", "/recovery")
    same = done.stdout == out.encode(), done.stderr == err.encode()
    require(done.returncode == code and all(same), f"{case}: exit {done.returncode}, expected output {same}")
    require((facts(archive), facts(key)) == before, f"{case}: an input changed")
    print(f"{case}: ok, {time.monotonic() - start:.1f} s", flush=True)


def make_site(work):
    """A new site for container-service and its recovery key, which no service gets."""
    site, own = work / "service", work / "service-key"
    for folder in (own, site, site / "server", site / "keys", site / "data", site / "data/state",
                   site / "data/state/backups", site / "data/assets"):
        folder.mkdir()
    configuration, key = site / "server/server.json", site / "keys/credential.key"
    configuration.write_bytes((REPO / "deploy/server.example.json").read_bytes())
    public = re.search(rb"SBK1-\S+|$", run("service key", SERVER, "make-backup-key", cwd=own, env=NATIVE).stdout)[0]
    run("service public key", SERVER, "set-backup-key", "--configuration", configuration, public, env=NATIVE)
    key.write_bytes(b"SKP1" + os.urandom(16) + os.urandom(32))
    key.chmod(0o400)
    (site / "data/state/store.sqlite").touch(0o600)
    (site / "data/assets/marker").write_text("inert asset")
    return site, own / "backup-recovery.key"


def inspect(step, container, *fields):
    form = ",".join(f"{{{{json {field}}}}}" for field in fields)
    return json.loads(run(step, "docker", "container", "inspect", f"--format=[{form}]", container).stdout)


@contextlib.contextmanager
def service(case, image, user, site, mounts=MOUNTS):
    """The ID of a new container for the service of `site` with exactly `mounts`. It is always removed."""
    name, (uid, gid) = f"subathon-service-{os.urandom(8).hex()}", user.split(":")
    binds = sorted((str(site / part), target, writable) for part, target, writable in mounts)
    try:
        container = run(case, "docker", "create", f"--name={name}", *limits(user),
                        f"--tmpfs={RUNTIME}:rw,noexec,nosuid,nodev,size=16m,uid={uid},gid={gid},mode=0700",
                        *(f"--mount=type=bind,src={source},dst={target}{'' if writable else ',readonly'}"
                          for source, target, writable in binds),
                        f"--entrypoint={SERVER}", image, "container-service", "example").stdout.decode().strip()
        found = dict(zip(SETTINGS, inspect(case, container, *SETTINGS.values())))
        found["ports"] = found["ports"] or {}
        found["limits"] = {one["Name"]: (one["Soft"], one["Hard"]) for one in found["limits"]}
        found["tmpfs"] = sorted(found["tmpfs"])
        found["mounts"] = sorted((one["Source"], one["Destination"], one["RW"]) for one in found["mounts"]
                                 if one["Type"] != "tmpfs")
        wanted = dict(zip(SETTINGS, (image, SERVER, ["container-service", "example"], user, True, "none", {},
                                     {"core": (0, 0), "memlock": (262144, 262144)},
                                     [RUNTIME, "/tmp"], binds)))
        require(found == wanted, f"{case}: other {[name for name in SETTINGS if found[name] != wanted[name]]}")
        yield container
    except BaseException:
        clean_up(("container", name))
        raise  # The first error stays the reported one.
    failed = clean_up(("container", name))
    require(not failed, "; ".join(failed))


def words(log):
    return sorted({word.decode() for word in re.findall(WORDS, log)})


def check_refusals(work, image, user, good):
    """container-service names each fault of its mounts before it starts and changes nothing."""
    start, (server, keys, data) = time.monotonic(), MOUNTS
    for case, category, mounts, change in (
            ("no keys", "credential", (server, data), None),
            ("no data", "data", (server, keys), None),
            ("read-only data", "data", (server, keys, (*data[:2], False)), None),
            ("no store", "store", MOUNTS, lambda site: (site / "data/state/store.sqlite").unlink()),
            ("no public key", "public", MOUNTS, lambda site: (site / "server/backup-public.key").unlink()),
            ("closed backups", "backups", MOUNTS, lambda site: (site / "data/state/backups").chmod(0o500))):
        site = work / case.replace(" ", "-")
        shutil.copytree(good, site)
        if change:
            change(site)
        before = snapshot(site)
        with service(case, image, user, site, mounts) as container:
            done = run(case, "docker", "start", "--attach", container, code=None)
            state = inspect(case, container, ".State.Status", ".State.ExitCode")
            require((done.returncode, done.stdout, done.stderr) == (1, b"", f"container.refused {category}\n".encode())
                    and state == ["exited", 1], f"{case}: exit {done.returncode}, {words(done.stderr)}")
        require(snapshot(site) == before, f"{case}: the site changed")
        print(f"{case}: ok", flush=True)
    print(f"refusals: ok, {time.monotonic() - start:.1f} s", flush=True)


def read_until(step, process, log, done, deadline):
    """Adds the private output of an attached service to `log`, at most 64 KiB, until `done(log)`."""
    while not done(log):
        left = max(0, deadline - time.monotonic())
        ready = select.select([process.stderr, process.stdout], [], [], left)[0]
        require(ready, f"{step}: not in time, {words(log)}")
        part = os.read(ready[0].fileno(), 4096)
        require(part and ready[0] is process.stderr, f"{step}: ended or wrote to stdout, {words(log)}")
        log += part
        require(len(log) <= 65536, f"{step}: too much output")
    require(time.monotonic() <= deadline, f"{step}: too late, {words(log)}")


def serve(case, image, user, site, backup):
    """One start until it is ready, or until its own automatic backup, and one clean stop. Returns its private log."""
    with service(case, image, user, site) as container:
        log, start = bytearray(), time.monotonic()
        process = subprocess.Popen(["docker", "start", "--attach", container], stdin=subprocess.DEVNULL,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        try:
            read_until(case, process, log, lambda log: re.search(rb"(?m)^server\.ready\n", log), start + 60)
            ready = time.monotonic()
            require(len(re.findall(rb"(?m)^listening 127\.0\.0\.1:[1-9]\d*$", log)) == 1
                    and log.count(b"\nauth.unavailable: no edge facts; network sign-in and owner setup are off\n") == 1,
                    f"{case}: wrong listener or sign-in")
            require(process.poll() is None and inspect(case, container, ".State.Status") == ["running"],
                    f"{case}: not running")
            print(f"{case}: ready, {ready - start:.1f} s", flush=True)
            if backup:
                read_until(f"{case} backup", process, log,
                           lambda log: re.search(rb"(?m)^backup\.next_due=.*\n", log), ready + WAKE + 60)
                after = time.monotonic() - start
                require(after >= WAKE, f"{case}: automatic backup too early, {after:.1f} s")
                print(f"{case}: automatic backup after {after:.1f} s", flush=True)
            end = time.monotonic() + 30
            run(case, "docker", "kill", "--signal=SIGTERM", container, seconds=30)
            try:
                out, rest = process.communicate(timeout=max(0, end - time.monotonic()))
            except subprocess.TimeoutExpired:
                raise SystemExit(f"{case}: no stop in time") from None
            state = inspect(case, container, ".State.Status", ".State.ExitCode", ".State.OOMKilled")
            require(process.returncode == 0 and state == ["exited", 0, False] and not out,
                    f"{case}: exit {process.returncode}, {words(rest)}")
        finally:
            process.kill()
            with contextlib.suppress(subprocess.TimeoutExpired):  # The first error stays the reported one.
                process.wait(10)
    return bytes(log + rest)


def check_backup(site, log, user):
    """The four lines of the log, the folder and the whole record belong to one automatic backup. Returns its file."""
    lines = b"".join(re.findall(rb"(?mi)^.*backup.*\n", log))
    named = re.fullmatch(rb"Saved backups/backup-(\d{8}T\d{6}Z)-([0-9a-f]{32})\.sbke\.\nbackup\.last_complete=\1\n"
                         rb"backup\.last_failure=none\nbackup\.next_due=(\d{8}T\d{6}Z)\n", lines)
    require(named, f"automatic backup: other lines, {words(log)}")
    utc, request, due = (text.decode() for text in named.groups())
    form = "%Y%m%dT%H%M%SZ"
    require(datetime.strptime(due, form) == datetime.strptime(utc, form) + timedelta(hours=24),
            "automatic backup: wrong next time")
    folder = site / "data/state/backups"
    archive, record = folder / f"backup-{utc}-{request}.sbke", folder / "requests" / request
    modes = {folder / "stage": 0o40700, folder / "requests": 0o40700, folder / "key-history": 0o100600,
             archive: 0o100600, record: 0o100600}
    found = {path: (path.stat().st_mode, f"{path.stat().st_uid}:{path.stat().st_gid}") for path in folder.rglob("*")}
    require(found == {path: (mode, user) for path, mode in modes.items()}, "automatic backup: other files or rights")

    def digest(*values):
        return hashlib.sha256(b"".join(len(value).to_bytes(4, "big") + value.encode() for value in values)).hexdigest()

    content = archive.read_bytes()
    text = "".join(f"{line}\n" for line in (
        1, request, 1, "automatic", digest("automatic", "14", "store.sqlite", "/etc/subathon/server/server.json",
                                           "/etc/subathon/keys/credential.key"),
        utc, "complete", archive.name, len(content), hashlib.sha256(content).hexdigest(),
        digest("example", "store.sqlite")))
    text += hashlib.sha256(text.encode()).hexdigest() + "\n"
    require(record.read_bytes() == text.encode(), "automatic backup: other record")
    return archive


def installation(work, site):
    """The whole identity row, read from a private copy of the stopped store."""
    with tempfile.TemporaryDirectory(dir=work) as copy:
        for path in (site / "data/state").glob("store.sqlite*"):
            shutil.copyfile(path, Path(copy, path.name))
        with contextlib.closing(sqlite3.connect(Path(copy, "store.sqlite"))) as store:
            rows = store.execute("SELECT installation_ref, session_epoch_ref, revision_ref, * "
                                 "FROM subathon_account_installation").fetchall()
    require(len(rows) == 1 and rows[0][0] == b"example" and rows[0][1] and rows[0][2], "service: other installation")
    return rows


def check_service(work, image, user):
    """The refusals, then two starts of one site with one automatic backup in the first one."""
    site, own = make_site(work)
    check_refusals(work, image, user, site)
    fixed = site / "server", site / "keys", site / "data/assets"
    before = snapshot(*fixed)
    archive = check_backup(site, serve("first start", image, user, site, True), user)
    check(image, "automatic backup", archive, own, user, 0,
          out="Your recovery key opens this backup file. This backup can be read again.\n")
    require(snapshot(*fixed) == before, "first start: a fixed file changed")
    identity, before = installation(work, site), snapshot(*fixed, archive.parent)
    serve("second start", image, user, site, False)
    require(installation(work, site) == identity, "second start: another installation")
    require(snapshot(*fixed, archive.parent) == before, "second start: a fixed file or the backup changed")


def clean_up(*owned):
    """Removes each container or image, also if another removal fails, and returns what went wrong."""
    failed = []
    for kind, name in owned:
        try:
            done = run(f"{kind} clean-up", "docker", kind, "rm", "--force", name, code=None)
            if done.returncode != 0 and f"no such {kind}".encode() not in done.stderr.lower():
                failed.append(f"{kind} clean-up: exit {done.returncode}")
        except SystemExit as error:
            failed.append(str(error))
    return failed


def main():
    require(os.environ.get("GITHUB_ACTIONS") == "true" and os.environ.get("RUNNER_ENVIRONMENT") == "github-hosted"
            and platform.machine() == "x86_64" and platform.freedesktop_os_release().get("VERSION_ID") == "24.04"
            and os.geteuid() != 0, "Only an ordinary user of a hosted Ubuntu 24.04 x86-64 runner may run this.")
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    os.umask(0o077)
    commit = run("commit", "git", "-C", REPO, "rev-parse", "HEAD").stdout.decode().strip()
    tag, start = f"subathon-check:{commit}", time.monotonic()
    owned = ("container", CONTAINER), ("image", tag)
    # make-backup refuses a store below /tmp, and the path of the console socket must be short.
    with tempfile.TemporaryDirectory(dir=Path.home()) as folder:
        work = Path(folder)
        try:
            image = build(work, tag)
            check_inventory(work, image)
            print(f"inventory: ok, {len(EXPECTED)} files, {time.monotonic() - start:.1f} s", flush=True)
            user, stranger = f"{os.getuid()}:{os.getgid()}", f"{os.getuid() + 1}:{os.getgid() + 1}"
            check_libraries(image, user)
            offline = time.monotonic()
            complete, incomplete, readable, own, other = make_backups(work)
            opens = "Your recovery key opens this backup file. "
            check(image, "complete", complete, own, user, 0, out=opens + "This backup can be read again.\n")
            check(image, "incomplete", incomplete, own, user, 2, out=opens + "The database inside was not checked.\n"
                  "This backup is incomplete.\nThe configuration file is missing or not valid.\n")
            check(image, "other key", complete, other, user, 1, err="This backup may need another recovery key.\n")
            check(image, "other account", readable, own, stranger, 1, err="Check the recovery key file. "
                  "Only your account may have access to it (chmod 600).\n")
            print(f"offline checks: ok, {time.monotonic() - offline:.1f} s", flush=True)
            check_service(work, image, user)
        except BaseException:
            clean_up(*owned)
            raise  # The first error stays the reported one.
        failed = clean_up(*owned)
        require(not failed, "; ".join(failed))
    print(f"total: {time.monotonic() - start:.1f} s")


if __name__ == "__main__":
    main()
