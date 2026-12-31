"""Offline examples for the short PR check and scheduled full CI (#1558)."""

import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import textwrap
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import ci_full_run as ci

WORKFLOW = (ROOT / ".github/workflows/ci.yml").read_text(encoding="utf-8")


class ChangedPaths(unittest.TestCase):
    def classify(self, paths=(), *, renamed_from=None, event="pull_request", bad_base=False):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            output = root / "output"

            def git(*args):
                return subprocess.check_output(
                    ["git", "-c", "user.name=CI", "-c", "user.email=ci@example.invalid",
                     "-c", "commit.gpgSign=false", *args], cwd=root, text=True).strip()

            def add(path):
                target = root / path
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text("example\n")
                git("add", "--", path)

            git("init", "-q")
            if renamed_from:
                add(renamed_from)
            git("commit", "-qm", "base", "--allow-empty")
            if renamed_from:
                git("rm", "-q", renamed_from)
            for path in paths:
                add(path)
            git("commit", "-qm", "head", "--allow-empty")
            step = WORKFLOW.split("- name: Classify the changed paths\n", 1)[1]
            script = re.split(r"(?m)^(?=\S| {1,9}\S)", step.split("run: |\n", 1)[1])[0]
            result = subprocess.run(
                ["bash", "-c", textwrap.dedent(script)], cwd=root, capture_output=True, text=True,
                env=dict(os.environ, EVENT_NAME=event, BASE_SHA="unknown" if bad_base else "HEAD^",
                         HEAD_SHA="HEAD", RUNNER_TEMP=folder, GITHUB_OUTPUT=str(output)))
            if bad_base:
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse(output.exists() and output.read_text())
                return
            self.assertEqual(result.returncode, 0, result.stderr)
            values = dict(line.split("=", 1) for line in output.read_text().splitlines())
            lines = re.findall(r"(?m)^moved_tests_local_run=(.*)$", result.stdout)
            if lines == ["yes"]:
                self.assertRegex(result.stdout, r"::notice.*local")
            return values, lines

    def test_t1_api013(self):
        auth = "server/src/api_host_auth.cpp"
        for paths, old, all_cases, docs, assembled in [
            (["server/src/service.cpp"], None, "false", "false", "true"),
            *[([f"server/src/api_host_auth{suffix}"], None, "true", "false", "true")
              for suffix in (".cpp", ".hpp", "_peer.hpp", "_state.hpp")],
            (["tests/qt/api_013/case.cpp"], None, "true", "false", "false"),
            (["tests/qt/api_013_reg_host/case.cpp"], None, "false", "false", "false"),
            (["other.cpp"], auth, "true", "false", "true"),
            (["a", "b", auth, "x", "y", "z"], None, "true", "false", "true"),
            (["docs/example.md"], None, "false", "true", "false"),
        ]:
            with self.subTest(paths=paths):
                values, _ = self.classify(paths, renamed_from=old)
                self.assertEqual(values["docs_only"], docs)
                self.assertEqual(values["deployment_assembled"], assembled)
                self.assertEqual(values.get("api013_all"), all_cases)

    def test_t1b_caddy_and_local(self):
        for path, edge, local, old in [
            ("deploy/caddy/caddy.json", "true", "no", None),
            ("tests/deployment_007/test.py", "true", "no", None),
            ("server/src/storage.cpp", "false", "yes", None),
            ("server/src/api_host.cpp", "false", "no", None),
            ("server/src/program/main.cpp", "false", "no", None),
            ("core/timer.cpp", "false", "yes", None),
            ("desktop/view.qml", "false", "no", None),
            ("elsewhere/file.cpp", "false", "yes", "server/src/storage.cpp"),
            (".github/workflows/ci.yml", "true", "no", None),
        ]:
            with self.subTest(path=path):
                values, lines = self.classify([path], renamed_from=old)
                self.assertEqual((values.get("caddy_edge"), lines), (edge, [local]))

    def test_t2_fallback(self):
        self.classify(bad_base=True)
        for event, lines in [("pull_request", ["yes"]), ("schedule", []), ("workflow_dispatch", [])]:
            with self.subTest(event=event):
                values, actual = self.classify(event=event)
                self.assertEqual((values.get("api013_all"), values.get("caddy_edge"), actual),
                                 ("true", "true", lines))


class ApiCases(unittest.TestCase):
    def test_t3_starts(self):
        for number, start in [(0, 1), (1, 2), (49, 50), (50, 1), (51, 2), (5000, 1)]:
            for _ in range(2):
                self.assertEqual(ci.sample(number, 35700), (start, 714))

    def test_t4_coverage_and_empty(self):
        positions = []
        for number in range(50):
            start, count = ci.sample(number, 120)
            positions.extend(start + i * 50 for i in range(count))
        self.assertCountEqual(positions, range(1, 121))
        for registered in (0, 1, 49):
            with self.assertRaises(ValueError):
                ci.sample(49, registered)

    def test_t5_label_positions(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "CTestTestfile.cmake").write_text("".join(
                f"add_test(other{i} /bin/true)\nadd_test(case{i} /bin/true)\n"
                f"set_tests_properties(case{i} PROPERTIES LABELS target)\n"
                for i in range(1, 121)))
            for number, names in [(0, ["case1", "case51", "case101"]), (49, ["case50", "case100"])]:
                with self.subTest(number=number):
                    start, expected = ci.sample(number, 120)
                    report = root / f"{number}.xml"
                    subprocess.run(["ctest", "-L", "^target$", "-I", f"{start},,50",
                                    "--output-junit", str(report), "--no-tests=error"],
                                   cwd=root, check=True, stdout=subprocess.PIPE)
                    cases = ET.parse(report).findall("testcase")
                    self.assertCountEqual([case.get("name") for case in cases], names)
                    self.assertEqual(len(cases), expected)

    def test_t6_counts(self):
        with tempfile.TemporaryDirectory() as folder:
            report = Path(folder) / "results.xml"
            self.assertFalse(ci.count_matches(report, 2))
            passed = '<testcase status="run"/>'
            for rows, valid in [(passed * 2, True), (passed, False), ("", False),
                                (passed + '<testcase status="notrun"><skipped/></testcase>', False),
                                (passed + '<testcase status="disabled"/>', False)]:
                report.write_text(f"<testsuite>{rows}</testsuite>")
                self.assertEqual(ci.count_matches(report, 2), valid)


class ScheduledRun(unittest.TestCase):
    def test_t7_latest_full(self):
        green = dict(id=1, head_branch="main", head_sha="here", event="schedule",
                     status="completed", conclusion="success")
        red = dict(green, id=2, conclusion="failure")
        early = dict(green, id=3)
        for runs, expected in [
            ([green], True), ([red], False), ([dict(red, conclusion="cancelled")], False),
            ([red, green], False), ([early], False), ([early, green], True),
            ([dict(green, head_sha="other")], False), ([dict(green, head_branch="topic")], False),
            ([dict(green, event="pull_request")], False), ([dict(green, event="workflow_dispatch")], True),
            ([], False), ([{"id": 4}, green], False), (None, False),
        ]:
            def fetch(url):
                if runs is None:
                    raise subprocess.CalledProcessError(1, "request")
                if "/jobs" in url:
                    result = "skipped" if "/3/jobs" in url else "success"
                    return {"jobs": [dict(name="native", conclusion=result, status="completed")]}
                return {"workflow_runs": runs}

            with self.subTest(runs=runs):
                decision, reason = ci.already_green("owner/repo", "here", fetch)
                self.assertIs(decision, expected)
                self.assertTrue(reason)

    def test_t8_workflow(self):
        triggers = WORKFLOW.split("on:\n", 1)[1].split("permissions:", 1)[0]
        parts = re.split(r"(?m)^  ([a-z-]+):\n", WORKFLOW.split("\njobs:\n", 1)[1])
        jobs = dict(zip(parts[1::2], parts[2::2]))
        self.assertEqual(set(jobs), {"scaffold", "schema-validation", "changes", "web",
                                     "core", "windows-desktop", "qt", "deployment-assembled", "native"})
        self.assertNotIn("  push:", triggers)
        self.assertEqual(re.findall(r"""cron: ['"]([^'"]+)""", triggers),
                         ["47 4 * * *", "47 11,18,23 * * *"])
        self.assertEqual(triggers.count("'\n      timezone: 'Europe/Berlin'\n"), 2)
        self.assertIn("    timeout-minutes: 200\n", jobs["native"])
        self.assertIn("    timeout-minutes: 120\n", jobs["qt"])
        self.assertEqual([name for name, body in jobs.items()
                          for _ in re.findall(r"(?m)^    if: .*already_green.*$", body)],
                         ["web", "core", "windows-desktop", "qt", "deployment-assembled", "native"])
        self.assertIn("github.event.schedule == '47 11,18,23 * * *'", jobs["changes"])
        self.assertNotIn("47 4 * * *", jobs["changes"])

        def guarded(job, condition):
            steps = jobs[job].split("      - name: ")[1:]
            return [step.splitlines()[0] for step in steps if condition in step]

        self.assertEqual(guarded("qt", "if: github.event_name != 'pull_request'"), [
            "Run milestone replacement and interruption acceptance",
            "Run STORAGE-021 fixture acceptance",
            "Run catalog reader routing acceptance",
            "Run guarded successor catalog acceptance",
            "Check Twitch observer and default archive (#1549)",
            "Check StreamElements observer and default archive (#1525)",
            "Run owner review service acceptance (#1681)",
            "Run and verify the STORAGE-041 keyed recovery store acceptance",
            "Run and verify the STORAGE-003 live clock store and runtime acceptance",
            "Run STORAGE-025 guarded shared-reader acceptance",
            "Run rate sync publication catalog controls",
            "Run durable connector intake storage acceptance",
            "Run trusted connector history profile acceptance",
            "Run authoritative intake recovery acceptance",
            "Run connector intake owner acceptance",
            "Run all reviewed milestone interruption storage suites",
            "Run reviewed contribution review acceptance",
            "Verify every contribution review invocation and zero skips",
        ])
        self.assertEqual(guarded("native", "if: github.event_name != 'pull_request'"), [
            "Run overlay credential reads (#982)",
            "Run owner overlay links (#1649)",
            "Run owner setup status (#290)",
            "Run owner setup trial (#1527)",
            "Run owner provider status (#978)",
            "Run owner Twitch setup (#1573)",
            "Run owner contribution review (#1330)",
        ])
        self.assertEqual(guarded("native", "needs.changes.outputs.caddy_edge == 'false'"),
                         ["Run required-success DEPLOYMENT-007 bundled Caddy edge tests (#593)"])


class WindowsDesktop(unittest.TestCase):
    """The job runs only in full runs (#1846). Its text is structural evidence, not a run."""
    GUARD = ("${{ !cancelled() && github.ref == 'refs/heads/main' && "
             "(github.event_name == 'schedule' || github.event_name == 'workflow_dispatch') && "
             "!(needs.changes.result == 'success' && needs.changes.outputs.already_green == 'true') }}")

    def setUp(self):
        self.job = WORKFLOW.split("\n  windows-desktop:\n", 1)[1].split("\n  # Qt 6.12 suites", 1)[0]

    def test_t9_when_it_runs(self):
        # PRs, other branches and cancelled runs never start it, also when `changes` failed.
        self.assertEqual(re.findall(r"(?m)^ +if: (.*)$", self.job), [self.GUARD])
        self.assertEqual(re.findall(r"(?m)^    needs: (.*)$", self.job), ["changes"])
        self.assertEqual(re.findall(r"needs:.*windows-desktop|needs\.windows-desktop", WORKFLOW), [])
        # Only the three later schedules look up a green run; 04:47 and manual runs do not.
        self.assertIn("already_green: ${{ steps.previous.outputs.already_green || 'false' }}", WORKFLOW)
        self.assertIn("if: github.event_name == 'schedule' && github.event.schedule == '47 11,18,23 * * *'\n",
                      WORKFLOW)
        values, local = ChangedPaths().classify([".github/workflows/ci.yml"])
        self.assertEqual((values["caddy_edge"], values["deployment_assembled"], local), ("true", "true", ["no"]))

    def test_t10_red_windows(self):
        def fetch(url):
            if "/jobs" in url:
                windows = "failure" if "/2/jobs" in url else "success"
                return {"jobs": [dict(name=name, status="completed", conclusion=result)
                                 for name, result in [("native", "success"), ("windows-desktop", windows)]]}
            return {"workflow_runs": [dict(id=number, head_branch="main", head_sha="here", event="schedule",
                                           status="completed", conclusion=result)
                                      for number, result in [(2, "failure"), (1, "success")]]}
        self.assertIs(ci.already_green("owner/repo", "here", fetch)[0], False)

    def test_t11_job(self):
        for line in ["runs-on: windows-2022", "timeout-minutes: 45", "permissions: { contents: read }",
                     "QT_QPA_FONTDIR: C:/Windows/Fonts\n", "QT_FORCE_STDERR_LOGGING: 1\n",
                     "      - uses: actions/checkout@3d3c42e5aac5ba805825da76410c181273ba90b1 # v7.0.1\n"
                     "        with:\n          persist-credentials: false\n"]:
            self.assertIn(line, self.job)
        self.assertEqual(self.job.count("uses:"), 1)
        for word in ["secrets", "token", "cache@", "continue-on-error"]:
            self.assertNotIn(word, self.job)
        for step in self.job.split("run: |\n")[1:]:
            self.assertEqual(step.splitlines()[0].strip(), "$ErrorActionPreference = 'Stop'; "
                             "$PSNativeCommandUseErrorActionPreference = $true")
        order = ["curl-config >", "curl.exe", "ci.py archives $archives", "7z x", "cmake --preset",
                 "cmake --build", "subathon_desktop.exe", "--show-only", "ci.py discovered",
                 "--no-tests=error", "ci.py results"]
        self.assertEqual(sorted(order, key=self.job.index), order)
        presets = json.loads((ROOT / "CMakePresets.json").read_text(encoding="utf-8"))
        configure, build, test = [next(preset for preset in presets[kind + "Presets"]
                                       if preset["name"] == "desktop-client-release")
                                  for kind in ("configure", "build", "test")]
        self.assertEqual(configure["cacheVariables"], {
            "CMAKE_BUILD_TYPE": "Release", "FETCHCONTENT_FULLY_DISCONNECTED": "ON",
            "SUBATHON_BUILD_ACCEPTANCE_TESTS": "ON", "SUBATHON_ACCEPTANCE_SUITES": "desktop-client"})
        self.assertEqual((build["targets"][0], len(set(build["targets"]))), ("subathon_desktop", 17))
        self.assertEqual((test["filter"], test["execution"]),
                         ({"include": {"label": "^desktop$"}}, {"noTestsAction": "error"}))

    def test_z5_zip_runs_last(self):
        # The step of #2055 opens Visual Studio as the build does, starts the check and ends the job.
        _, _, last = self.job.partition("ci.py results build/desktop/windows.xml\n")
        self.assertEqual(last, r"""      - name: Build and start the private Windows ZIP
        run: |
          $ErrorActionPreference = 'Stop'; $PSNativeCommandUseErrorActionPreference = $true
          & "$env:ProgramFiles\Microsoft Visual Studio\2022\Enterprise\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
          & ./deploy/windows/check-start.ps1""")
