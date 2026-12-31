"""Offline examples for windows-handoff.yml and deploy/windows/handoff.py (#2055). All files are synthetic."""

import hashlib
import io
from itertools import zip_longest
from pathlib import Path
import re
import secrets
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
WORKFLOWS, SCRIPT = REPO / ".github/workflows", REPO / "deploy/windows/handoff.py"
# The own lines of the workflow, before and after the copied job.
HEAD = """\
name: Windows ZIP handoff (not CI)
on:
  workflow_dispatch:
permissions: { contents: read }
jobs:
  windows-zip-handoff:
    if: github.repository == 'Kernol12/subathon-bot-ai' && github.ref == 'refs/heads/main'
"""
STEPS = r"""      - name: Put the ZIP and the sources of its Qt files into one folder
        run: |
          $ErrorActionPreference = 'Stop'; $PSNativeCommandUseErrorActionPreference = $true
          python deploy/windows/handoff.py "$env:RUNNER_TEMP\windows-zip" $env:GITHUB_SHA "$env:RUNNER_TEMP\handoff" $env:GITHUB_STEP_SUMMARY
          "HANDOFF_NAME=Subathon-windows-$($env:GITHUB_SHA.Substring(0, 12))" >> $env:GITHUB_ENV
      - uses: actions/upload-artifact@cf430e030ddbb5b0abf93d22962f4752f3646cd9 # v7.0.2
        with:
          name: ${{ env.HANDOFF_NAME }}
          path: ${{ runner.temp }}/handoff
          if-no-files-found: error
          compression-level: 0
          retention-days: 1
"""
SOURCES = [("https://download.qt.io/archive/qt/6.12/6.12.0/submodules/qtbase-everywhere-src-6.12.0.tar.xz", 51220268, "a951bd163c7b80fc6b8c88d7668fb56abf91c152373e13c10666763238131307"),
           ("https://download.qt.io/archive/qt/6.12/6.12.0/submodules/qtdeclarative-everywhere-src-6.12.0.tar.xz", 39221652, "311f3a2603e1973bb59baef9dfa740a376de713157d4782ee043681e889c9260")]


class Download(io.BytesIO):
    """Allows only reads with a limit, and none after more than the 11 bytes of the longest record."""
    def read(self, size):
        assert 0 < size <= 1 << 24 and self.tell() <= 11, "read too much"
        return super().read(size)


class WindowsHandoff(unittest.TestCase):
    def test_h1_workflow(self):
        path = WORKFLOWS / "windows-handoff.yml"
        self.assertTrue(path.is_file(), f"{path.name} is missing")
        job = (WORKFLOWS / "ci.yml").read_text(encoding="utf-8").split("\n  windows-desktop:\n", 1)[1]
        copied = re.sub(r"(?m)^    (needs|if): .*\n", "", re.split(r"(?m)^ {0,2}(?=\S)", job)[0])
        expected = f"{HEAD}{copied}{STEPS}".splitlines()

        def difference(text):
            """The first different line and the expected one; comments outside the job do not count."""
            lines = [line for line in text.splitlines() if not re.match(" {0,2}#", line)]
            return next((pair for pair in zip_longest(lines, expected) if pair[0] != pair[1]), None)

        text = path.read_text(encoding="utf-8")
        self.assertIsNone(difference(text))
        *_, last = own = STEPS.splitlines(keepends=True)
        upload = next(line for line in own if "uses:" in line)
        for old, new in [("    timeout-minutes: 45\n", "    timeout-minutes: 46\n"),
                         ("  workflow_dispatch:\n", "  workflow_dispatch:\n  push:\n"),
                         ("permissions: { contents: read }\n", "permissions: { contents: write }\n"),
                         (upload, f"{upload}        if: always()\n"),
                         (last, f"{last}      - run: exit 0\n")]:
            with self.subTest(new=new):
                self.assertEqual(difference(text.replace(old, new, 1))[0], new.splitlines()[-1])

    def test_h2_three_files(self):
        self.assertTrue(SCRIPT.is_file(), f"{SCRIPT.name} is missing")
        sys.path.insert(0, str(SCRIPT.parent))
        import handoff
        self.assertEqual(list(handoff.SOURCES), SOURCES)
        commit = secrets.token_hex(20)
        name, other = (f"Subathon-0.1.0-windows-x86_64-{start}.zip" for start in (commit[:12], "0" * 12))
        files = {"base.tar.xz": b"base", "declarative.tar.xz": b"declarative"}
        sums = {file: hashlib.sha256(content).hexdigest() for file, content in {name: b"ZIP", **files}.items()}
        records = [(f"https://example.invalid/{file}", len(content), sums[file]) for file, content in files.items()]

        def run(zips=(name,), target="new", **changed):
            """The way of the workflow step, with small records and downloads from memory."""
            with tempfile.TemporaryDirectory() as folder:
                root = Path(folder)
                for entry in ("zips", "old"):
                    (root / entry).mkdir()
                for file in zips:
                    (root / "zips" / file).write_bytes(b"ZIP")
                try:
                    handoff.main([str(root / "zips"), commit, str(root / target), str(root / "summary.md")],
                                 records, lambda url, timeout: Download({**files, **changed}[url.split("/")[-1]]))
                except SystemExit as error:
                    return str(error), (root / "summary.md").exists()
                return ({path.name: path.read_bytes() for path in (root / "new").iterdir()},
                        (root / "summary.md").read_text(encoding="utf-8"))

        ready, summary = run()
        self.assertEqual(ready, {name: b"ZIP", **files})
        for part in [*(f"| `{file}` | `{value}` |\n" for file, value in sums.items()),
                     f"https://github.com/Kernol12/subathon-bot-ai/tree/{commit}\n",
                     "Both archives are the sources of the Qt files in the ZIP.\n"]:
            self.assertIn(part, summary)
        for reason, wrong in [("base.tar.xz", {"base.tar.xz": b"bas"}), ("base.tar.xz", {"base.tar.xz": b"bAse"}),
                              ("declarative.tar.xz", {"declarative.tar.xz": b"declarative" + bytes(1 << 25)}),
                              (other, {"zips": [other]}), (other, {"zips": [name, other]}),
                              ("old", {"target": "old"})]:
            with self.subTest(reason=reason):
                message, summarised = run(**wrong)
                self.assertRegex(str(message), f"^windows-handoff: .*{re.escape(reason)}")
                self.assertFalse(summarised)
