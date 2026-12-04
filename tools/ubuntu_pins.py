#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fixed-snapshot acquisition and admission of the native Ubuntu pins (CI-PIN-002, #1126).

`validate` checks tools/native_websocket_ubuntu.json, `acquire` fetches the pinned
archives from one fixed snapshot.ubuntu.com ID through a private signed apt source, and
`admit` checks and installs their bytes. Contract: docs/contracts/ci-setup-gates-v1.md §7.
Standard library only. Tests-stage stub: every step raises NotImplementedError.

Usage: python3 tools/ubuntu_pins.py validate|acquire|admit [--manifest PATH] [--workdir DIR]
"""
from __future__ import annotations

from pathlib import Path
import subprocess
import sys
from typing import Callable, Mapping, Sequence

MANIFEST = Path(__file__).resolve().parent / "native_websocket_ubuntu.json"
SNAPSHOT_BASE = "https://snapshot.ubuntu.com/ubuntu"
KEYRING = "/usr/share/keyrings/ubuntu-archive-keyring.gpg"
SUITES = ("noble", "noble-updates", "noble-security")
PACKAGE_COUNT = 8

# The closed refusal vocabulary; every refusal raises PinError with one of these.
REASONS = frozenset({
    # validate
    "schema", "snapshot-format", "package-count", "duplicate-package", "url-filename",
    "unknown-suite", "source-metadata",
    # acquire (one apt-get update, one apt-get download, no retry)
    "apt-update", "apt-download",
    # acquire: index-stanza check against the snapshot's Packages indexes
    "index-missing", "index-suite", "index-size", "index-sha256", "index-duplicate",
    # admit
    "host-arch", "deb-unexpected", "version", "architecture", "size", "sha256",
    "incomplete-set", "install-failed", "installed-state", "copyright-missing",
    "copyright-sha256",
})

# run_apt(argv, cwd) runs one apt-get command and returns its CompletedProcess.
AptRunner = Callable[[Sequence[str], Path], subprocess.CompletedProcess]
# read_indexes(lists_dir) returns {suite: Packages text} for the fetched private lists.
IndexReader = Callable[[Path], Mapping[str, str]]
# run(argv) runs one dpkg-deb/dpkg/dpkg-query/sudo command and returns its CompletedProcess.
Runner = Callable[[Sequence[str]], subprocess.CompletedProcess]
# read_bytes(path) returns a file's bytes (a .deb or an installed copyright file).
ByteReader = Callable[[Path], bytes]


class PinError(Exception):
    """A fail-closed refusal; `reason` is one value of REASONS."""

    def __init__(self, reason: str, detail: str = ""):
        super().__init__(f"{reason}: {detail}" if detail else reason)
        self.reason = reason


# Checks a parsed manifest (dict) and raises PinError on the first refusal.
def validate(manifest: Mapping) -> None:
    raise NotImplementedError("ubuntu_pins.validate")


# Returns the private deb822 sources text for one snapshot ID; refuses a malformed ID.
def sources_text(snapshot: str) -> str:
    raise NotImplementedError("ubuntu_pins.sources_text")


# Checks every pin against {suite: Packages text}: one stanza with the pin's
# Package/Version/Architecture in at least one of its ubuntu_suites, Size and SHA256 equal.
def check_index(manifest: Mapping, indexes: Mapping[str, str]) -> None:
    raise NotImplementedError("ubuntu_pins.check_index")


# Writes the private sources and apt options under workdir, runs `apt-get update`
# once, checks the indexes, runs `apt-get download` once (no retry) and returns the
# downloaded .deb paths. Defaults use the real apt-get and private lists dir.
def acquire(manifest: Mapping, workdir: Path, run_apt: AptRunner | None = None,
            read_indexes: IndexReader | None = None) -> list[Path]:
    raise NotImplementedError("ubuntu_pins.acquire")


# Checks each .deb (dpkg-deb fields, size, sha256, complete set), installs them with
# one `sudo dpkg --install`, then checks installed state and copyright bytes.
def admit(manifest: Mapping, debs: Sequence[Path], run: Runner | None = None,
          read_bytes: ByteReader | None = None) -> None:
    raise NotImplementedError("ubuntu_pins.admit")


# CLI entry point: returns 0 on success, 1 on a PinError (reason printed to stderr).
def main(argv: Sequence[str] | None = None) -> int:
    raise NotImplementedError("ubuntu_pins.main")


if __name__ == "__main__":
    sys.exit(main())
