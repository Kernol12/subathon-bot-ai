#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Checks of the CI job `windows-desktop` (#1846), standard library only.

The job calls `curl-config` (what to download), `archives` (size and SHA-256 before
anything is unpacked), `discovered` (CTest's JSON list) and `results` (JUnit report).
"""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

# Qt 6.12.0 for MSVC 2022 x64: module, bytes and SHA-256 as the publisher lists them.
QT_URL = ("https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_6120/"
          "qt6_6120_msvc2022_64/qt.qt6.6120.win64_msvc2022_64/6.12.0-0-202609280346{}-Windows-"
          "Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z")
ARCHIVES = (
    ("qtbase", 40184745, "219d1b86def3be418e31d704572bc4acc91b2ec373c65595c9fb12b42bf098dc"),
    ("qtdeclarative", 199517162, "258146e9972fadbc1162cda31c7d7ed7e627f5022b2a848f2edb84d9c2ce27db"),
    ("qttools", 27373417, "73328e361429378df518f391ebe4d82c51e833f4d5a951692768ab5a5a1d7da5"),
)
# Written by hand from tests/qt/CMakeLists.txt; a new desktop suite is added here too.
TESTS = tuple(f"{name}.suite" for name in (
    "desktop-client.models", "desktop-client.login", "desktop-client.overlay_links",
    "desktop-client.elements", "desktop-client.twitch_setup", "desktop-client.transport",
    "desktop-client.owner-setup", "desktop-client.quick", "desktop-client.quick-pages",
    "desktop-client.quick-rules",
    "desktop-client.quick-main", "desktop-client.quick-timer", "desktop-client.quick-connections",
    "desktop-client.quick-elements", "desktop-client.quick-password", "desktop-client.quick-debt",
    "desktop-timer.models", "desktop-milestone.models", "desktop-milestone.r1179-3",
    "desktop-contribution.models", "desktop-modifier.models", "desktop-rule.models",
    "desktop-integration.models", "desktop-rate.models"))


def require(condition, message):
    if not condition:
        raise ValueError(message)


def check_archives(folder, pins=ARCHIVES):
    for module, size, sha256 in pins:
        path = folder / f"{module}.7z"
        actual = path.stat().st_size
        require(actual == size, f"{path.name}: {actual} bytes, expected {size}")
        digest = hashlib.sha256()
        with path.open("rb") as archive:
            while block := archive.read(1 << 20):
                digest.update(block)
        require(digest.hexdigest() == sha256, f"{path.name}: SHA-256 {digest.hexdigest()}, expected {sha256}")


def check_names(names):
    actual, expected = Counter(names), Counter(TESTS)
    require(actual == expected, f"missing tests {sorted((expected - actual).elements())}, "
                                f"unexpected tests {sorted((actual - expected).elements())}")


def check_discovered(path):
    tests = json.loads(path.read_text(encoding="utf-8"))["tests"]
    check_names(test["name"] for test in tests)
    disabled = [test["name"] for test in tests for item in test.get("properties", ())
                if item["name"] == "DISABLED" and item["value"]]
    require(not disabled, f"disabled tests {disabled}")


def check_results(path):
    """Every entry ran and passed, and Qt itself counted no failed or skipped row."""
    cases = ET.parse(path).getroot().findall(".//testcase")
    check_names(case.get("name") for case in cases)
    for case in cases:
        name = case.get("name")
        bad = [tag for tag in ("failure", "error", "skipped") if case.find(tag) is not None]
        require(case.get("status") == "run" and not bad, f"{name}: status {case.get('status')} {bad}")
        totals = re.findall(r"(?m)^Totals: (\d+) passed, (\d+) failed, (\d+) skipped, (\d+) blacklisted",
                            case.findtext("system-out", ""))
        require(totals, f"{name}: no Qt totals in the report")
        require(all(int(row[0]) and not any(map(int, row[1:])) for row in totals), f"{name}: Qt totals {totals}")
        print(f"{name}: {sum(int(row[0]) for row in totals)} passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("curl-config")
    checks = {"archives": check_archives, "discovered": check_discovered, "results": check_results}
    for command in checks:
        commands.add_parser(command).add_argument("path", type=Path)
    args = parser.parse_args()
    if args.command == "curl-config":
        for module, _, _ in ARCHIVES:
            print(f'url = "{QT_URL.format(module)}"\noutput = "{module}.7z"')
        return
    try:
        checks[args.command](args.path)
    except (OSError, ValueError, KeyError, TypeError, ET.ParseError) as error:
        sys.exit(f"windows-desktop {args.command}: {error}")
    print(f"windows-desktop {args.command}: all expected entries match")


if __name__ == "__main__":
    main()
