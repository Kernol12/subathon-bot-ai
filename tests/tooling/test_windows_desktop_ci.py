"""Offline examples for tools/windows_desktop_ci.py (#1846). All files are synthetic."""

import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().parents[2] / "tools/windows_desktop_ci.py"
sys.path.insert(0, str(SCRIPT.parent))
import windows_desktop_ci as ci

# Counted by hand in tests/qt/CMakeLists.txt: 16 client, 2 milestone and 6 single entries.
NAMES = [f"desktop-client.{suite}.suite" for suite in (
    "models login overlay_links elements twitch_setup transport owner-setup "
    "quick quick-pages quick-rules quick-main quick-timer quick-connections quick-elements quick-password "
    "quick-debt").split()]
NAMES += ["desktop-milestone.models.suite", "desktop-milestone.r1179-3.suite"]
NAMES += [f"desktop-{kind}.models.suite" for kind in
          "timer contribution modifier rule integration rate".split()]
TOTALS = "Totals: 5 passed, 0 failed, 0 skipped, 0 blacklisted, 3ms"
WRONG_NAMES = [("missing", NAMES[:-1]), ("repeated", NAMES + NAMES[-1:]), ("empty", []),
               ("substituted", NAMES[:-1] + ["desktop-other.models.suite"])]


class WindowsDesktop(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)

    def run_script(self, command, path, message=None):
        """Call the script as the job does; `message` is the expected refusal."""
        result = subprocess.run([sys.executable, "-B", SCRIPT, command, path], capture_output=True, text=True)
        self.assertEqual(result.returncode, 1 if message else 0, result.stderr)
        self.assertIn(message or "", result.stderr)

    def test_archives(self):
        first = self.root / "qtbase.7z"
        first.write_bytes(b"synthetic")
        self.run_script("archives", self.root, "9 bytes, expected 40184745")
        with first.open("wb") as archive:
            archive.truncate(40184745)
        self.run_script("archives", self.root, "qtbase.7z: SHA-256")
        # Synthetic pins reach the later archives; the real ones stay as they are.
        pins = [(name, 9, hashlib.sha256(b"synthetic").hexdigest()) for name in ("one", "two")]
        for content, refusal in [(b"synthetic", None), (b"short", "5 bytes"), (b"synthetiC", "SHA-256")]:
            with self.subTest(content=content):
                (self.root / "one.7z").write_bytes(b"synthetic")
                (self.root / "two.7z").write_bytes(content)
                if refusal:
                    with self.assertRaisesRegex(ValueError, f"two.7z: .*{refusal}"):
                        ci.check_archives(self.root, pins)
                else:
                    ci.check_archives(self.root, pins)

    def test_discovered(self):
        path = self.root / "tests.json"

        def check(names, message=None, properties=()):
            path.write_text(json.dumps({"tests": [{"name": name, "properties": list(properties)}
                                                  for name in names]}))
            self.run_script("discovered", path, message)

        check(NAMES)
        check(NAMES, "disabled tests", [{"name": "DISABLED", "value": True}])
        for case, names in WRONG_NAMES:
            with self.subTest(case=case):
                check(names, "missing tests")

    def test_results(self):
        path = self.root / "windows.xml"

        def check(names, message=None, status="run", child="", output=TOTALS):
            good = f'status="run"><system-out>PASS\n{TOTALS}\n</system-out>'
            last = f'status="{status}">{child}<system-out>PASS\n{output}\n</system-out>'
            path.write_text("<testsuite>" + "".join(
                f'<testcase name="{name}" {last if name == NAMES[-1] else good}</testcase>'
                for name in names) + "</testsuite>")
            self.run_script("results", path, message)

        check(NAMES)
        for case, names in WRONG_NAMES:
            with self.subTest(case=case):
                check(names, "missing tests")
        for change in [dict(status="fail", child="<failure/>"), dict(child="<failure/>"),
                       dict(child="<error/>"), dict(child="<skipped/>"), dict(status="notrun"),
                       dict(status="disabled"), dict(output="cut off"),
                       dict(output=TOTALS.replace("0 skipped", "1 skipped")),
                       dict(output=TOTALS.replace("0 failed", "1 failed")),
                       dict(output=TOTALS.replace("5 passed", "0 passed"))]:
            with self.subTest(change=change):
                check(NAMES, f"{NAMES[-1]}: ", **change)


if __name__ == "__main__":
    unittest.main()
