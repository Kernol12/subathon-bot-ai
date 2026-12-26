#!/usr/bin/python3 -B
# SPDX-License-Identifier: GPL-3.0-or-later
"""Make one practice copy: ./staging of a builder and this checkout -> a new ./TEST-practice.

Run it without arguments in a private folder outside the checkout (README.md). It downloads nothing,
changes nothing that exists and never makes a second copy over a first one.
"""
import hashlib
from importlib.machinery import SourceFileLoader
from importlib.util import module_from_spec, spec_from_loader
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True


def load(path):
    """A try program as a module; its name has no .py."""
    module = module_from_spec(spec_from_loader("practice_try", SourceFileLoader("practice_try", str(path))))
    module.__loader__.exec_module(module)
    return module


launcher = load(Path(__file__).with_name("try"))

# What the builder stages. Libraries, plugins and QML modules may have any name in their folders.
STAGED = re.compile(r"REVISION|bin/(subathon-server|subathon_desktop|caddy|deployment\.release)"
                    r"|(server|desktop)/(lib|plugins)/.+|desktop/qml/.+")
NEEDED = ("REVISION", "bin/subathon-server", "bin/subathon_desktop", "bin/caddy", "bin/deployment.release",
          "server/plugins/sqldrivers/libqsqlite.so", "server/plugins/tls/libqopensslbackend.so",
          "desktop/plugins/tls/libqopensslbackend.so", "server/lib/libQt6Core.so.6", "desktop/lib/libQt6Core.so.6",
          "desktop/plugins/platforms/libqwayland.so", "desktop/plugins/wayland-shell-integration/libxdg-shell.so",
          "desktop/qml/QtQuick/qmldir")
# What comes unchanged from this checkout: place in the copy and place here.
SHIPPED = {Path(name).name: name for name in (
    "tools/practice/try", "tools/practice/inside.py", "tools/practice/services.py", "tools/practice/README.md",
    "deploy/server.example.json")}
SHIPPED |= {name: f"deploy/{name}" for name in (
    "caddy/caddy.json", "caddy/launch", "caddy/ready", "caddy/edge_admission.py", "native/edge_start.py",
    "native/preflight.py", "native/layout.json", "native/edge.example.json")}


def refuse(text):
    sys.exit(f"No copy was made: {text}.")


def git(*arguments):
    return subprocess.run(["git", "-C", str(ROOT), *arguments], check=True, stdout=subprocess.PIPE, text=True).stdout


def staged_sums(staging):
    """The builder's list, after every staged file, its revision and its deployment record were checked."""
    if staging.is_symlink() or sorted(os.listdir(staging)) != ["REVISION", "SHA256SUMS", "bin", "desktop", "server"]:
        refuse("./staging does not have the layout of the README")
    sums = launcher.read_sums(os.open(staging, os.O_RDONLY | os.O_DIRECTORY))
    if problem := launcher.check_files(staging, sums):
        refuse(f"./staging is not complete: {problem}")
    if bad := [name for name in sums if not STAGED.fullmatch(name)] + [name for name in NEEDED if name not in sums]:
        refuse(f"./staging has too much or too little: {bad[0]!a}")
    if ((staging / "REVISION").read_text() != git("rev-parse", "HEAD")
            or git("status", "--porcelain", "--", "deploy", "tools/practice")):
        refuse("./staging was not built from this unchanged checkout")
    record = (staging / "bin/deployment.release").read_text()
    template = re.escape((ROOT / "deploy/native/deployment.release.in").read_text())
    if not re.fullmatch(re.sub(r"@\w+@", "[0-9a-f]{64}", template), record):
        refuse("the deployment record in ./staging is not the one of this checkout")
    return sums


def main():
    work = Path.cwd()
    info = work.lstat()
    if len(sys.argv) != 1:
        refuse("prepare.py takes no arguments")
    if os.getuid() == 0 or info.st_uid != os.getuid() or stat.S_IMODE(info.st_mode) != 0o700:
        refuse("run this as yourself, not as root, in a folder of your own with mode 0700")
    if work.is_relative_to(ROOT) or ROOT.is_relative_to(work):
        refuse("run this outside the checkout")
    copy = work / "TEST-practice"
    if os.path.lexists(copy):
        refuse("./TEST-practice exists already")
    os.umask(0o077)
    sums = staged_sums(work / "staging")
    copy.mkdir()
    for name in [*sums, *SHIPPED]:
        source, target = ROOT / SHIPPED[name] if name in SHIPPED else work / "staging" / name, copy / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target, follow_symlinks=False)
        if not target.is_symlink():
            target.chmod(0o500 if name in launcher.EXECUTABLES else 0o400)
        if name in SHIPPED:
            sums[name] = hashlib.sha256(target.read_bytes()).hexdigest()
    (copy / "MARKER").write_text(launcher.MARKER)
    sums["MARKER"] = hashlib.sha256(launcher.MARKER.encode()).hexdigest()
    (copy / "SHA256SUMS").write_text("".join(f"{sums[name]}  {name}\n" for name in sorted(sums)))
    if problem := launcher.check_files(copy, sums):
        refuse(f"./TEST-practice is damaged, delete it by hand: {problem}")
    print("Made ./TEST-practice. Next: cd TEST-practice && ./try start")


if __name__ == "__main__":
    main()
