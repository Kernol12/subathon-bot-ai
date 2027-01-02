#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Collects and stages the exact files of the image that checks a backup offline (#1498).

Usage on the Ubuntu 24.04 x86-64 builder with an installed release: stage.py SOURCE OUTPUT. Both folders must be new.
"""
import os
from pathlib import Path, PurePosixPath
import shutil
import stat
import sys

REPO = Path(__file__).resolve().parents[2]
RELEASE = "opt/subathon"
INSTALLED = """bin/subathon-server lib/libdrogon.so.1 lib/libtrantor.so.1 qt/libQt6Core.so.6 qt/libQt6Sql.so.6
    qt/libQt6Network.so.6 qt/libQt6WebSockets.so.6 qt/libicudata.so.73 qt/libicui18n.so.73 qt/libicuuc.so.73
    plugins/sqldrivers/libqsqlite.so plugins/tls/libqopensslbackend.so""".split()
# Each Ubuntu package with its libraries for the image. The loader below also belongs to libc6.
PACKAGES = {
    "libc6": "libc.so.6 libm.so.6 libdl.so.2 libpthread.so.0 librt.so.1 libresolv.so.2",
    "libgcc-s1": "libgcc_s.so.1", "libstdc++6": "libstdc++.so.6", "libjsoncpp25": "libjsoncpp.so.25",
    "libssl3t64": "libssl.so.3 libcrypto.so.3", "libuuid1": "libuuid.so.1", "zlib1g": "libz.so.1",
    "libglib2.0-0t64": "libglib-2.0.so.0 libgthread-2.0.so.0", "libpcre2-8-0": "libpcre2-8.so.0",
    "libzstd1": "libzstd.so.1",
    "libbrotli1": "libbrotlidec.so.1 libbrotlienc.so.1 libbrotlicommon.so.1",
    "libgssapi-krb5-2": "libgssapi_krb5.so.2", "libkrb5-3": "libkrb5.so.3", "libk5crypto3": "libk5crypto.so.3",
    "libcom-err2": "libcom_err.so.2", "libkrb5support0": "libkrb5support.so.0", "libkeyutils1": "libkeyutils.so.1",
}
TEXTS = ["LICENSE.md", "COPYING", "THIRD_PARTY_NOTICES.md", "assets/fonts/noto-sans/OFL.txt"]
LOADER, PROGRAM = "lib64/ld-linux-x86-64.so.2", f"{RELEASE}/bin/subathon-server"
# Every file of the image and where the builder has it. Nothing else is ever copied.
FILES = {
    LOADER: f"/{LOADER}",
    **{f"{RELEASE}/{name}": f"/{RELEASE}/{name}" for name in INSTALLED},
    **{f"{RELEASE}/lib/{name}": f"/usr/lib/x86_64-linux-gnu/{name}"
       for names in PACKAGES.values() for name in names.split()},
    **{f"{RELEASE}/notices/{PurePosixPath(name).name}": REPO / name for name in TEXTS},
    **{f"{RELEASE}/notices/{package}.copyright": f"/usr/share/doc/{package}/copyright" for package in PACKAGES},
}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def collect(source):
    """Copies each listed file of this builder, also behind a link, into the new flat folder `source`."""
    missing = [str(path) for path in FILES.values() if not Path(path).is_file()]
    require(not missing, f"missing on this builder: {', '.join(missing)}")
    Path(source).mkdir()
    for name, path in FILES.items():
        shutil.copyfile(path, Path(source, PurePosixPath(name).name))


def stage(source, output):
    """Copies the listed files from the flat folder `source` to their places in the new `output`, the build context."""
    source, output = Path(source), Path(output)  # lstat would follow a link whose path ends with a slash.
    require(stat.S_ISDIR(os.lstat(source).st_mode), "linked input")
    found = {entry.name: entry.stat(follow_symlinks=False) for entry in os.scandir(source)}
    names = {PurePosixPath(name).name for name in FILES}
    require(found.keys() <= names, "unexpected input")
    require(found.keys() >= names, "missing input")
    require(all(stat.S_ISREG(info.st_mode) and info.st_nlink == 1 for info in found.values()), "linked input")
    require(not os.path.lexists(output), "output exists")
    output.mkdir()
    for folder in sorted({folder for name in FILES for folder in PurePosixPath(name).parents}):
        Path(output, folder).mkdir(exist_ok=True)
        Path(output, folder).chmod(0o755)
    for name in FILES:
        shutil.copyfile(Path(source, PurePosixPath(name).name), Path(output, name), follow_symlinks=False)
        Path(output, name).chmod(0o755 if name in (LOADER, PROGRAM) else 0o644)
    return tuple(sorted(FILES))


if __name__ == "__main__":
    _, flat, image = sys.argv
    collect(flat)
    stage(flat, image)
