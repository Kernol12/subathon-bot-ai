# SPDX-License-Identifier: GPL-3.0-or-later
"""CI-PIN-002 (#1126, #1163) examples for tools/ubuntu_pins.py; contract ci-setup-gates-v1 §7, §7.1.

Offline and synthetic: fake apt/dpkg runners, invented package names, no network and no
real .deb files. Expected values are written out here, not taken from the module.
The #1163 rows (release-mirror fallback) are listed in its tests-stage case table.
"""
from contextlib import redirect_stderr, redirect_stdout
import copy
import hashlib
import http.client
from io import BytesIO, StringIO
import json
import os
from pathlib import Path
import ssl
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import urllib.error

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import ubuntu_pins as pins

SNAPSHOT = "20261203T060000Z"
SNAPSHOT_URI = "https://snapshot.ubuntu.com/ubuntu/20261203T060000Z"
OTHER_SNAPSHOT = "20250101T000000Z"  # a second valid ID: no step may hard-code SNAPSHOT
OTHER_URI = "https://snapshot.ubuntu.com/ubuntu/20250101T000000Z"
KEYRING = "/usr/share/keyrings/ubuntu-archive-keyring.gpg"
SUITES = ["noble", "noble-updates", "noble-security"]
SHOW = "--showformat=${Package}\n${Version}\n${Architecture}"
QUERY = "--showformat=${Status}\n${Version}\n${Architecture}"
# name, version, url filename (epoch dropped), ubuntu_suites
PINS = [
    ("alpha-dev", "1.0-1", "alpha-dev_1.0-1_amd64.deb", ["noble"]),
    ("alpha1", "1.0-1", "alpha1_1.0-1_amd64.deb", ["noble"]),
    ("beta-dev", "2.0-0ubuntu0.1", "beta-dev_2.0-0ubuntu0.1_amd64.deb", ["noble-security"]),
    ("beta2", "2.0-0ubuntu0.1", "beta2_2.0-0ubuntu0.1_amd64.deb", ["noble-security"]),
    ("gamma-dev", "3.0-1ubuntu1.2", "gamma-dev_3.0-1ubuntu1.2_amd64.deb", ["noble-updates", "noble-security"]),
    ("gamma3", "3.0-1ubuntu1.2", "gamma3_3.0-1ubuntu1.2_amd64.deb", ["noble-updates", "noble-security"]),
    ("delta-dev", "1:4.0-1ubuntu1", "delta-dev_4.0-1ubuntu1_amd64.deb", ["noble-updates", "noble-security"]),
    ("delta4", "1:4.0-1ubuntu1", "delta4_4.0-1ubuntu1_amd64.deb", ["noble-updates", "noble-security"]),
]


def deb_bytes(name):
    return f"synthetic deb {name}".encode()


def notice_bytes(name):
    return f"synthetic copyright {name}".encode()


def manifest():
    packages = [{
        "name": name, "version": version, "architecture": "amd64",
        "url": f"https://archive.ubuntu.com/ubuntu/pool/main/s/synthetic/{filename}",
        "bytes": len(deb_bytes(name)), "sha256": hashlib.sha256(deb_bytes(name)).hexdigest(),
        "copyright_path": f"/usr/share/doc/{name}/copyright",
        "copyright_sha256": hashlib.sha256(notice_bytes(name)).hexdigest(),
        "copyright_link": None, "copyright_resolved_path": f"/usr/share/doc/{name}/copyright",
        "depends": "libc6 (>= 2.38)", "ubuntu_suites": list(suites),
    } for name, version, filename, suites in PINS]
    return {"schema_version": 1, "scope": "synthetic", "upstream": {}, "snapshot": SNAPSHOT,
            "packages": packages, "remaining_obligations": []}


def stanza(name, version, size, sha, arch="amd64"):
    return (f"Package: {name}\nArchitecture: {arch}\nVersion: {version}\n"
            f"Filename: pool/main/s/synthetic/{name}.deb\nSize: {size}\nSHA256: {sha}\n")


def indexes(m=None, drop=(), extra=None):
    """{suite: Packages text}: each pin in each of its listed suites, plus a newer decoy."""
    found = {suite: [stanza("unrelated", "9.9-1", 10, "cc" * 32)] for suite in SUITES}
    for p in (m or manifest())["packages"]:
        for suite in p["ubuntu_suites"]:
            if (p["name"], suite) not in drop:
                found[suite].append(stanza(p["name"], p["version"], p["bytes"], p["sha256"]))
    found["noble-updates"].append(stanza("alpha1", "1.0-2", 7, "dd" * 32))
    for suite, text in (extra or []):
        found[suite].append(text)
    return {suite: "\n".join(items) for suite, items in found.items()}


def with_package(field, value, index=1):
    m = manifest()
    m["packages"][index][field] = value
    return m


def deb822(text):
    """Parse deb822 stanzas into [{key: [whole tokens]}]; refuses continuation lines."""
    stanzas = []
    for block in text.strip().split("\n\n"):
        fields = {}
        for line in block.splitlines():
            key, sep, value = line.partition(":")
            if not sep or key != key.strip() or line[0].isspace() or key in fields:
                raise AssertionError(f"not one deb822 field: {line!r}")
            fields[key] = value.split()
        stanzas.append(fields)
    return stanzas


def assert_private_sources(text, uri=SNAPSHOT_URI):
    """Whole-token equality of the one private stanza; no other field or stanza."""
    expected = [{"Types": ["deb"], "URIs": [uri], "Suites": SUITES, "Components": ["main"],
                 "Architectures": ["amd64"], "Signed-By": [KEYRING]}]
    if deb822(text) != expected:
        raise AssertionError(f"private sources differ: {deb822(text)}")


def apt_options(argv):
    return [argv[i + 1] for i, token in enumerate(argv) if token == "-o"]


def assert_only_private_source(argv, files, uri=SNAPSHOT_URI):
    """apt reads one deb822 *.sources file in Dir::Etc::sourceparts and no other source.

    files maps each regular file under the work directory to its text at update time.
    Dir::Etc::sourcelist must be absent or empty; no other *.list/*.sources file anywhere
    and no other file in sourceparts. apt parses deb822 only from a *.sources file (T1126-7).
    """
    dirs = dict(o.split("=", 1) for o in apt_options(argv) if o.startswith("Dir::"))
    source_list, parts = Path(dirs["Dir::Etc::sourcelist"]), Path(dirs["Dir::Etc::sourceparts"])
    if files.get(source_list, "").strip():
        raise AssertionError(f"Dir::Etc::sourcelist is not empty: {files[source_list]!r}")
    found = [f for f in files
             if f != source_list and (f.parent == parts or f.suffix in (".list", ".sources"))]
    if len(found) != 1 or found[0].parent != parts or found[0].suffix != ".sources":
        raise AssertionError(f"not exactly one private .sources file: {found}")
    assert_private_sources(files[found[0]], uri)


class FakeApt:
    """apt-get seam: records (argv, cwd); writes synthetic .deb files on download."""

    def __init__(self, update_rc=0, download_rc=0, index_text=None, partial=False):
        self.calls, self.update_rc, self.download_rc, self.partial = [], update_rc, download_rc, partial
        self.index_text, self.index_dirs, self.sources_seen = index_text or indexes(), [], []
        self.index_reads_at = []  # #1163: number of apt calls made before each index read

    def __call__(self, argv, cwd):
        argv = list(argv)
        self.calls.append((argv, Path(cwd)))
        if argv[-1] == "update":
            texts = [f.read_text(errors="replace") for f in self.workdir.rglob("*") if f.is_file()]
            self.sources_seen = [text for text in texts if "Types:" in text]
            self.update_argv = argv
            self.update_files = {f: f.read_text(errors="replace") for f in self.workdir.rglob("*") if f.is_file()}
            return subprocess.CompletedProcess(argv, self.update_rc, "",
                                               "" if not self.update_rc else "503  Service Unavailable")
        if self.download_rc == 0:
            for name, *_ in PINS:
                (Path(cwd) / f"{name}.deb").write_bytes(deb_bytes(name))
        elif self.partial:  # #1163: a failed download leaves a truncated archive behind
            (Path(cwd) / "alpha1.deb").write_bytes(deb_bytes("alpha1")[:9])
        return subprocess.CompletedProcess(argv, self.download_rc, "", "")

    def read_indexes(self, lists_dir):
        self.index_dirs.append(Path(lists_dir))
        self.index_reads_at.append(len(self.calls))
        return self.index_text


class FakeSystem:
    """dpkg seam: dpkg/dpkg-deb/dpkg-query/sudo commands and file reads, all in memory."""

    def __init__(self, m):
        self.calls, self.host = [], "amd64"
        self.fields = {Path(f"/fake/{p['name']}.deb"): [p["name"], p["version"], "amd64"]
                       for p in m["packages"]}
        self.files = {path: deb_bytes(f[0]) for path, f in self.fields.items()}
        self.files.update({Path(p["copyright_path"]): notice_bytes(p["name"]) for p in m["packages"]})
        self.installed = {p["name"]: ["install ok installed", p["version"], "amd64"] for p in m["packages"]}
        self.install_rc = 0

    def debs(self):
        return sorted(self.fields)

    def run(self, argv):
        argv = list(argv)
        self.calls.append(argv)
        if argv == ["dpkg", "--print-architecture"]:
            out, rc = self.host + "\n", 0
        elif argv[:3] == ["dpkg-deb", "--show", SHOW] and len(argv) == 4:
            out, rc = "\n".join(self.fields[Path(argv[3])]) + "\n", 0
        elif argv[:3] == ["sudo", "dpkg", "--install"]:
            out, rc = "", self.install_rc
        elif argv[:3] == ["dpkg-query", "--show", QUERY] and len(argv) == 4:
            out, rc = "\n".join(self.installed[argv[3]]) + "\n", 0
        else:
            raise AssertionError(f"unexpected command {argv}")
        return subprocess.CompletedProcess(argv, rc, out, "")

    def read_bytes(self, path):
        if Path(path) not in self.files:
            raise FileNotFoundError(path)
        return self.files[Path(path)]

    def installs(self):
        return [c for c in self.calls if c[:3] == ["sudo", "dpkg", "--install"]]


def admit_with(change, m=None):
    m = m or manifest()
    system = FakeSystem(m)
    debs = change(system) or system.debs()
    try:
        pins.admit(m, debs, run=system.run, read_bytes=system.read_bytes)
    finally:
        admit_with.last = system


def acquire_with(apt, m=None):
    with tempfile.TemporaryDirectory() as tmp:
        apt.workdir = acquire_with.workdir = Path(tmp).resolve()
        return pins.acquire(m or manifest(), apt.workdir, run_apt=apt, read_indexes=apt.read_indexes)


def set_field(system, name, slot, value):
    system.fields[Path(f"/fake/{name}.deb")][slot] = value


def add_intruder(system):
    system.fields[Path("/fake/intruder.deb")] = ["intruder", "1.0-1", "amd64"]
    system.files[Path("/fake/intruder.deb")] = deb_bytes("intruder")


def drop_notice(system):
    del system.files[Path("/usr/share/doc/alpha1/copyright")]


def bad_notice(system):
    system.files[Path("/usr/share/doc/alpha1/copyright")] = b"other bytes"


# #1163 (§7.1): the release mirror, written out here rather than taken from the module.
RELEASE = "https://github.com/Kernol12/subathon-bot-ai/releases/download/ubuntu-pins-{}/{}"
POOL = {filename: name for name, _, filename, _ in PINS}  # pool file name -> package
ASSET_HOST = "https://release-assets.githubusercontent.com/"  # the one allowed redirect host
# T1163-1: opaque asset paths with a synthetic query; never derivable from the pool file name.
LOCATION = {filename: f"{ASSET_HOST}github-production-release-asset/1163{i}?sp=r&sv=synthetic&rscd=attachment"
            for i, filename in enumerate(sorted(POOL))}
TARGET = {location: filename for filename, location in LOCATION.items()}
SECOND_HOP = f"{ASSET_HOST}github-production-release-asset/second-hop?sp=r&sv=synthetic"  # T1163-2
TOKEN = "synthetic-token-1163"  # planted in the environment; must never be sent


def release_urls(snapshot=SNAPSHOT):
    return sorted(RELEASE.format(snapshot, filename) for filename in POOL)


def first_hops(urls):
    """The Location answered to each release request in urls[0::2], whole and unchanged."""
    return [LOCATION.get(url.rsplit("/", 1)[-1], "no such release file") for url in urls[0::2]]


class FakeHttp:
    """HTTP seam: one call is one GET; records (url, headers, timeout).

    A github.com URL answers 302 to LOCATION[pool file name] (200 with the bytes when
    redirect=False); that Location, requested unchanged, answers 200 with the pool file's
    bytes, and any other URL answers 200 with b"unknown". answers[n]
    replaces the n-th answer (0-based); an exception instance is raised instead.
    bodies[pool file name] replaces served bytes. stdout_at_first is the captured stdout
    when the first request is made.
    """

    def __init__(self, redirect=True, answers=None, bodies=None):
        self.requests, self.redirect = [], redirect
        self.answers, self.bodies = answers or {}, bodies or {}
        self.stdout = self.stdout_at_first = None

    def __call__(self, url, headers, timeout):
        n = len(self.requests)
        self.requests.append((url, dict(headers), timeout))
        if n == 0 and self.stdout is not None:
            self.stdout_at_first = self.stdout.getvalue()
        if n in self.answers:
            if isinstance(self.answers[n], BaseException):
                raise self.answers[n]
            return self.answers[n]
        filename = url.rsplit("/", 1)[-1]
        if url.startswith("https://github.com/") and self.redirect:
            return 302, LOCATION.get(filename, ASSET_HOST + "unknown"), b""
        filename = TARGET.get(url, filename)
        body = deb_bytes(POOL[filename]) if filename in POOL else b"unknown"
        return 200, None, self.bodies.get(filename, body)

    def urls(self):
        return [url for url, _, _ in self.requests]


class FakeDiskSystem(FakeSystem):
    """FakeSystem whose dpkg-deb and file reads use real files; fields are looked up by bytes.

    show[name] = (returncode, stdout) replaces dpkg-deb's answer for that package's bytes;
    unknown bytes answer exit 2. installed_files records {path: bytes} and the listing of
    each archive directory at the install call.
    """

    def __init__(self, m, show=None):
        super().__init__(m)
        self.by_bytes = {deb_bytes(p["name"]): p for p in m["packages"]}
        self.show, self.shown, self.installed_files, self.install_dirs = show or {}, [], {}, {}

    def run(self, argv):
        argv = list(argv)
        if argv[:3] == ["dpkg-deb", "--show", SHOW] and len(argv) == 4:
            self.calls.append(argv)
            self.shown.append(Path(argv[3]).name)
            pin = self.by_bytes.get(Path(argv[3]).read_bytes())
            if pin is None:
                return subprocess.CompletedProcess(argv, 2, "", "not a debian archive")
            rc, out = self.show.get(pin["name"], (0, f'{pin["name"]}\n{pin["version"]}\namd64\n'))
            return subprocess.CompletedProcess(argv, rc, out, "")
        if argv[:3] == ["sudo", "dpkg", "--install"]:
            self.installed_files = {Path(a): Path(a).read_bytes() for a in argv[3:]}
            self.install_dirs = {Path(a).parent: sorted(os.listdir(Path(a).parent)) for a in argv[3:]}
        return super().run(argv)

    def read_bytes(self, path):
        return self.files[Path(path)] if Path(path) in self.files else Path(path).read_bytes()


def mirror_with(http, m=None, system=None):
    """Runs acquire_mirror in a work dir holding a snapshot leftover; returns (names, listing, bytes)."""
    m = m or manifest()
    system = mirror_with.last = system or FakeDiskSystem(m)
    with tempfile.TemporaryDirectory() as tmp:
        workdir = Path(tmp).resolve()
        (workdir / "debs").mkdir()
        (workdir / "debs" / "alpha1.deb").write_bytes(deb_bytes("alpha1")[:9])
        with mock.patch.dict(os.environ, {"GITHUB_TOKEN": TOKEN, "GH_TOKEN": TOKEN}):
            paths = pins.acquire_mirror(m, workdir, fetch=http, run=system.run)
        listing = {str(p.parent.relative_to(workdir)): sorted(os.listdir(p.parent)) for p in paths}
        return [p.name for p in paths], listing, {p.name: p.read_bytes() for p in paths}


def cli_steps(steps, m=None, apt=None, http=None, system=None, read_indexes=None):
    """Runs CLI steps in one work dir with the fakes; returns [(rc, stdout lines, stderr lines)]."""
    http = cli_steps.http = http or FakeHttp()
    system = cli_steps.system = system or FakeDiskSystem(manifest())
    results = []
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp).resolve()
        (tmp / "manifest.json").write_text(json.dumps(m or manifest()), encoding="utf-8")
        if apt is not None:
            apt.workdir = tmp / "work"
        for step in steps:
            out, err = StringIO(), StringIO()
            http.stdout = out
            with redirect_stdout(out), redirect_stderr(err):
                rc = pins.main([step, "--manifest", str(tmp / "manifest.json"), "--workdir", str(tmp / "work")],
                               run_apt=apt, read_indexes=read_indexes or (apt and apt.read_indexes), fetch=http,
                               run=system.run, read_bytes=system.read_bytes)
            results.append((rc, out.getvalue().splitlines(), err.getvalue().splitlines()))
    return results


m_bad_size, m_bad_sha = with_package("bytes", len(deb_bytes("alpha1")) + 1), with_package("sha256", "aa" * 32)
m_dup = manifest()
m_dup["packages"][1] = copy.deepcopy(m_dup["packages"][0])
m_extra = manifest()
m_extra["source_metadata"] = "https://archive.ubuntu.com/ubuntu/dists/noble-updates/main/binary-amd64/Packages.xz"
alpha1 = manifest()["packages"][1]

# Refusal sweep: one row per reason; each row changes exactly one input of a valid case.
SWEEP = {
    "schema": lambda: pins.validate(with_package("bytes", "42")),
    "snapshot-format": lambda: pins.validate({**manifest(), "snapshot": "20261203T06000Z"}),
    "package-count": lambda: pins.validate({**manifest(), "packages": manifest()["packages"][:7]}),
    "duplicate-package": lambda: pins.validate(m_dup),
    "url-filename": lambda: pins.validate(with_package(
        "url", "https://archive.ubuntu.com/ubuntu/pool/main/s/synthetic/alpha1_1.0-2_amd64.deb")),
    "unknown-suite": lambda: pins.validate(with_package("ubuntu_suites", ["noble-backports"])),
    "source-metadata": lambda: pins.validate(m_extra),
    "apt-update": lambda: acquire_with(FakeApt(update_rc=100)),
    "apt-download": lambda: acquire_with(FakeApt(download_rc=100)),
    "index-missing": lambda: pins.check_index(manifest(), indexes(drop=[("alpha1", "noble")])),
    "index-suite": lambda: pins.check_index(manifest(), indexes(
        drop=[("alpha1", "noble")],
        extra=[("noble-updates", stanza("alpha1", "1.0-1", alpha1["bytes"], alpha1["sha256"]))])),
    "index-size": lambda: pins.check_index(m_bad_size, indexes(manifest())),
    "index-sha256": lambda: pins.check_index(m_bad_sha, indexes(manifest())),
    "index-duplicate": lambda: pins.check_index(manifest(), indexes(
        extra=[("noble", stanza("alpha1", "1.0-1", alpha1["bytes"], alpha1["sha256"]))])),
    "host-arch": lambda: admit_with(lambda s: setattr(s, "host", "arm64")),
    "deb-unexpected": lambda: admit_with(add_intruder),
    "version": lambda: admit_with(lambda s: set_field(s, "alpha1", 1, "1.0-2")),
    "architecture": lambda: admit_with(lambda s: set_field(s, "alpha1", 2, "i386")),
    "size": lambda: admit_with(lambda s: None, m_bad_size),
    "sha256": lambda: admit_with(lambda s: None, m_bad_sha),
    "incomplete-set": lambda: admit_with(lambda s: s.debs()[1:]),
    "install-failed": lambda: admit_with(lambda s: setattr(s, "install_rc", 1)),
    "installed-state": lambda: admit_with(
        lambda s: s.installed.__setitem__("alpha1", ["deinstall ok config-files", "1.0-1", "amd64"])),
    "copyright-missing": lambda: admit_with(drop_notice),
    "copyright-sha256": lambda: admit_with(bad_notice),
    "mirror-download": lambda: mirror_with(FakeHttp(answers={0: (404, None, b"")})),  # #1163 K2
}
BEFORE_INSTALL = {"host-arch", "deb-unexpected", "version", "architecture", "size", "sha256",
                  "incomplete-set"}


def alpha1_only(text):
    """Indexes where alpha1's only stanza in its one listed suite (noble) is `text`."""
    return indexes(drop=[("alpha1", "noble")], extra=[("noble", text)])


def installed_alpha1(*lines):
    return lambda: admit_with(lambda s: s.installed.__setitem__("alpha1", list(lines)))


A1 = (alpha1["bytes"], alpha1["sha256"])
SIBLING = (len(deb_bytes("alpha1-dev")), hashlib.sha256(deb_bytes("alpha1-dev")).hexdigest())
# Further sweep rows (fix round 1): (reason, label, row); each changes one input of a valid case.
MORE_ROWS = [
    # T1126-1: ci.yml l.1287 compares [Status, Version, Architecture]; one conjunct wrong per row.
    ("installed-state", "installed Version", installed_alpha1("install ok installed", "1.0-2", "amd64")),
    ("installed-state", "installed Architecture", installed_alpha1("install ok installed", "1.0-1", "i386")),
    ("installed-state", "installed fourth line",
     installed_alpha1("install ok installed", "1.0-1", "amd64", "x")),
    # T1126-2: whole-token Package and Version; only exact equality finds the pin.
    ("index-missing", "Package prefix",
     lambda: pins.check_index(manifest(), alpha1_only(stanza("alpha", "1.0-1", *A1)))),
    ("index-missing", "Package extension",
     lambda: pins.check_index(manifest(), alpha1_only(stanza("alpha1-dev", "1.0-1", *A1)))),
    ("index-missing", "longer-named sibling, own bytes",
     lambda: pins.check_index(manifest(), alpha1_only(stanza("alpha1-dev", "1.0-1", *SIBLING)))),
    ("index-missing", "Version extension",
     lambda: pins.check_index(manifest(), alpha1_only(stanza("alpha1", "1.0-11", *A1)))),
    ("index-missing", "Version prefix",
     lambda: pins.check_index(manifest(), alpha1_only(stanza("alpha1", "1.0", *A1)))),
    # T1126-6: ci.yml l.1267 requires exactly three dpkg-deb lines.
    ("deb-unexpected", "dpkg-deb two lines",
     lambda: admit_with(lambda s: s.fields[Path("/fake/alpha1.deb")].__delitem__(2))),
    ("deb-unexpected", "dpkg-deb four lines",
     lambda: admit_with(lambda s: s.fields[Path("/fake/alpha1.deb")].append("x"))),
]


class RefusalSweepTests(unittest.TestCase):
    def test_sweep_covers_the_closed_reason_set(self):
        self.assertEqual(set(SWEEP), set(pins.REASONS))

    def test_each_row_refuses_with_its_own_reason(self):
        for reason, row in SWEEP.items():
            with self.subTest(reason=reason):
                with self.assertRaises(pins.PinError) as caught:
                    row()
                self.assertEqual(caught.exception.reason, reason)
                if reason in BEFORE_INSTALL:
                    self.assertEqual(admit_with.last.installs(), [])

    def test_more_rows_refuse_with_their_reason(self):
        for reason, label, row in MORE_ROWS:
            with self.subTest(reason=reason, row=label):
                self.assertIn(reason, SWEEP)
                with self.assertRaises(pins.PinError) as caught:
                    row()
                self.assertEqual(caught.exception.reason, reason)
                if reason in BEFORE_INSTALL:
                    self.assertEqual(admit_with.last.installs(), [])


class ValidateTests(unittest.TestCase):
    def assert_refused(self, m, reason):
        with self.assertRaises(pins.PinError) as caught:
            pins.validate(m)
        self.assertEqual(caught.exception.reason, reason)

    def test_control_manifest_with_epoch_versions_is_accepted(self):
        self.assertIsNone(pins.validate(manifest()))

    def test_snapshot_id_near_misses(self):
        for bad in ["20261203T0600000Z", "20261203t060000Z", "20261203T060000", "20261203T060000Z ",
                    "2026-12-03T060000Z", "20261303T060000Z", ""]:
            with self.subTest(snapshot=bad):
                self.assert_refused({**manifest(), "snapshot": bad}, "snapshot-format")

    def test_nine_packages_refused(self):
        extra = {**copy.deepcopy(alpha1), "name": "epsilon",
                 "url": "https://archive.ubuntu.com/ubuntu/pool/main/s/synthetic/epsilon_1.0-1_amd64.deb"}
        self.assert_refused({**manifest(), "packages": manifest()["packages"] + [extra]}, "package-count")

    def test_url_filename_near_misses(self):
        base = "https://archive.ubuntu.com/ubuntu/pool/main/s/synthetic/"
        for index, name in [(1, "alpha1_1.0-1_arm64.deb"), (1, "xalpha1_1.0-1_amd64.deb"),
                            (1, "alpha1_1.0-1_amd64.udeb"), (7, "delta4_1:4.0-1ubuntu1_amd64.deb"),
                            (7, "delta4_1%3a4.0-1ubuntu1_amd64.deb")]:
            with self.subTest(filename=name):
                self.assert_refused(with_package("url", base + name, index), "url-filename")

    def test_suite_near_misses(self):
        for suites in [["noble-securityx"], ["Noble"], ["jammy"], ["noble", "noble-proposed"]]:
            with self.subTest(suites=suites):
                self.assert_refused(with_package("ubuntu_suites", suites), "unknown-suite")

    def test_schema_errors(self):
        no_sha = manifest()
        del no_sha["packages"][1]["sha256"]
        no_snapshot = manifest()
        del no_snapshot["snapshot"]
        for label, m in [("missing sha256", no_sha), ("missing snapshot", no_snapshot),
                         ("short sha256", with_package("sha256", "aa" * 31)),
                         ("upper sha256", with_package("sha256", "AA" * 32)),
                         ("empty suites", with_package("ubuntu_suites", [])),
                         ("schema_version 2", {**manifest(), "schema_version": 2}),
                         ("unknown key", {**manifest(), "extra": True})]:
            with self.subTest(label):
                self.assert_refused(m, "schema")


class SourcesTextTests(unittest.TestCase):
    def test_exact_tokens_and_no_system_sources(self):
        assert_private_sources(pins.sources_text(SNAPSHOT))

    def test_token_comparison_rejects_near_misses(self):
        good = (f"Types: deb\nURIs: {SNAPSHOT_URI}\nSuites: noble noble-updates noble-security\n"
                f"Components: main\nArchitectures: amd64\nSigned-By: {KEYRING}\n")
        assert_private_sources(good)
        for old, new in [("060000Z", "060001Z"), ("noble-security", "noble-securityx"),
                         ("ubuntu-archive-keyring.gpg", "ubuntu-archive-keyring.gpg.bak"),
                         ("Components: main", "Components: main universe"),
                         ("Signed-By", "Snapshot: enable\nSigned-By"),
                         ("https://snapshot", "mirror+file:/etc/apt/apt-mirrors.txt https://snapshot")]:
            with self.subTest(near_miss=new):
                with self.assertRaises(AssertionError):
                    assert_private_sources(good.replace(old, new, 1))

    def test_second_valid_snapshot_id_is_used(self):
        assert_private_sources(pins.sources_text(OTHER_SNAPSHOT), OTHER_URI)
        self.assertIsNone(pins.validate({**manifest(), "snapshot": OTHER_SNAPSHOT}))
        apt = FakeApt()
        acquire_with(apt, {**manifest(), "snapshot": OTHER_SNAPSHOT})
        assert_only_private_source(apt.update_argv, apt.update_files, OTHER_URI)

    def test_malformed_snapshot_id_refused(self):
        for bad in ["20261203T06000Z", "20261203T060000Z/", "../20261203T060000Z"]:
            with self.subTest(snapshot=bad):
                with self.assertRaises(pins.PinError) as caught:
                    pins.sources_text(bad)
                self.assertEqual(caught.exception.reason, "snapshot-format")


class OnlyPrivateSourceTests(unittest.TestCase):
    """T1126-4: self-check of assert_only_private_source; each near miss adds or misplaces one source."""

    def test_control_and_near_misses(self):
        argv = ["apt-get", "-o", "Dir::Etc::sourcelist=/w/etc/sources.list",
                "-o", "Dir::Etc::sourceparts=/w/etc/parts", "update"]
        source_list, parts = Path("/w/etc/sources.list"), Path("/w/etc/parts")
        good_text = (f"Types: deb\nURIs: {SNAPSHOT_URI}\nSuites: noble noble-updates noble-security\n"
                     f"Components: main\nArchitectures: amd64\nSigned-By: {KEYRING}\n")
        one_line = "deb https://archive.ubuntu.com/ubuntu noble main\n"
        good = {parts / "snapshot.sources": good_text}
        assert_only_private_source(argv, good)
        assert_only_private_source(argv, {**good, source_list: ""})
        for label, files in [
                ("one-line deb in sourcelist", {**good, source_list: one_line}),
                ("second .sources in parts", {**good, parts / "extra.sources": good_text}),
                ("second .list in parts", {**good, parts / "extra.list": one_line}),
                ("other file in parts", {**good, parts / "extra": one_line}),
                ("other .sources outside parts", {**good, Path("/w/other.sources"): good_text}),
                ("stanza in a .list file", {parts / "snapshot.list": good_text}),
                ("stanza in sourcelist", {source_list: good_text}),
                ("no source", {})]:
            with self.subTest(label):
                with self.assertRaises(AssertionError):
                    assert_only_private_source(argv, files)


class CheckIndexTests(unittest.TestCase):
    def test_controls_accepted(self):
        beta = manifest()["packages"][3]
        for label, idx in [
            ("each pin once per listed suite", indexes()),
            ("also in an unlisted suite", indexes(extra=[("noble-updates", stanza(
                "beta2", beta["version"], beta["bytes"], beta["sha256"]))])),
            # T1126-2: whole-token near misses beside the true stanza are neither the pin
            # nor a duplicate of it.
            ("longer-named sibling beside the pin",
             indexes(extra=[("noble", stanza("alpha1-dev", "1.0-1", *A1))])),
            ("shorter-named sibling beside the pin", indexes(extra=[("noble", stanza("alpha", "1.0-1", *A1))])),
            ("extended version beside the pin", indexes(extra=[("noble", stanza("alpha1", "1.0-11", *A1))])),
            ("prefix version beside the pin", indexes(extra=[("noble", stanza("alpha1", "1.0", *A1))]))]:
            with self.subTest(label):
                self.assertIsNone(pins.check_index(manifest(), idx))

    def test_only_other_version_or_arch_counts_as_missing(self):
        for label, other in [("version", stanza("alpha1", "1.0-2", alpha1["bytes"], alpha1["sha256"])),
                             ("arch", stanza("alpha1", "1.0-1", alpha1["bytes"], alpha1["sha256"], "i386"))]:
            with self.subTest(label):
                with self.assertRaises(pins.PinError) as caught:
                    pins.check_index(manifest(), indexes(drop=[("alpha1", "noble")], extra=[("noble", other)]))
                self.assertEqual(caught.exception.reason, "index-missing")

    def test_every_listed_suite_must_match(self):
        gamma = manifest()["packages"][4]
        idx = indexes(drop=[("gamma-dev", "noble-security")], extra=[(
            "noble-security", stanza("gamma-dev", gamma["version"], gamma["bytes"] + 1, gamma["sha256"]))])
        with self.assertRaises(pins.PinError) as caught:
            pins.check_index(manifest(), idx)
        self.assertEqual(caught.exception.reason, "index-size")


class AcquireTests(unittest.TestCase):
    def test_control_runs_update_and_download_once_each(self):
        apt = FakeApt()
        debs = acquire_with(apt)
        workdir = acquire_with.workdir
        self.assertEqual([argv[-1] == "update" for argv, _ in apt.calls], [True, False])
        download = apt.calls[1][0]
        self.assertEqual(download[download.index("download") + 1:],
                         [f"{name}={version}" for name, version, *_ in PINS])
        for argv, cwd in apt.calls:
            self.assertEqual(argv[0], "apt-get")
            self.assertTrue(cwd.is_relative_to(workdir))
            options = [argv[i + 1] for i, token in enumerate(argv) if token == "-o"]
            self.assertIn("Acquire::Retries=0", options)
            # T1126-3: the only retry setting is one `-o Acquire::Retries=0`; no config file.
            self.assertEqual([t for t in argv if "retries" in t.lower()], ["Acquire::Retries=0"])
            self.assertEqual(argv[argv.index("Acquire::Retries=0") - 1], "-o")
            self.assertEqual([t for t in argv if t.startswith("-c") or t.startswith("--config-file")], [])
            dirs = dict(o.split("=", 1) for o in options if o.startswith("Dir::"))
            for key in ["Dir::Etc::sourcelist", "Dir::Etc::sourceparts", "Dir::State::Lists"]:
                self.assertTrue(Path(dirs[key]).is_relative_to(workdir), key)
        self.assertEqual(len(apt.sources_seen), 1)
        assert_private_sources(apt.sources_seen[0])
        assert_only_private_source(apt.update_argv, apt.update_files)  # T1126-4
        self.assertEqual([f for f, text in apt.update_files.items() if "retries" in text.lower()], [])
        self.assertEqual(len(apt.index_dirs), 1)
        self.assertTrue(apt.index_dirs[0].is_relative_to(workdir))
        self.assertEqual(sorted(p.name for p in debs), sorted(f"{name}.deb" for name, *_ in PINS))

    def test_failures_fail_closed_without_a_second_call(self):
        for label, apt, reason, calls in [
            ("update 503", FakeApt(update_rc=100), "apt-update", 1),
            ("download", FakeApt(download_rc=100), "apt-download", 2),
            ("index before download", FakeApt(index_text=indexes(m_bad_size)), "index-size", 1)]:
            with self.subTest(label):
                with self.assertRaises(pins.PinError) as caught:
                    acquire_with(apt)
                self.assertEqual(caught.exception.reason, reason)
                self.assertEqual(len(apt.calls), calls)


class AdmitTests(unittest.TestCase):
    def test_control_checks_every_deb_before_one_install(self):
        admit_with(lambda s: None)
        calls = admit_with.last.calls
        installs = admit_with.last.installs()
        self.assertEqual(len(installs), 1)
        self.assertEqual(sorted(installs[0][3:]), sorted(str(p) for p in admit_with.last.debs()))
        shows = [i for i, c in enumerate(calls) if c[0] == "dpkg-deb"]
        queries = [i for i, c in enumerate(calls) if c[0] == "dpkg-query"]
        self.assertEqual((len(shows), len(queries)), (8, 8))
        self.assertLess(max(shows), calls.index(installs[0]))
        self.assertLess(calls.index(installs[0]), min(queries))

    def test_duplicate_deb_is_unexpected(self):
        def duplicate(system):  # alpha-dev.deb carries alpha1's fields and bytes
            set_field(system, "alpha-dev", 0, "alpha1")
            system.files[Path("/fake/alpha-dev.deb")] = deb_bytes("alpha1")
        with self.assertRaises(pins.PinError) as caught:
            admit_with(duplicate)
        self.assertEqual(caught.exception.reason, "deb-unexpected")
        self.assertEqual(admit_with.last.installs(), [])


class CliTests(unittest.TestCase):
    def run_cli(self, m):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "manifest.json"
            path.write_text(json.dumps(m), encoding="utf-8")
            out, err = StringIO(), StringIO()
            with redirect_stdout(out), redirect_stderr(err):
                rc = pins.main(["validate", "--manifest", str(path)])
            return rc, err.getvalue()

    def test_validate_exit_codes_and_reason(self):
        self.assertEqual(self.run_cli(manifest())[0], 0)
        rc, err = self.run_cli(m_extra)
        self.assertEqual(rc, 1)
        self.assertEqual(err.splitlines()[0].split()[:2], ["ubuntu_pins:", "source-metadata"])


# #1163: refusals that must not start the fallback; one changed input each, as in SWEEP.
MANIFEST_REFUSALS = {
    "schema": with_package("bytes", "42"),
    "snapshot-format": {**manifest(), "snapshot": "20261203T06000Z"},
    "package-count": {**manifest(), "packages": manifest()["packages"][:7]},
    "duplicate-package": m_dup,
    "url-filename": with_package(
        "url", "https://archive.ubuntu.com/ubuntu/pool/main/s/synthetic/alpha1_1.0-2_amd64.deb"),
    "unknown-suite": with_package("ubuntu_suites", ["noble-backports"]),
    "source-metadata": m_extra,
}
INDEX_REFUSALS = {
    "index-missing": indexes(drop=[("alpha1", "noble")]),
    "index-suite": indexes(drop=[("alpha1", "noble")],
                           extra=[("noble-updates", stanza("alpha1", "1.0-1", *A1))]),
    "index-size": indexes(m_bad_size),
    "index-sha256": indexes(m_bad_sha),
    "index-duplicate": indexes(extra=[("noble", stanza("alpha1", "1.0-1", *A1))]),
}
CREDENTIAL_HEADERS = ("authorization", "proxy-authorization", "cookie")
ALPHA1_FILE = "alpha1_1.0-1_amd64.deb"


def marker(reason):
    return f"ubuntu_pins: fallback after {reason}"


def fallback_lines(lines):
    return [line for line in lines if line.startswith("ubuntu_pins: fallback")]


class MirrorDownloadTests(unittest.TestCase):
    """#1163 rows D, E, F: one anonymous GET per pin, at most one allowed redirect, no retry."""

    def assert_refused(self, http, requests):
        with self.assertRaises(pins.PinError) as caught:
            mirror_with(http)
        self.assertEqual(caught.exception.reason, "mirror-download")
        urls = http.urls()
        self.assertEqual(len(urls), requests)
        self.assertEqual(len(set(urls)), requests)  # no request repeated
        self.assertTrue(set(urls[0::2]) <= set(release_urls()), urls)
        self.assertEqual(urls[1::2], first_hops(urls)[:len(urls[1::2])])
        self.assertEqual(mirror_with.last.installs(), [])

    def test_exact_anonymous_request_per_pin(self):
        http = FakeHttp()
        names, _, _ = mirror_with(http, {**manifest(), "snapshot": OTHER_SNAPSHOT})
        urls = http.urls()
        self.assertEqual(sorted(urls[0::2]), release_urls(OTHER_SNAPSHOT))  # D1
        self.assertIn("https://github.com/Kernol12/subathon-bot-ai/releases/download/"
                      "ubuntu-pins-20250101T000000Z/delta4_4.0-1ubuntu1_amd64.deb", urls)  # D2
        self.assertEqual(urls[1::2], first_hops(urls))  # D3, E1: each Location whole, query kept
        for url, headers, timeout in http.requests:  # D4, D5
            self.assertEqual([h for h in headers if h.lower() in CREDENTIAL_HEADERS], [])
            self.assertEqual([v for v in [url, *headers.values()] if TOKEN in v], [])
            self.assertEqual(timeout, 120)
        self.assertEqual(sorted(names), sorted(POOL))

    def test_direct_answer_without_redirect_is_accepted(self):
        http = FakeHttp(redirect=False)
        names, _, _ = mirror_with(http)
        self.assertEqual(sorted(http.urls()), release_urls())
        self.assertEqual(sorted(names), sorted(POOL))

    def test_refused_redirects_stop_before_the_target(self):
        host = "release-assets.githubusercontent.com"
        credentials = "user:" + "synthetic"  # a placeholder password, not a secret
        for location in [f"https://example.org/synthetic/{ALPHA1_FILE}",
                         f"https://objects.githubusercontent.com/synthetic/{ALPHA1_FILE}",
                         f"https://{host}.example/synthetic/{ALPHA1_FILE}",
                         f"https://x{host}/synthetic/{ALPHA1_FILE}",
                         f"https://evil.{host}/synthetic/{ALPHA1_FILE}",
                         f"http://{host}/synthetic/{ALPHA1_FILE}",
                         f"https://user@{host}/synthetic/{ALPHA1_FILE}",
                         f"https://{credentials}@{host}/synthetic/{ALPHA1_FILE}",
                         f"/synthetic/{ALPHA1_FILE}", None]:
            with self.subTest(location=location):
                self.assert_refused(FakeHttp(answers={0: (302, location, b"")}), 1)
        with self.subTest("second redirect"):
            self.assertNotIn(SECOND_HOP, LOCATION.values())
            http = FakeHttp(answers={1: (302, SECOND_HOP, b"")})
            self.assert_refused(http, 2)
            self.assertNotIn(SECOND_HOP, http.urls())

    def test_failed_answers_refuse_without_repeat_or_later_pin(self):
        for label, answers, requests in [
                ("404", {0: (404, None, b"")}, 1), ("503", {0: (503, None, b"")}, 1),
                ("target 500", {1: (500, None, b"")}, 2),
                ("network error", {0: urllib.error.URLError("synthetic")}, 1),
                ("target network error", {1: urllib.error.URLError("synthetic")}, 2),
                ("timeout", {0: TimeoutError("synthetic")}, 1),
                ("target timeout", {1: TimeoutError("synthetic")}, 2),
                ("third pin 404", {4: (404, None, b"")}, 5)]:
            with self.subTest(label):
                self.assert_refused(FakeHttp(answers=answers), requests)


class MirrorCheckTests(unittest.TestCase):
    """#1163 rows G, H, I1: size and sha256 before dpkg-deb, then the control fields; no install."""

    def assert_refused(self, reason, http=None, m=None, show=None):
        system = FakeDiskSystem(manifest(), show)
        with self.assertRaises(pins.PinError) as caught:
            mirror_with(http or FakeHttp(), m, system)
        self.assertEqual(caught.exception.reason, reason)
        self.assertEqual(system.installs(), [])
        return system

    def test_files_saved_under_pool_names_in_fresh_directory(self):
        names, listing, data = mirror_with(FakeHttp())
        self.assertEqual(sorted(names), sorted(POOL))
        self.assertEqual(list(listing.values()), [sorted(POOL)])  # one directory holding only them
        self.assertEqual(data, {filename: deb_bytes(name) for filename, name in POOL.items()})
        self.assertEqual(sorted(mirror_with.last.shown), sorted(POOL))
        self.assertEqual(mirror_with.last.installs(), [])

    def test_second_acquisition_writes_a_new_directory(self):  # T1163-7, row I3
        system = FakeDiskSystem(manifest())
        with tempfile.TemporaryDirectory() as tmp:
            workdir = Path(tmp).resolve()
            first = pins.acquire_mirror(manifest(), workdir, fetch=FakeHttp(), run=system.run)
            self.assertEqual(sorted(p.name for p in first), sorted(POOL))
            (first[0].parent / "stale.deb").write_bytes(deb_bytes("alpha1"))  # a populated destination
            before = {d for d in workdir.rglob("*") if d.is_dir()}
            second = pins.acquire_mirror(manifest(), workdir, fetch=FakeHttp(), run=system.run)
            directories = {p.parent for p in second}
            self.assertEqual(len(directories), 1)
            directory = directories.pop()
            self.assertNotIn(directory, before)
            self.assertEqual(sorted(os.listdir(directory)), sorted(POOL))
            self.assertEqual({p.name: p.read_bytes() for p in second},
                             {filename: deb_bytes(name) for filename, name in POOL.items()})

    def test_wrong_size_refused_before_dpkg_deb(self):
        system = self.assert_refused("size", m=m_bad_size)
        self.assertNotIn(ALPHA1_FILE, system.shown)

    def test_wrong_sha256_refused_before_dpkg_deb(self):
        other = b"synthetic deb alphaZ"  # same length as alpha1's bytes; dpkg-deb would refuse it
        self.assertEqual(len(other), len(deb_bytes("alpha1")))
        system = self.assert_refused("sha256", http=FakeHttp(bodies={ALPHA1_FILE: other}))
        self.assertNotIn(ALPHA1_FILE, system.shown)

    def test_control_field_refusals(self):
        for reason, label, show in [
                ("deb-unexpected", "dpkg-deb fails", {"alpha1": (2, "alpha1\n1.0-1\namd64\n")}),  # T1163-3
                ("deb-unexpected", "empty output", {"alpha1": (0, "")}),
                ("deb-unexpected", "two lines", {"alpha1": (0, "alpha1\n1.0-1\n")}),
                ("deb-unexpected", "four lines", {"alpha1": (0, "alpha1\n1.0-1\namd64\nx\n")}),
                ("deb-unexpected", "another pin's Package", {"alpha1": (0, "alpha-dev\n1.0-1\namd64\n")}),
                ("version", "other Version", {"alpha1": (0, "alpha1\n1.0-2\namd64\n")}),
                ("version", "epoch dropped", {"delta4": (0, "delta4\n4.0-1ubuntu1\namd64\n")}),
                ("architecture", "i386", {"alpha1": (0, "alpha1\n1.0-1\ni386\n")}),
                ("architecture", "all", {"alpha1": (0, "alpha1\n1.0-1\nall\n")})]:
            with self.subTest(reason=reason, row=label):
                self.assert_refused(reason, show=show)


class FallbackCliTests(unittest.TestCase):
    """#1163 rows A, B, C, I2, J: when `acquire` falls back, what it prints, and the handoff."""

    def test_snapshot_success_makes_no_mirror_request(self):
        [(rc, out, err)] = cli_steps(["acquire"], apt=FakeApt())
        self.assertEqual(rc, 0)
        self.assertEqual(cli_steps.http.requests, [])
        self.assertEqual(fallback_lines(out + err), [])

    def test_apt_refusals_start_one_fallback(self):
        for reason, apt, apt_calls, reads_at in [
                ("apt-update", FakeApt(update_rc=100), ["update"], []),
                ("apt-download", FakeApt(download_rc=100), ["update", "download"], [1])]:
            with self.subTest(reason):
                with mock.patch.object(pins, "check_index", wraps=pins.check_index) as checks:
                    [(rc, out, err)] = cli_steps(["acquire"], apt=apt)
                self.assertEqual(rc, 0)
                # T1163-5: the mirror path reads and checks no index; the snapshot read one, before download
                self.assertEqual(apt.index_reads_at, reads_at)
                self.assertEqual(checks.call_count, len(reads_at))
                self.assertEqual([("download" if "download" in argv else argv[-1]) for argv, _ in apt.calls],
                                 apt_calls)  # no apt retry
                urls = cli_steps.http.urls()
                self.assertEqual(sorted(urls[0::2]), release_urls())  # each pin once
                self.assertEqual(urls[1::2], first_hops(urls))
                self.assertEqual(fallback_lines(out), [marker(reason)])  # B1, B2
                self.assertIsNotNone(cli_steps.http.stdout_at_first)
                self.assertIn(marker(reason), cli_steps.http.stdout_at_first.splitlines())
                self.assertEqual(fallback_lines(err), [])

    def test_other_refusals_make_no_mirror_request(self):
        rows = ([(reason, m, FakeApt(), 0) for reason, m in MANIFEST_REFUSALS.items()]
                + [(reason, manifest(), FakeApt(index_text=idx), 1) for reason, idx in INDEX_REFUSALS.items()])
        for reason, m, apt, apt_calls in rows:
            with self.subTest(reason):
                [(rc, out, err)] = cli_steps(["acquire"], m=m, apt=apt)
                self.assertEqual(rc, 1)
                self.assertEqual(err[0].split()[:2], ["ubuntu_pins:", reason])
                self.assertEqual(len(apt.calls), apt_calls)
                self.assertEqual(cli_steps.http.requests, [])
                self.assertEqual(fallback_lines(out + err), [])

    def test_signature_failure_output_stays_visible(self):
        apt_lines = ["W: GPG error: https://snapshot.ubuntu.com/ubuntu/20261203T060000Z noble InRelease: "
                     "The following signatures were invalid: EXPKEYSIG 871920D1991BC93C",
                     "E: The repository 'https://snapshot.ubuntu.com/ubuntu/20261203T060000Z noble InRelease' "
                     "is not signed."]
        calls = []

        def apt_get(argv, **kwargs):  # the real apt-get writes to the inherited stderr
            calls.append((list(argv), kwargs))
            print("\n".join(apt_lines), file=sys.stderr)
            return subprocess.CompletedProcess(argv, 100)
        with mock.patch.object(pins.subprocess, "run", apt_get), \
                mock.patch.object(pins.subprocess, "Popen", side_effect=AssertionError("unexpected process")):
            [(rc, out, err)] = cli_steps(["acquire"])
        self.assertEqual([argv[-1] for argv, _ in calls], ["update"])
        self.assertEqual([k for k in ("capture_output", "stdout", "stderr") if calls[0][1].get(k)], [])
        self.assertEqual(rc, 0)
        self.assertEqual([line for line in err if line in apt_lines], apt_lines)
        self.assertEqual(fallback_lines(out), [marker("apt-update")])

    def test_download_failure_output_stays_on_its_streams(self):  # T1163-6, row C2
        out_line = "Get:1 https://snapshot.ubuntu.com/ubuntu/20261203T060000Z noble/main amd64 alpha1 amd64 1.0-1"
        err_line = ("E: Failed to fetch https://snapshot.ubuntu.com/ubuntu/20261203T060000Z/pool/main/s/"
                    "synthetic/alpha1_1.0-1_amd64.deb  503  Service Unavailable")
        calls = []

        def apt_get(argv, **kwargs):  # the real apt-get writes to the inherited stdout and stderr
            calls.append((list(argv), kwargs))
            if "download" not in argv:
                return subprocess.CompletedProcess(argv, 0)
            print(out_line)
            print(err_line, file=sys.stderr)
            return subprocess.CompletedProcess(argv, 100)
        with mock.patch.object(pins.subprocess, "run", apt_get), \
                mock.patch.object(pins.subprocess, "Popen", side_effect=AssertionError("unexpected process")):
            [(rc, out, err)] = cli_steps(["acquire"], read_indexes=FakeApt().read_indexes)
        self.assertEqual([("download" if "download" in argv else argv[-1]) for argv, _ in calls],
                         ["update", "download"])
        self.assertEqual([k for k in ("capture_output", "stdout", "stderr") if calls[1][1].get(k)], [])
        self.assertEqual(rc, 0)
        self.assertEqual(([line for line in out if line == out_line], [line for line in err if line == out_line]),
                         ([out_line], []))
        self.assertEqual(([line for line in err if line == err_line], [line for line in out if line == err_line]),
                         ([err_line], []))
        self.assertEqual(fallback_lines(out), [marker("apt-download")])

    def test_mirror_refusal_exit_and_first_stderr_line(self):
        [(rc, out, err)] = cli_steps(["acquire"], apt=FakeApt(update_rc=100),
                                     http=FakeHttp(answers={0: (404, None, b"")}))
        self.assertEqual(rc, 1)
        self.assertEqual(err[0].split()[:2], ["ubuntu_pins:", "mirror-download"])
        self.assertEqual(len(cli_steps.http.requests), 1)
        self.assertEqual(cli_steps.system.installs(), [])

    def test_admit_receives_only_the_fresh_mirror_files(self):
        apt = FakeApt(download_rc=100, partial=True)
        admitted, real_admit = [], pins.admit

        def admit_spy(m, debs, *args, **kwargs):  # T1163-4: wraps the real admit
            debs = list(debs)
            admitted.append([(str(Path(d)), Path(d).read_bytes()) for d in debs])
            return real_admit(m, debs, *args, **kwargs)
        with mock.patch.object(pins, "admit", admit_spy):
            (rc_acquire, _, _), (rc_admit, _, _) = cli_steps(["acquire", "admit"], apt=apt)
        system = cli_steps.system
        self.assertEqual((rc_acquire, rc_admit), (0, 0))
        self.assertEqual(len(system.installs()), 1)
        self.assertEqual(len(admitted), 1)  # admit runs once over both steps
        paths = [path for path, _ in admitted[0]]
        self.assertEqual(len(set(paths)), 8)
        self.assertEqual(sorted((Path(path).name, data) for path, data in admitted[0]),
                         sorted((filename, deb_bytes(name)) for filename, name in POOL.items()))
        self.assertEqual(sorted(system.installs()[0][3:]), sorted(paths))  # raw argv, multiplicity kept
        self.assertEqual({path.name: data for path, data in system.installed_files.items()},
                         {filename: deb_bytes(name) for filename, name in POOL.items()})
        self.assertEqual(list(system.install_dirs.values()), [sorted(POOL)])  # no snapshot leftover


class FakeTls:
    """Below urllib (T1163-8): stands in for HTTPSConnection.request/getresponse; no socket.

    The real constructor still runs, so `_context` is the TLS context the connection uses.
    """
    log, routes = [], {}

    def request(conn, method, url, body=None, headers={}, **kwargs):
        conn.sent = (method, f"https://{conn.host}{'' if conn.port == 443 else f':{conn.port}'}{url}")
        FakeTls.log.append({
            "method": method, "url": conn.sent[1], "timeout": conn.timeout, "headers": dict(headers),
            "verified": (conn._context.verify_mode, conn._context.check_hostname) == (ssl.CERT_REQUIRED, True)})

    def getresponse(conn):
        status, location, body = FakeTls.routes.get(conn.sent[1], (404, None, b""))
        head = f"HTTP/1.1 {status} Synthetic\r\nContent-Length: {len(body)}\r\n"
        head += f"Location: {location}\r\n" if location else ""
        response = http.client.HTTPResponse(FakeSocket(head.encode() + b"\r\n" + body), method=conn.sent[0])
        response.begin()
        return response


class FakeSocket:
    def __init__(self, raw):
        self.raw = raw

    def makefile(self, mode):
        return BytesIO(self.raw)


class DefaultTransportTests(unittest.TestCase):
    """T1163-8, rows L1 and L2: the default fetch (no `fetch` seam), observed below urllib."""

    def fetch_all(self, routes):
        FakeTls.log, FakeTls.routes = [], routes
        no_proxy = {name: "" for name in ("https_proxy", "HTTPS_PROXY", "http_proxy", "HTTP_PROXY",
                                          "all_proxy", "ALL_PROXY")}
        with mock.patch.object(http.client.HTTPSConnection, "request", FakeTls.request), \
                mock.patch.object(http.client.HTTPSConnection, "getresponse", FakeTls.getresponse), \
                mock.patch.object(http.client.HTTPConnection, "connect", side_effect=AssertionError("socket")), \
                mock.patch.dict(os.environ, no_proxy):
            return mirror_with(None)

    def test_default_fetch_is_a_verified_get_without_following_redirects(self):
        routes = {url: (302, LOCATION[url.rsplit("/", 1)[-1]], b"") for url in release_urls()}
        routes.update({location: (200, None, deb_bytes(POOL[filename])) for filename, location in LOCATION.items()})
        names, _, _ = self.fetch_all(routes)
        urls = [entry["url"] for entry in FakeTls.log]
        self.assertEqual(sorted(urls[0::2]), release_urls())
        self.assertEqual(urls[1::2], first_hops(urls))  # each Location requested whole, query kept
        for entry in FakeTls.log:
            self.assertEqual((entry["method"], entry["timeout"], entry["verified"]), ("GET", 120, True))
            self.assertEqual([h for h in entry["headers"] if h.lower() in CREDENTIAL_HEADERS], [])
            self.assertEqual([v for v in entry["headers"].values() if TOKEN in v], [])
        self.assertEqual(sorted(names), sorted(POOL))

    def test_refused_redirect_target_receives_no_request(self):
        refused = "https://release-assets.githubusercontent.com.example/asset?sp=r&sv=synthetic"
        with self.assertRaises(pins.PinError) as caught:
            self.fetch_all({url: (302, refused, b"") for url in release_urls()})
        self.assertEqual(caught.exception.reason, "mirror-download")
        self.assertEqual(len(FakeTls.log), 1)
        self.assertIn(FakeTls.log[0]["url"], release_urls())


if __name__ == "__main__":
    unittest.main()
