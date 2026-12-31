#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds and checks the Windows ZIP of the desktop program (#2055) for check-start.ps1."""

from collections import Counter
import ntpath
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import zipfile

ROOT, PROGRAM = "Subathon", "subathon_desktop.exe"
RUNTIME = ("msvcp140", "vcruntime140", "concrt140")
OPENSSL = ("libcrypto", "libssl", "qopensslbackend")
# Every start loads at least these files of the folder.
REQUIRED = ("Qt6Core.dll", "msvcp140.dll", "vcruntime140.dll", "platforms/qwindows.dll")
# Schannel is the only TLS; the runtime of Microsoft is copied from Visual Studio below.
DEPLOY = """--release --no-translations --no-compiler-runtime --no-opengl-sw
    --skip-plugin-types imageformats,iconengines,styles,networkinformation,generic,qmltooling
    --exclude-plugins qopensslbackend,qcertonlybackend
    --no-system-d3d-compiler --no-system-dxc-compiler""".split()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def forbidden(name):
    """The choices of the user, OpenSSL, another TLS plugin and names that leave the folder."""
    path, parts = name.lower(), name.lower().split("/")
    return (re.search(r"[\\:]", path) or {"", ".", ".."} & set(parts) or parts[0] == "data"
            or parts[-1].startswith(OPENSSL) or (parts[0] == "tls" and path != "tls/qschannelbackend.dll"))


def check_names(names, listed, root=""):
    actual, expected = Counter(names), Counter(root + name for name in listed)
    same = Counter(name.lower() for name in listed)
    missing, unexpected = sorted((expected - actual).elements()), sorted((actual - expected).elements())
    never = sorted(name for name in listed if forbidden(name) or same[name.lower()] > 1)
    require(not (missing or unexpected or never),
            f"missing files {missing}, unexpected files {unexpected}, listed but never allowed {never}")


def check_folder(folder, listed):
    """The files of the unpacked program equal the list."""
    check_names((path.relative_to(folder).as_posix() for path in folder.rglob("*") if not path.is_dir()), listed)


def check_zip(archive, listed):
    """The members of the ZIP equal the list under one root."""
    with zipfile.ZipFile(archive) as content:
        check_names(content.namelist(), listed, f"{ROOT}/")


def write_zip(folder, listed, commit, output):
    """Pack the listed files into the ZIP named after the commit."""
    require(re.fullmatch("[0-9a-f]{40}", commit), f"not a commit: {commit}")
    check_folder(folder, listed)
    path = output / f"{ROOT}-0.1.0-windows-x86_64-{commit[:12]}.zip"
    with zipfile.ZipFile(path, "x", zipfile.ZIP_DEFLATED) as archive:
        for name in listed:
            archive.write(folder / name, f"{ROOT}/{name}")
    return path


def check_header(program):
    """The program opens no console window: a 64-bit PE file with the subsystem GUI."""
    data = program.read_bytes()
    try:
        start, = struct.unpack_from("<I", data, 0x3C)
        signature, magic, subsystem = struct.unpack_from("<4s20xH66xH", data, start)
    except struct.error:
        raise ValueError(f"{program.name}: the header is cut off") from None
    require((signature, magic, subsystem) == (b"PE\0\0", 0x20B, 2),
            f"{program.name}: {signature} {magic:#x} with subsystem {subsystem}, expected a 64-bit program with 2")


def check_modules(modules, folder, windows, listed):
    """Every loaded library comes from the program folder or from Windows."""
    folder, windows = (ntpath.normcase(ntpath.normpath(path)) + "\\" for path in (folder, windows))
    names = {ntpath.normcase(name) for name in listed}
    # Windows never supplies these, also when the machine has its own copy.
    ours = ("qt6", *RUNTIME, *(ntpath.basename(name) for name in names))
    missing, wrong = {ntpath.normcase(name): name for name in REQUIRED}, []
    for module in modules:
        path = ntpath.normcase(ntpath.normpath(module))
        name, local = ntpath.basename(path), path.removeprefix(folder)
        missing.pop(local, None)
        good = local in names if local != path else path.startswith(windows) and not name.startswith(ours)
        if not good or name.startswith(OPENSSL):
            wrong.append(module)
    require(not (wrong or missing), f"not loaded from the folder: {', '.join(missing.values())}; wrong place: {', '.join(wrong)}")


def build(listed, kit, runtime, commit, work, target):
    """Collect the program and its libraries, pack them and unpack the ZIP into `target`."""
    kit, runtime, work, target = map(Path, (kit, runtime, work, target))
    source, folder = Path(__file__).resolve().parents[2], work / ROOT
    program = source / "build/desktop/desktop" / PROGRAM
    folder.mkdir()
    subprocess.run([kit / "bin/windeployqt.exe", *DEPLOY, "--dir", folder, "--qml-deploy-dir", folder / "qml",
                    "--qmldir", source / "desktop/qml", program], check=True)
    for file in [program, *(runtime / name for name in listed if name.startswith(RUNTIME))]:
        shutil.copy2(file, folder)
    archive = write_zip(folder, listed, commit, work)
    check_zip(archive, listed)
    with zipfile.ZipFile(archive) as content:
        content.extractall(target)
    check_header(target / ROOT / PROGRAM)
    print(f"{archive.name}: {archive.stat().st_size} bytes, {len(listed)} files as listed")


def main():
    command, first, *rest = sys.argv[1:]
    lines = Path(__file__).with_name("files.txt").read_text(encoding="utf-8").splitlines()
    listed = [line for line in lines if not line.startswith("#")]
    try:
        if command == "build":
            return build(listed, first, *rest)
        modules = Path(first).read_text(encoding="utf-8").splitlines()
        print("Loaded libraries:", *sorted(modules), sep="\n")
        check_modules(modules, *rest, listed)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"windows-zip {command}: {error}")


if __name__ == "__main__":
    main()
