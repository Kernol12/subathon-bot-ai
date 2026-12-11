#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fixed-snapshot acquisition and admission of the native Ubuntu pins (CI-PIN-002, #1126).

`validate` checks tools/native_websocket_ubuntu.json, `acquire` fetches the pinned
archives from one fixed snapshot.ubuntu.com ID through a private signed apt source, and
`admit` checks and installs their bytes. If an apt-get call of `acquire` fails, one fallback
fetches the same files from this repository's release mirror and checks their size and sha256.
Contract: docs/contracts/ci-setup-gates-v1.md §7 and §7.1.
Standard library only. No step retries; every refusal fails closed.

Usage: python3 tools/ubuntu_pins.py validate|acquire|admit [--manifest PATH] [--workdir DIR]
`acquire` and `admit` share one work directory (default $RUNNER_TEMP/ubuntu-pins).
`acquire` first withdraws any earlier selection; only after it succeeds does it publish,
atomically in the `admit-from` file, the directory holding its archives: `debs`, or the
fresh mirror directory after the fallback. `admit` refuses without a valid selection.
"""
from __future__ import annotations

import argparse
from datetime import datetime
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import ssl
import subprocess
import sys
import tempfile
from typing import Callable, Mapping, Sequence
import urllib.error
import urllib.parse
import urllib.request

MANIFEST = Path(__file__).resolve().parent / "native_websocket_ubuntu.json"
SNAPSHOT_BASE = "https://snapshot.ubuntu.com/ubuntu"
KEYRING = "/usr/share/keyrings/ubuntu-archive-keyring.gpg"
SUITES = ("noble", "noble-updates", "noble-security")
PACKAGE_COUNT = 8
HOST_ARCH = "amd64"
DEBS_DIR = "debs"
ADMIT_FROM = "admit-from"  # the selection: names the directory `admit` reads
_SELECTION = re.compile(r"debs|mirror-[a-z0-9_]+")  # `debs` or a tempfile.mkdtemp mirror name
MIRROR_BASE = "https://github.com/Kernol12/subathon-bot-ai/releases/download"
MIRROR_ASSET_HOST = "release-assets.githubusercontent.com"  # the one allowed redirect target
MIRROR_TIMEOUT = 120
REDIRECT_STATUSES = frozenset({301, 302, 303, 307, 308})  # any other non-200 is final
FALLBACK_REASONS = ("apt-update", "apt-download")  # any nonzero apt-get exit
SHOW_FORMAT = "--showformat=${Package}\n${Version}\n${Architecture}"
QUERY_FORMAT = "--showformat=${Status}\n${Version}\n${Architecture}"
TOP_KEYS = frozenset({"schema_version", "scope", "upstream", "snapshot", "packages",
                      "remaining_obligations"})
PACKAGE_KEYS = frozenset({"name", "version", "architecture", "url", "bytes", "sha256",
                          "copyright_path", "copyright_sha256", "copyright_link",
                          "copyright_resolved_path", "depends", "ubuntu_suites"})
_SNAPSHOT = re.compile(r"[0-9]{8}T[0-9]{6}Z")
_SHA256 = re.compile(r"[0-9a-f]{64}")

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
    # acquire: the §7.1 release-mirror fallback
    "mirror-download",
})

# run_apt(argv, cwd) runs one apt-get command and returns its CompletedProcess.
AptRunner = Callable[[Sequence[str], Path], subprocess.CompletedProcess]
# read_indexes(lists_dir) returns {suite: Packages text} for the fetched private lists.
IndexReader = Callable[[Path], Mapping[str, str]]
# run(argv) runs one dpkg-deb/dpkg/dpkg-query/sudo command and returns its CompletedProcess.
Runner = Callable[[Sequence[str]], subprocess.CompletedProcess]
# read_bytes(path) returns a file's bytes (a .deb or an installed copyright file).
ByteReader = Callable[[Path], bytes]
# fetch(url, headers, timeout) sends one GET without following redirects and returns
# (status, Location header or None, body); it raises OSError on a network error or timeout
# (the default transport may also raise http.client.HTTPException or ValueError).
HttpFetch = Callable[[str, Mapping[str, str], float], tuple[int, str | None, bytes]]


class PinError(Exception):
    """A fail-closed refusal; `reason` is one value of REASONS."""

    def __init__(self, reason: str, detail: str = ""):
        super().__init__(f"{reason}: {detail}" if detail else reason)
        self.reason = reason
        self.detail = detail


def _require(condition: bool, reason: str, detail: str = "") -> None:
    if not condition:
        raise PinError(reason, detail)


def _text(value) -> bool:
    return isinstance(value, str) and value != ""


def _integer(value) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _check_snapshot(snapshot) -> None:
    """Refuses anything but YYYYMMDDTHHMMSSZ naming a real UTC time."""
    _require(isinstance(snapshot, str) and _SNAPSHOT.fullmatch(snapshot) is not None,
             "snapshot-format", repr(snapshot))
    try:
        datetime.strptime(snapshot, "%Y%m%dT%H%M%SZ")
    except ValueError:
        raise PinError("snapshot-format", repr(snapshot)) from None


def _check_package_schema(package) -> None:
    _require(isinstance(package, dict) and set(package) == PACKAGE_KEYS, "schema", "package keys")
    name = package["name"]
    for key in ("name", "version", "architecture", "url", "copyright_path",
                "copyright_resolved_path", "depends"):
        _require(_text(package[key]), "schema", f"{name!r}: {key}")
    _require(_integer(package["bytes"]) and package["bytes"] > 0, "schema", f"{name}: bytes")
    for key in ("sha256", "copyright_sha256"):
        _require(isinstance(package[key], str) and _SHA256.fullmatch(package[key]) is not None,
                 "schema", f"{name}: {key}")
    _require(package["copyright_link"] is None or _text(package["copyright_link"]),
             "schema", f"{name}: copyright_link")
    suites = package["ubuntu_suites"]
    _require(isinstance(suites, list) and suites != [] and all(_text(s) for s in suites)
             and len(set(suites)) == len(suites), "schema", f"{name}: ubuntu_suites")


# Checks a parsed manifest (dict) and raises PinError on the first refusal.
def validate(manifest: Mapping) -> None:
    _require(isinstance(manifest, Mapping), "schema", "manifest is not an object")
    _require("source_metadata" not in manifest, "source-metadata",
             "the manifest names its snapshot, not a live index")
    _require(set(manifest) == TOP_KEYS, "schema", f"keys {sorted(manifest)}")
    _require(_integer(manifest["schema_version"]) and manifest["schema_version"] == 1,
             "schema", "schema_version")
    _require(isinstance(manifest["scope"], str), "schema", "scope")
    _require(isinstance(manifest["upstream"], dict), "schema", "upstream")
    _require(isinstance(manifest["remaining_obligations"], list)
             and all(isinstance(line, str) for line in manifest["remaining_obligations"]),
             "schema", "remaining_obligations")
    _require(isinstance(manifest["snapshot"], str), "schema", "snapshot")
    _check_snapshot(manifest["snapshot"])
    packages = manifest["packages"]
    _require(isinstance(packages, list), "schema", "packages")
    for package in packages:
        _check_package_schema(package)
    _require(len(packages) == PACKAGE_COUNT, "package-count", str(len(packages)))
    names = [p["name"] for p in packages]
    _require(len(set(names)) == len(names), "duplicate-package", ", ".join(names))
    for p in packages:
        upstream_version = p["version"].split(":", 1)[-1]  # the pool filename drops the epoch
        expected = f'{p["name"]}_{upstream_version}_{p["architecture"]}.deb'
        _require(p["url"].rsplit("/", 1)[-1] == expected, "url-filename", f'{p["url"]} != {expected}')
        unknown = [s for s in p["ubuntu_suites"] if s not in SUITES]
        _require(not unknown, "unknown-suite", f'{p["name"]}: {unknown}')


# Returns the private deb822 sources text for one snapshot ID; refuses a malformed ID.
def sources_text(snapshot: str) -> str:
    _check_snapshot(snapshot)
    return (f"Types: deb\nURIs: {SNAPSHOT_BASE}/{snapshot}\nSuites: {' '.join(SUITES)}\n"
            f"Components: main\nArchitectures: amd64\nSigned-By: {KEYRING}\n")


def _stanzas(text: str) -> list[dict[str, str]]:
    """Parses a Packages index into stanzas; continuation lines extend the last field."""
    stanzas, fields, last = [], {}, None
    for line in text.splitlines():
        if not line.strip():
            if fields:
                stanzas.append(fields)
            fields, last = {}, None
        elif line[0] in " \t":
            if last is not None:
                fields[last] += "\n" + line
        else:
            key, _, value = line.partition(":")
            last = key
            fields[key] = value.strip()
    if fields:
        stanzas.append(fields)
    return stanzas


# Checks every pin against {suite: Packages text}: one stanza with the pin's
# Package/Version/Architecture in at least one of its ubuntu_suites, Size and SHA256 equal.
# A listed suite holding two such stanzas refuses; matches in unlisted suites are ignored
# unless no listed suite has one (index-suite).
def check_index(manifest: Mapping, indexes: Mapping[str, str]) -> None:
    parsed = {suite: _stanzas(indexes.get(suite, "")) for suite in SUITES}
    for pin in manifest["packages"]:
        identity = (pin["name"], pin["version"], pin["architecture"])
        matches = {suite: [s for s in stanzas
                           if (s.get("Package"), s.get("Version"), s.get("Architecture")) == identity]
                   for suite, stanzas in parsed.items()}
        label = "{}={} ({})".format(*identity)
        listed = [suite for suite in pin["ubuntu_suites"] if matches.get(suite)]
        for suite in listed:
            _require(len(matches[suite]) == 1, "index-duplicate", f"{label} in {suite}")
        if not listed:
            elsewhere = [suite for suite, found in matches.items() if found]
            _require(not elsewhere, "index-suite", f"{label} only in {elsewhere}")
            raise PinError("index-missing", label)
        for suite in listed:
            stanza = matches[suite][0]
            _require(stanza.get("Size") == str(pin["bytes"]), "index-size", f"{label} in {suite}")
            _require(stanza.get("SHA256") == pin["sha256"], "index-sha256", f"{label} in {suite}")
        print(f"index: {label} in {', '.join(listed)}")


def _run_apt(argv: Sequence[str], cwd: Path) -> subprocess.CompletedProcess:
    """Default apt seam: output goes straight to the job log."""
    return subprocess.run(list(argv), cwd=cwd, check=False, stdin=subprocess.DEVNULL)


def _read_indexes(lists_dir: Path) -> dict[str, str]:
    """Default index seam: the uncompressed main/binary-amd64 Packages file per suite."""
    found = {}
    for suite in SUITES:
        files = sorted(lists_dir.glob(f"*_dists_{suite}_main_binary-amd64_Packages"))
        if len(files) == 1:
            found[suite] = files[0].read_text(encoding="utf-8")
    return found


def _private_apt(workdir: Path, snapshot: str) -> tuple[list[str], Path, Path]:
    """Creates the fresh private apt layout; returns (apt options, lists dir, debs dir).

    Dir::Etc::sourceparts holds only `snapshot.sources`; Dir::Etc::sourcelist stays absent.
    Every directory is new (mkdir without exist_ok), so no earlier file can act as a source.
    """
    etc, state, cache = workdir / "etc", workdir / "state", workdir / "cache"
    parts, lists, debs = etc / "sources.list.d", state / "lists", workdir / DEBS_DIR
    for directory in (etc, parts, etc / "trusted.gpg.d", etc / "preferences.d", state, lists,
                      lists / "partial", cache, cache / "archives", cache / "archives" / "partial",
                      debs):
        directory.mkdir()
    (parts / "snapshot.sources").write_text(sources_text(snapshot), encoding="utf-8")
    (state / "status").write_text("", encoding="utf-8")
    settings = {
        "Dir::State": state, "Dir::State::Lists": lists, "Dir::State::status": state / "status",
        "Dir::Cache": cache, "Dir::Etc::sourcelist": etc / "sources.list",
        "Dir::Etc::sourceparts": parts, "Dir::Etc::trusted": etc / "trusted.gpg",
        "Dir::Etc::trustedparts": etc / "trusted.gpg.d", "Dir::Etc::preferences": etc / "preferences",
        "Dir::Etc::preferencesparts": etc / "preferences.d", "APT::Architecture": "amd64",
        "APT::Architectures": "amd64", "Acquire::Languages": "none", "Acquire::Retries": "0",
    }
    options = [token for key, value in settings.items() for token in ("-o", f"{key}={value}")]
    return options, lists, debs


# Writes the private sources and apt options under workdir, runs `apt-get update`
# once, checks the indexes, runs `apt-get download` once (no retry) and returns the
# downloaded .deb paths. Defaults use the real apt-get and private lists dir.
def acquire(manifest: Mapping, workdir: Path, run_apt: AptRunner | None = None,
            read_indexes: IndexReader | None = None) -> list[Path]:
    validate(manifest)
    run_apt = run_apt or _run_apt
    read_indexes = read_indexes or _read_indexes
    workdir = Path(workdir)
    options, lists, debs = _private_apt(workdir, manifest["snapshot"])
    # --error-on=any: a failed InRelease or index fetch (e.g. HTTP 503) exits nonzero.
    update = run_apt(["apt-get", *options, "--error-on=any", "update"], workdir)
    _require(update.returncode == 0, "apt-update",
             f"exit {update.returncode} {update.stderr or ''}".strip())
    check_index(manifest, read_indexes(lists))
    wanted = [f'{p["name"]}={p["version"]}' for p in manifest["packages"]]
    download = run_apt(["apt-get", *options, "download", *wanted], debs)
    _require(download.returncode == 0, "apt-download", f"exit {download.returncode}")
    return sorted(debs.glob("*.deb"))


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    """Hands every 3xx answer back to the caller, which applies the one-hop policy."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def _fetch(url: str, headers: Mapping[str, str], timeout: float) -> tuple[int, str | None, bytes]:
    """Default HTTP seam: one certificate-verified direct GET that never follows a redirect.

    ProxyHandler({}) ignores proxy environment settings, so no proxy sees or authenticates it.
    """
    opener = urllib.request.build_opener(
        urllib.request.ProxyHandler({}), _NoRedirect,
        urllib.request.HTTPSHandler(context=ssl.create_default_context()))
    request = urllib.request.Request(url, headers=dict(headers), method="GET")
    try:
        with opener.open(request, timeout=timeout) as response:
            return response.status, response.headers.get("Location"), response.read()
    except urllib.error.HTTPError as error:  # every non-2xx answer, 3xx included
        error.close()
        return error.code, error.headers.get("Location"), b""


def _allowed_redirect(location: str | None) -> bool:
    """Only credential-free HTTPS on the release asset host, any path and query."""
    try:
        target = urllib.parse.urlsplit(location or "")
    except ValueError:
        return False
    return target.scheme == "https" and target.netloc == MIRROR_ASSET_HOST


def _mirror_get(fetch: HttpFetch, url: str, label: str) -> tuple[int, str | None, bytes]:
    """One GET; a transport failure refuses naming only its class (its text may hold the URL)."""
    try:
        return fetch(url, {}, MIRROR_TIMEOUT)  # no token, cookie or other credential
    except (OSError, http.client.HTTPException, ValueError) as error:
        raise PinError("mirror-download", f"{label}: {type(error).__name__}") from None


def _local_io(label: str, action: Callable[[], object]) -> object:
    """Runs one mirror staging, archive or selection write; an OSError refuses (class only)."""
    try:
        return action()
    except OSError as error:
        raise PinError("mirror-download", f"{label}: {type(error).__name__}") from None


def _run_quiet(argv: Sequence[str]) -> subprocess.CompletedProcess:
    """Mirror dpkg-deb seam: captures output and echoes none, so a refusal line comes first."""
    return subprocess.run(list(argv), check=False, capture_output=True, text=True,
                          stdin=subprocess.DEVNULL)


# §7.1 fallback: fetches the eight pins from the release mirror into a fresh directory
# under workdir, checks each file's size and sha256, then its dpkg-deb fields, and returns
# the saved paths for `admit`. One GET per pin and at most one redirect; no index is read.
def acquire_mirror(manifest: Mapping, workdir: Path, fetch: HttpFetch | None = None,
                   run: Runner | None = None) -> list[Path]:
    validate(manifest)
    fetch = fetch or _fetch
    run = run or _run_quiet
    directory = Path(_local_io("mirror directory",
                               lambda: tempfile.mkdtemp(prefix="mirror-", dir=workdir)))
    paths = []
    for pin in manifest["packages"]:
        filename = pin["url"].rsplit("/", 1)[-1]
        url = f'{MIRROR_BASE}/ubuntu-pins-{manifest["snapshot"]}/{filename}'
        status, location, body = _mirror_get(fetch, url, filename)
        if status in REDIRECT_STATUSES:  # the one allowed hop; its target is never echoed
            _require(_allowed_redirect(location), "mirror-download",
                     f"{filename}: HTTP {status} redirect refused")
            status, location, body = _mirror_get(fetch, location, filename)
        _require(status == 200, "mirror-download", f"{filename}: HTTP {status}")
        _require(len(body) == pin["bytes"], "size", f"{filename}: {len(body)}")
        digest = hashlib.sha256(body).hexdigest()
        _require(digest == pin["sha256"], "sha256", f"{filename}: {digest}")
        path = directory / filename
        _local_io(filename, lambda: path.write_bytes(body))
        try:
            shown = run(["dpkg-deb", "--show", SHOW_FORMAT, str(path)])
        except OSError as error:  # dpkg-deb could not run: no parse
            raise PinError("deb-unexpected", f"{filename}: {type(error).__name__}") from None
        fields = shown.stdout.splitlines() if shown.returncode == 0 else []
        _require(len(fields) == 3 and fields[0] == pin["name"], "deb-unexpected",
                 f"{filename}: exit {shown.returncode} {fields}")
        _require(fields[1] == pin["version"], "version", f"{filename}: {fields[1]}")
        _require(fields[2] == pin["architecture"], "architecture", f"{filename}: {fields[2]}")
        print(f"mirror: {filename} {digest}")
        paths.append(path)
    return paths


def _run(argv: Sequence[str]) -> subprocess.CompletedProcess:
    """Default dpkg seam: captures stdout for parsing and echoes it to the job log."""
    result = subprocess.run(list(argv), check=False, capture_output=True, text=True,
                            stdin=subprocess.DEVNULL)
    sys.stdout.write(result.stdout)
    sys.stderr.write(result.stderr)
    return result


def _read_bytes(path: Path) -> bytes:
    return Path(path).read_bytes()


# Checks each .deb (dpkg-deb fields, size, sha256, complete set), installs them with
# one `sudo dpkg --install`, then checks installed state and copyright bytes.
# Same checks as the former inline ci.yml block; nothing installs if an earlier check refuses.
def admit(manifest: Mapping, debs: Sequence[Path], run: Runner | None = None,
          read_bytes: ByteReader | None = None) -> None:
    validate(manifest)
    run = run or _run
    read_bytes = read_bytes or _read_bytes
    host = run(["dpkg", "--print-architecture"])
    _require(host.returncode == 0 and host.stdout.strip() == HOST_ARCH, "host-arch",
             host.stdout.strip())
    expected = {p["name"]: p for p in manifest["packages"]}
    seen, archives = set(), []
    for path in sorted(Path(d) for d in debs):
        shown = run(["dpkg-deb", "--show", SHOW_FORMAT, str(path)])
        fields = shown.stdout.splitlines() if shown.returncode == 0 else []
        _require(len(fields) == 3 and fields[0] in expected and fields[0] not in seen,
                 "deb-unexpected", f"{path.name}: {fields}")
        pin = expected[fields[0]]
        _require(fields[1] == pin["version"], "version", f"{path.name}: {fields[1]}")
        _require(fields[2] == pin["architecture"], "architecture", f"{path.name}: {fields[2]}")
        data = read_bytes(path)
        _require(len(data) == pin["bytes"], "size", f"{path.name}: {len(data)}")
        digest = hashlib.sha256(data).hexdigest()
        _require(digest == pin["sha256"], "sha256", f"{path.name}: {digest}")
        seen.add(fields[0])
        archives.append(str(path))
        print(fields, digest)
    _require(seen == set(expected), "incomplete-set", f"missing {sorted(set(expected) - seen)}")
    # Direct installation cannot resolve or download any unreviewed extra archive.
    # A missing host dependency is a setup failure; never force or repair it here.
    install = run(["sudo", "dpkg", "--install", *archives])
    _require(install.returncode == 0, "install-failed", f"exit {install.returncode}")
    for pin in manifest["packages"]:
        query = run(["dpkg-query", "--show", QUERY_FORMAT, pin["name"]])
        state = query.stdout.splitlines() if query.returncode == 0 else []
        _require(state == ["install ok installed", pin["version"], pin["architecture"]],
                 "installed-state", f'{pin["name"]}: {state}')
        try:
            notice = read_bytes(Path(pin["copyright_path"]))
        except OSError:
            raise PinError("copyright-missing", pin["copyright_path"]) from None
        _require(hashlib.sha256(notice).hexdigest() == pin["copyright_sha256"],
                 "copyright-sha256", pin["copyright_path"])
        print(pin["copyright_path"], pin["copyright_sha256"])


def _publish_selection(workdir: Path, name: str) -> None:
    """Atomically names the directory `admit` reads (a rename replaces the file whole)."""
    pending = workdir / f"{ADMIT_FROM}.new"
    _local_io("admit selection", lambda: pending.write_text(name, encoding="utf-8"))
    _local_io("admit selection", lambda: os.replace(pending, workdir / ADMIT_FROM))


# Returns the archives of the published selection; refuses when none is published or valid.
def _selected_archives(workdir: Path) -> list[Path]:
    try:
        name = (workdir / ADMIT_FROM).read_text(encoding="utf-8")
    except (OSError, ValueError):
        name = ""
    _require(_SELECTION.fullmatch(name) is not None and (workdir / name).is_dir(),
             "incomplete-set", "no valid acquisition selection; run `acquire` first")
    return sorted((workdir / name).glob("*.deb"))


def _load(path: Path) -> Mapping:
    try:
        return json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise PinError("schema", f"{path}: {error}") from None


def _default_workdir() -> Path | None:
    runner_temp = os.environ.get("RUNNER_TEMP")
    return Path(runner_temp) / "ubuntu-pins" if runner_temp else None


# CLI entry point: returns 0 on success, 1 on a PinError (reason printed to stderr).
# The keyword seams (tests) replace apt, index, HTTP and dpkg access; None uses the real ones.
def main(argv: Sequence[str] | None = None, *, run_apt: AptRunner | None = None,
         read_indexes: IndexReader | None = None, fetch: HttpFetch | None = None,
         run: Runner | None = None, read_bytes: ByteReader | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("step", choices=("validate", "acquire", "admit"))
    parser.add_argument("--manifest", type=Path, default=MANIFEST)
    parser.add_argument("--workdir", type=Path, default=_default_workdir())
    args = parser.parse_args(argv)
    if args.step != "validate" and args.workdir is None:
        parser.error("--workdir is required when RUNNER_TEMP is not set")
    try:
        if args.step == "acquire":  # withdraw first, so no later exit leaves an old selection
            args.workdir.mkdir(parents=True, exist_ok=True)
            withdraw = (args.workdir / ADMIT_FROM).unlink
            _local_io("admit selection", lambda: withdraw(missing_ok=True))
        manifest = _load(args.manifest)
        if args.step == "validate":
            validate(manifest)
        elif args.step == "acquire":
            try:
                debs, where = acquire(manifest, args.workdir, run_apt, read_indexes), DEBS_DIR
            except PinError as error:
                if error.reason not in FALLBACK_REASONS:
                    raise
                print(f"ubuntu_pins: fallback after {error.reason}", flush=True)
                debs = acquire_mirror(manifest, args.workdir, fetch, run)
                where = debs[0].parent.name
            _publish_selection(args.workdir, where)
            print(f"acquired {len(debs)} archives in {args.workdir / where}")
        else:
            admit(manifest, _selected_archives(args.workdir), run, read_bytes)
    except PinError as error:
        print(f"ubuntu_pins: {error.reason} {error.detail}".rstrip(), file=sys.stderr)
        return 1
    print(f"ubuntu_pins: {args.step} ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
