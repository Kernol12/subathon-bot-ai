# SPDX-License-Identifier: GPL-3.0-or-later
"""Puts the ZIP of check-start.ps1 and the sources of its Qt files into one folder (#2055, windows-handoff.yml)."""

import hashlib
from http.client import HTTPException
from pathlib import Path
import shutil
import sys
from urllib.request import urlopen

# Address, bytes and SHA-256 of both archives, as in licences/Qt-third-party.txt.
URL = "https://download.qt.io/archive/qt/6.12/6.12.0/submodules/{}-everywhere-src-6.12.0.tar.xz"
SOURCES = ((URL.format("qtbase"), 51220268, "a951bd163c7b80fc6b8c88d7668fb56abf91c152373e13c10666763238131307"),
           (URL.format("qtdeclarative"), 39221652, "311f3a2603e1973bb59baef9dfa740a376de713157d4782ee043681e889c9260"))


def stage(zips, commit, target, summary, sources, fetch):
    """Make the folder `target` with exactly three files, then describe them in the summary of the run."""
    name = f"Subathon-0.1.0-windows-x86_64-{commit[:12]}.zip"
    found = [path.name for path in zips.glob("*.zip")]
    if found != [name]:
        raise ValueError(f"expected only {name}, found {found}")
    target.mkdir()
    shutil.copyfile(zips / name, target / name)
    sums = {name: hashlib.sha256((target / name).read_bytes()).hexdigest()}
    for url, size, expected in sources:
        archive, digest, length = url.rsplit("/", 1)[1], hashlib.sha256(), 0
        with fetch(url, timeout=60) as source, (target / archive).open("xb") as file:
            while length <= size and (block := source.read(1 << 20)):
                length += len(block)
                digest.update(block)
                file.write(block)
        sums[archive] = digest.hexdigest()
        if (length, sums[archive]) != (size, expected):
            raise ValueError(f"{archive}: read {length} bytes with SHA-256 {sums[archive]}, expected {size} and {expected}")
    with summary.open("a", encoding="utf-8") as text:
        print("| File | SHA-256 |", "| --- | --- |", *(f"| `{file}` | `{value}` |" for file, value in sums.items()),
              f"\nSource of the program: https://github.com/Kernol12/subathon-bot-ai/tree/{commit}",
              "\nBoth archives are the sources of the Qt files in the ZIP.", sep="\n", file=text)


def main(arguments, sources=SOURCES, fetch=urlopen):
    zips, commit, target, summary = arguments
    try:
        stage(Path(zips), commit, Path(target), Path(summary), sources, fetch)
    except (OSError, ValueError, HTTPException) as error:
        sys.exit(f"windows-handoff: {error}")


if __name__ == "__main__":
    main(sys.argv[1:])
