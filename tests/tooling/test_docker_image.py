"""Offline examples for deploy/docker/stage.py (#1498). All files are synthetic."""

import os
from pathlib import Path, PurePosixPath
import re
import stat
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "deploy/docker"))
import stage

# The whole image by folder, written from the brief and not from the script.
# tests/deployment_001/check_docker_image.py compares the real image with it.
TABLE = {
    "lib64": "ld-linux-x86-64.so.2",
    "opt/subathon/bin": "subathon-server",
    "opt/subathon/lib": """libdrogon.so.1 libtrantor.so.1 libc.so.6 libm.so.6 libdl.so.2 libpthread.so.0 librt.so.1
        libresolv.so.2 libgcc_s.so.1 libstdc++.so.6 libjsoncpp.so.25 libssl.so.3 libcrypto.so.3 libuuid.so.1 libz.so.1
        libglib-2.0.so.0 libgthread-2.0.so.0 libpcre2-8.so.0 libzstd.so.1
        libbrotlidec.so.1 libbrotlienc.so.1 libbrotlicommon.so.1
        libgssapi_krb5.so.2 libkrb5.so.3 libk5crypto.so.3 libcom_err.so.2 libkrb5support.so.0 libkeyutils.so.1""",
    "opt/subathon/qt": """libQt6Core.so.6 libQt6Sql.so.6 libQt6Network.so.6 libQt6WebSockets.so.6
        libicudata.so.73 libicui18n.so.73 libicuuc.so.73""",
    "opt/subathon/plugins/sqldrivers": "libqsqlite.so",
    "opt/subathon/plugins/tls": "libqopensslbackend.so",
    "opt/subathon/notices": """LICENSE.md COPYING THIRD_PARTY_NOTICES.md OFL.txt libc6.copyright libgcc-s1.copyright
        libstdc++6.copyright libjsoncpp25.copyright libssl3t64.copyright libuuid1.copyright zlib1g.copyright
        libglib2.0-0t64.copyright libpcre2-8-0.copyright libzstd1.copyright libbrotli1.copyright
        libgssapi-krb5-2.copyright libkrb5-3.copyright libk5crypto3.copyright libcom-err2.copyright
        libkrb5support0.copyright libkeyutils1.copyright""",
}
EXPECTED = tuple(sorted(f"{folder}/{name}" for folder, names in TABLE.items() for name in names.split()))
FOLDERS = {str(folder) for name in EXPECTED for folder in PurePosixPath(name).parents}
MODES = {name: 0o755 if name.startswith(("lib64/", "opt/subathon/bin/")) else 0o644 for name in EXPECTED}


def publishes(text):
    return re.search(r"(?i)\b(push|upload)|type=registry", text) is not None


class DockerImage(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.addCleanup(os.umask, os.umask(0o077))
        self.root = Path(folder.name)
        self.output = self.root / "output"

    def source(self, name):
        """A complete flat source with a marker of its own in every file."""
        folder = self.root / name
        folder.mkdir()
        for path in EXPECTED:
            (folder / PurePosixPath(path).name).write_text(f"inert {path}")
        return folder

    def refuses(self, reason, source):
        with self.assertRaisesRegex(ValueError, rf"\A{reason}\Z"):
            stage.stage(source, self.output)

    def test_p1_complete_source(self):
        self.assertEqual(stage.stage(self.source("flat"), self.output), EXPECTED)
        self.assertEqual(len(EXPECTED), 60)
        found = {str(path.relative_to(self.output)): path for path in [self.output, *self.output.rglob("*")]}
        self.assertEqual({name: path.lstat().st_mode for name, path in found.items()},
                         {**dict.fromkeys(FOLDERS, stat.S_IFDIR | 0o755),
                          **{name: stat.S_IFREG | mode for name, mode in MODES.items()}})
        self.assertEqual({name: found[name].read_text() for name in EXPECTED},
                         {name: f"inert {name}" for name in EXPECTED})

    def test_p2_extra_input(self):
        for name in ["server.json", "backup-recovery.key", "store.sqlite", "server.log"]:
            with self.subTest(name):
                source = self.source(name)
                (source / name).write_text("inert extra")
                self.refuses("unexpected input", source)
                self.assertFalse(os.path.lexists(self.output))

    def test_p3_linked_input(self):
        for name, link in [("symlink", os.symlink), ("hard link", os.link)]:
            with self.subTest(name):
                source, marker = self.source(name), self.root / f"{name} marker"
                marker.write_text("inert outside")
                (source / "libz.so.1").unlink()
                link(marker, source / "libz.so.1")
                self.refuses("linked input", source)
                self.assertEqual(marker.read_text(), "inert outside")
                self.assertFalse(os.path.lexists(self.output))
        with self.subTest("source folder"):
            (self.root / "linked").symlink_to(self.source("flat"))
            self.refuses("linked input", f"{self.root}/linked/")
            self.assertFalse(os.path.lexists(self.output))

    def test_p4_missing_input(self):
        source = self.source("flat")
        (source / "libqsqlite.so").unlink()
        self.refuses("missing input", source)
        self.assertFalse(os.path.lexists(self.output))

    def test_p5_existing_output(self):
        source = self.source("flat")
        self.output.mkdir()
        for name, content in [("empty", {}), ("marker", {"marker": "inert kept"})]:
            with self.subTest(name):
                for file, text in content.items():
                    (self.output / file).write_text(text)
                self.refuses("output exists", source)
                self.assertEqual({path.name: path.read_text() for path in self.output.iterdir()}, content)

    def test_p6_nothing_is_published(self):
        workflow = (REPO / ".github/workflows/ci.yml").read_text(encoding="utf-8")
        job = re.search(r"(?ms)^  deployment-assembled:\n.*?(?=^  [\w-]+:|\Z)", workflow)
        self.assertIsNotNone(job)
        self.assertFalse(publishes(job[0]))
        for line in ["docker push example", "docker image push example", "docker buildx build --push .",
                     "- uses: docker/build-push-action@v6", "- uses: actions/upload-artifact@v7",
                     "docker buildx build --output=type=registry .", "docker buildx build -o type=registry ."]:
            with self.subTest(line):
                self.assertTrue(publishes(line), line)
