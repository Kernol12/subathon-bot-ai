# SPDX-License-Identifier: GPL-3.0-or-later
"""DEPLOYMENT-001 H1–H4. Check the Host build and shipped runtime drop-in."""
import os
from pathlib import Path
import re
import sys
import tempfile
import unittest

from test_layout import DEPLOY, NATIVE, Site


def release(case):
    output = os.environ.get("SUBATHON_HOST_OUTPUT")
    case.assertTrue(output, "SUBATHON_HOST_OUTPUT must name the Host build's server directory")
    folder = Path(output)
    case.assertTrue(folder.is_dir(), "missing Host output directory")
    files = {p.name for p in folder.iterdir() if p.is_file()}
    case.assertIn("subathon-server", files)
    case.assertIn("deployment.release", files)
    return (folder / "deployment.release").read_bytes().decode("ascii")


def filled(template, installation, authority):
    return (template.replace("installation_ref=<required>", "installation_ref=" + installation.encode().hex())
            .replace("authority=<required>", "authority=" + authority)
            .replace("isolation=<required>", "isolation=10001"))


class Handoff(unittest.TestCase):
    def test_H1(self):
        template = release(self)
        expected = {
            "version": "1", "installation_ref": "<required>", "installation": "1",
            "authority": "<required>", "upstream": "127.0.0.1:18080", "peer": "127.0.0.1",
            "foundation": "2001", "native_abi": "3001", "native_artifact": "4001",
            "artifact_sha256": None, "profile": "5001", "profile_sha256": None,
            "edge_artifact": "6001", "edge_config": "7001", "forwarding_grammar": "8001",
            "logging": "9001", "isolation": "<required>", "normalization": "11001",
            "configuration": "site-1",
        }
        lines = template.split("\n")
        self.assertEqual(len(lines), 20)
        self.assertTrue(lines[-1] == "", "missing final LF")
        for line, (key, value) in zip(lines[:-1], expected.items(), strict=True):
            if value is None:
                self.assertTrue(re.fullmatch(key + "=[0-9a-f]{64}", line) is not None, key)
            else:
                self.assertTrue(line == key + "=" + value, key)

        with tempfile.TemporaryDirectory() as root:
            self.assertIs(Site(Path(root), record=template).check("server"), False)
        for installation, authority in (("north", "north.example"), ("south", "south.example")):
            record = filled(template, installation, authority)
            changes = [after for before, after in zip(lines, record.split("\n"), strict=True)
                       if before != after]
            self.assertTrue(changes == ["installation_ref=" + installation.encode().hex(),
                                        "authority=" + authority, "isolation=10001"],
                            "only the three site fields should change")
            with tempfile.TemporaryDirectory() as root:
                self.assertIs(Site(Path(root), record=record).check("server"), True)

    def test_H2(self):
        lines = release(self).split("\n")
        for field in ("artifact_sha256", "profile_sha256"):
            value = os.environ.get(field.upper())
            self.assertTrue(value, "missing " + field.upper())
            self.assertTrue([line for line in lines if line.startswith(field + "=")]
                            == [field + "=" + value], field)
        self.assertTrue(os.environ["ARTIFACT_SHA256"] != os.environ["PROFILE_SHA256"],
                        "artifact_sha256 and profile_sha256 must be distinct")

    def test_H3(self):
        lines = release(self).split("\n")
        sys.path.insert(0, str(DEPLOY / "caddy"))
        from edge_admission import CADDY_SHA256, TEMPLATE_SHA256

        # Renew the corresponding number whenever a new pin is admitted.
        for entry, actual, pin in (
            ("edge_artifact=6001", CADDY_SHA256,
             "4ef1f68c70219536b2711fd16547a79841a2dec2d6b4e56b1e3e5e9da76028e6"),
            ("edge_config=7001", TEMPLATE_SHA256,
             "e0f06e6e1d0a49bb9bc1564d576063ebf91a7f91c7a1a5f0c82ac19a3188fcad"),
        ):
            self.assertTrue(actual == pin, entry)
            self.assertTrue(entry in lines, entry)

    def test_H4(self):
        self.assertIn("runtime.conf", {p.name for p in NATIVE.iterdir() if p.is_file()})
        self.assertEqual((NATIVE / "runtime.conf").read_bytes(),
                         b"[Service]\nEnvironment=LD_LIBRARY_PATH=/opt/subathon/lib:/opt/subathon/qt "
                         b"QT_PLUGIN_PATH=/opt/subathon/plugins\n")
