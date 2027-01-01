# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds the image of deploy/docker once and tries it (#1498). Only the disposable deployment-assembled VM runs this.

The log gets case names, exit codes, file names of the image and times, never the output of a program.
"""
from collections import Counter
import json
import os
from pathlib import Path
import platform
import re
import resource
import select
import signal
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


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def run(step, *command, code=0, **options):
    """Runs a command and keeps its output private. `code` None leaves the exit code to the caller."""
    try:
        done = subprocess.run(command, stdin=subprocess.DEVNULL, capture_output=True, timeout=60, **options)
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
    return path.read_bytes(), info.st_uid, info.st_gid, info.st_mode, info.st_size, info.st_mtime_ns


def contain(step, user, *arguments):
    """Runs the image in a fresh container without a network, rights or a writable file system except /tmp."""
    return run(step, "docker", "run", "--pull=never", "--rm", f"--name={CONTAINER}", "--network=none", "--read-only",
               "--cap-drop=ALL", "--security-opt=no-new-privileges", "--ulimit=core=0:0",
               "--ulimit=memlock=262144:262144", "--log-driver=none", f"--user={user}",
               "--tmpfs=/tmp:rw,noexec,nosuid,nodev,mode=1777,size=64m", *arguments, code=None)


def check_libraries(image, user):
    """The loader of the image finds every library of the program and the plugins. The log gets only missing names."""
    start, missing, failed = time.monotonic(), set(), []
    for file in ("bin/subathon-server", "plugins/sqldrivers/libqsqlite.so", "plugins/tls/libqopensslbackend.so"):
        # As ldd asks. With --list the loader stops at the first missing library.
        done = contain("libraries", user, "--env=LD_TRACE_LOADED_OBJECTS=1", "--entrypoint=/lib64/ld-linux-x86-64.so.2",
                       image, f"/opt/subathon/{file}")
        for name in re.findall(rb"(?m)^(.*) not found", done.stdout):
            match = re.fullmatch(rb"\s*([\w.+-]+) =>", name)
            missing.add(match[1].decode() if match else "unreadable name")
        if done.returncode != 0 or not re.search(rb"(?m)^\s*libc\.so\.6 => /", done.stdout):
            failed.append(f"{file} exit {done.returncode}")
    require(not missing, f"libraries: the loader does not find {', '.join(sorted(missing))}")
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


def clean_up(tag):
    """Removes the container and the image, each also if the other removal fails, and returns what went wrong."""
    failed = []
    for kind, name in (("container", CONTAINER), ("image", tag)):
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
    # make-backup refuses a store below /tmp, and the path of the console socket must be short.
    with tempfile.TemporaryDirectory(dir=Path.home()) as folder:
        work = Path(folder)
        try:
            image = build(work, tag)
            check_inventory(work, image)
            print(f"inventory: ok, {len(EXPECTED)} files, {time.monotonic() - start:.1f} s", flush=True)
            user, stranger = f"{os.getuid()}:{os.getgid()}", f"{os.getuid() + 1}:{os.getgid() + 1}"
            check_libraries(image, user)
            complete, incomplete, readable, own, other = make_backups(work)
            opens = "Your recovery key opens this backup file. "
            check(image, "complete", complete, own, user, 0, out=opens + "This backup can be read again.\n")
            check(image, "incomplete", incomplete, own, user, 2, out=opens + "The database inside was not checked.\n"
                  "This backup is incomplete.\nThe configuration file is missing or not valid.\n")
            check(image, "other key", complete, other, user, 1, err="This backup may need another recovery key.\n")
            check(image, "other account", readable, own, stranger, 1, err="Check the recovery key file. "
                  "Only your account may have access to it (chmod 600).\n")
        except BaseException:
            clean_up(tag)
            raise  # The first error stays the reported one.
        failed = clean_up(tag)
        require(not failed, "; ".join(failed))
    print(f"total: {time.monotonic() - start:.1f} s")


if __name__ == "__main__":
    main()
