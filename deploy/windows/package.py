#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds and checks the Windows ZIP of the desktop program (#2055) for check-start.ps1."""

from collections import Counter
from datetime import datetime, timezone
import ntpath
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import zipfile

ROOT, PROGRAM = "Subathon", "subathon_desktop.exe"
SOURCE = Path(__file__).resolve().parents[2]
# Each licence text in the ZIP and the reviewed file with its bytes.
TEXTS = {"licences/COPYING": SOURCE / "COPYING", "licences/OFL.txt": SOURCE / "assets/fonts/noto-sans/OFL.txt",
         **{f"licences/{name}": SOURCE / "deploy/windows/licences" / name
            for name in ("LGPL-3.0.txt", "QtEntryPoint.txt", "Qt-third-party.txt")}}
RUNTIME = ("msvcp140", "vcruntime140", "concrt140")
# Microsoft's own package installs these five into System32; the ZIP never has them.
CRT = {"msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll", "vcruntime140.dll", "vcruntime140_1.dll"}
OPENSSL = ("libcrypto", "libssl", "qopensslbackend", "openssl.exe", "qcertonlybackend.dll")
# Every start loads at least these files.
REQUIRED = ("Qt6Core.dll", "msvcp140.dll", "vcruntime140.dll", "platforms/qwindows.dll")
# Schannel is the only TLS.
DEPLOY = """--release --no-translations --no-compiler-runtime --no-opengl-sw
    --skip-plugin-types imageformats,iconengines,styles,networkinformation,generic,qmltooling
    --exclude-plugins qopensslbackend,qcertonlybackend
    --no-system-d3d-compiler --no-system-dxc-compiler""".split()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read_list(path):
    """The names of the ZIP; the runtime of Microsoft may not be one of them."""
    listed = [line for line in path.read_text(encoding="utf-8").splitlines() if not line.startswith("#")]
    runtime = [name for name in listed if ntpath.basename(name).lower().startswith(RUNTIME)]
    require(not runtime, f"the runtime of Microsoft is not allowed in the ZIP: {runtime}")
    return listed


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
    """The members of the ZIP equal the list under one root, and its licence texts the reviewed files."""
    with zipfile.ZipFile(archive) as content:
        check_names(content.namelist(), listed, f"{ROOT}/")
        changed = [name for name, text in TEXTS.items()
                   if name in listed and content.read(f"{ROOT}/{name}") != text.read_bytes()]
    require(not changed, f"changed texts {changed}")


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
    # The runtime comes from System32, or all of it from the folder if the list has a part of it.
    system = set() if names & CRT else {f"{windows}system32\\{name}" for name in CRT}
    # Windows never supplies these elsewhere, also when the machine has its own copy.
    ours = ("qt6", *RUNTIME, *(ntpath.basename(name) for name in names))
    missing, wrong = {ntpath.normcase(name): name for name in REQUIRED}, []
    for module in modules:
        path = ntpath.normcase(ntpath.normpath(module))
        name, local = ntpath.basename(path), path.removeprefix(folder)
        missing.pop(name if path in system else local, None)
        good = local in names if local != path else path.startswith(windows) and not name.startswith(ours)
        if not (good or path in system) or name.startswith(OPENSSL):
            wrong.append(module)
    require(not (wrong or missing), f"not loaded from its place: {', '.join(missing.values())}; wrong place: {', '.join(wrong)}")


def build(listed, date, kit, program, compiler, commit, work, target):
    """Collect the program, its libraries and the texts, pack them and unpack the ZIP into `target`."""
    require(re.fullmatch(r"\d+(\.\d+)+", compiler), f"not a version of the compiler: '{compiler}'")
    kit, program, work, target = map(Path, (kit, program, work, target))
    folder = work / ROOT
    (folder / "licences").mkdir(parents=True)
    subprocess.run([kit / "bin/windeployqt.exe", *DEPLOY, "--dir", folder, "--qml-deploy-dir", folder / "qml",
                    "--qmldir", SOURCE / "desktop/qml", program], check=True)
    shutil.copy2(program, folder)
    for name, text in TEXTS.items():
        shutil.copyfile(text, folder / name)
    # The first three lines of this text name the kit of Qt and its source archives.
    qt = "\n".join(TEXTS["licences/Qt-third-party.txt"].read_text(encoding="utf-8").splitlines()[:3])
    facts = Path(__file__).with_name("BUILD.txt.in").read_text(encoding="utf-8")
    (folder / "BUILD.txt").write_bytes(facts.format(commit=commit, date=date, compiler=compiler, qt=qt).encode())
    archive = write_zip(folder, listed, commit, work)
    check_zip(archive, listed)
    with zipfile.ZipFile(archive) as content:
        content.extractall(target)
    check_header(target / ROOT / PROGRAM)
    print(f"{archive.name}: {archive.stat().st_size} bytes, {len(listed)} files as listed")


def main():
    command, first, *rest = sys.argv[1:]
    try:
        listed = read_list(Path(__file__).with_name("files.txt"))
        if command == "build":
            return build(listed, datetime.now(timezone.utc).date(), first, *rest)
        modules = Path(first).read_text(encoding="utf-8").splitlines()
        print("Loaded libraries:", *sorted(modules), sep="\n")
        check_modules(modules, *rest, listed)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"windows-zip {command}: {error}")


if __name__ == "__main__":
    main()
