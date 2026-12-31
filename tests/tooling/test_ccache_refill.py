"""Offline examples for ccache-refill.yml (#2079). Its steps must stay copies of ci.yml."""

from itertools import zip_longest
from pathlib import Path
import re
import unittest

WORKFLOWS = Path(__file__).resolve().parents[2] / ".github/workflows"
HEADER = """\
name: Refill ccache
on:
  push:
    branches: [main]
    paths: ['**', '!**.md', '!docs/**.rst', '!docs/**.adoc', '!docs/**.txt',
            '!docs/**.png', '!docs/**.jpg', '!docs/**.jpeg', '!docs/**.gif', '!docs/**.svg',
            '!docs/**.webp', '!docs/**.pdf', 'tools/**', '.github/**', '**/CMakeLists.txt']
permissions: { contents: read }
concurrency:
  group: ccache-refill-main
  cancel-in-progress: false
"""
# The copied steps by the start of their text. Their order is that of ci.yml.
SHARED = ("uses: actions/checkout@", "name: Prepare authenticated Ubuntu", "name: Install archive, Qt runtime",
          "name: Verify the compiler's selected Boost", "name: Prepare the exact authenticated libsodium",
          "name: Build and install the selected static SDK", "name: Fetch the pinned ccache",
          "name: Restore the compiled files", "name: Set the ccache", "name: Print the ccache",
          "name: Save the compiled files")
QT = ("name: Fetch and verify the selected official Qt", "name: Configure reviewed SQL suites",
      "name: Build reviewed SQL suites", "name: Build the server program")
NATIVE = ("name: Acquire the exact Ubuntu SDK", "name: Verify exact Ubuntu SDK inputs",
          "name: Prepare and seal the bounded HTTP", "name: Fetch and verify the pinned Caddy",
          "name: Fetch and verify the selected official Qt", "name: Configure and compile the Host")
# Lines of ci.yml and what the refill has in their place.
OWN = {'  echo "::warning::The pinned ccache is not available. This job compiles without it."\n':
       '  echo "::error::Pinned ccache unavailable."\n            exit 1\n',
       "name: Restore the compiled files of the newest full run\n": "name: Restore the newest compiled files\n",
       "if: github.event_name == 'pull_request' && steps": "if: steps",
       "name: Save the compiled files of a full run on main\n": "name: Save the compiled files on main\n"}


def read(name):
    """The header and the jobs of a workflow, without the comments above and between the jobs."""
    text = re.sub(r"(?m)^ {0,2}#.*\n", "", (WORKFLOWS / name).read_text(encoding="utf-8"))
    header, _, jobs = text.partition("jobs:\n")
    start, *parts = re.split(r"(?m)^  (\S+):\n", jobs)
    return header + start, dict(zip(parts[::2], parts[1::2]))


def difference(job, actual, expected):
    lines = enumerate(zip_longest(actual.splitlines(), expected.splitlines()), 1)
    return next((f"refill-{job} line {number}: expected {right!r}, actual {left!r}"
                 for number, (left, right) in lines if left != right), None)


class CcacheRefill(unittest.TestCase):
    def refill(self):
        path = WORKFLOWS / "ccache-refill.yml"
        self.assertTrue(path.is_file(), f"{path.name} is missing")
        return read(path.name)

    def check_job(self, source, gate, names, settings, changes):
        job = self.refill()[1].get(f"refill-{source}", "")
        head, *steps = re.split(r"(?m)^      - ", read("ci.yml")[1][source])
        head = re.sub(r"(?m)^    (needs|if|#).*\n|^    env:\n      #.*\n      CTEST_PARALLEL_LEVEL: 4\n", "", head)
        copied = [step for step in steps if step.startswith(names)]
        self.assertEqual(len(copied), len(names), f"ci.yml {source}: a copied step is missing or there twice")
        for number, step in enumerate(copied):
            if step.startswith(("name: Fetch the pinned ccache", "name: Restore", "name: Save")):
                copied[number] = re.sub(r"(?m)^        #.*\n", "", step)
        expected = "      - ".join([gate + head, *copied])
        for old, new in OWN.items():
            self.assertEqual(expected.count(old), 1, f"ci.yml {source}: {old}")
            expected = expected.replace(old, new)
        self.assertIsNone(difference(source, job, expected))
        found = re.findall(r"(?m)^ +((?:runs-on|timeout-minutes|CCACHE_(?!DIR)\w+|path|key|restore-keys): .*)$", job)
        self.assertEqual(set(found), {
            "runs-on: ubuntu-24.04", "CCACHE_COMPILERCHECK: content", "CCACHE_NODIRECT: 1",
            "path: ${{ runner.temp }}/ccache", f"restore-keys: ccache-{source}-",
            f"key: ccache-{source}-${{{{ github.run_id }}}}-${{{{ github.run_attempt }}}}", *settings})
        for old, new in changes:
            with self.subTest(new=new):
                changed = job.replace(old, new, 1) if old else job + new
                self.assertIn(f"actual {new.splitlines()[0]!r}", difference(source, changed, expected))

    def test_r1_start(self):
        header, jobs = self.refill()
        self.assertEqual(header, HEADER)
        self.assertEqual(list(jobs), ["refill-qt", "refill-native"])
        for old, new in [("'!docs/**.txt'", "'!docs/**'"), ("in-progress: false", "in-progress: true"),
                         ("contents: read", "contents: write")]:
            with self.subTest(new=new):
                self.assertNotEqual(header.replace(old, new), HEADER)

    def test_r2_qt(self):
        option = "          -DSUBATHON_BUILD_STORAGE_025_STAGE1="
        self.check_job("qt", "", SHARED + QT, ["timeout-minutes: 120", "CCACHE_MAXSIZE: 2.5G"], [
            (f"{option}ON", f"{option}OFF"), ("", "      - run: ctest --preset sqlite-reference-capture-debug\n")])

    def test_r3_native(self):
        gate = "    needs: refill-qt\n    if: ${{ !cancelled() }}\n"
        guard = "        if: github.ref == 'refs/heads/main' && github.event_name != 'pull_request' && "
        self.check_job("native", gate, SHARED + NATIVE, ["timeout-minutes: 200", "CCACHE_MAXSIZE: 2G"], [
            (f"{guard}steps.ccache.outputs.path != ''", "        if: always()"),
            ("", "      - uses: actions/upload-artifact@v7\n")])
