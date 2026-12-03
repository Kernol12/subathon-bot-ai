# SPDX-License-Identifier: GPL-3.0-or-later
"""native-cutoff consumer selection, gate wiring and passive inventory (#1023, "cutoff gate yes").

Synthetic inputs only: no compiler, loader, SDK or real consumer runs here. The consumer
gates native_websocket_cutoff_probe and the native-websocket-cutoff.suite in both SDK lanes,
with its own receipts, and must refuse a suite that is not ordinary required-success or an
identity that does not match the passive closure. A missing consumer fails on assertions.
"""
from contextlib import ExitStack, redirect_stderr, redirect_stdout
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import MagicMock, patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import native_websocket_ci as recipe

SUITE = "native-websocket-cutoff.suite"
LABELS = ["native-websocket-cutoff", "acceptance", "server", "loopback"]
PROBES = {"native": "tests/native_websocket_profile/native_websocket_probe",
          "native-cutoff": "tests/native_websocket_profile/native_websocket_cutoff_probe",
          "foundation": "tests/bounded_http_foundation/bounded_http_probe"}


def discovery(*tests):
    return json.dumps({"tests": list(tests)})


def suite(name=SUITE, labels=LABELS, timeout=900, **extra):
    properties = [{"name": "LABELS", "value": labels}, {"name": "TIMEOUT", "value": timeout}]
    properties += [{"name": key, "value": value} for key, value in extra.items()]
    return {"name": name, "properties": properties}


def restored_globals():
    """main() assigns module globals; restore them so other tooling tests are unaffected."""
    stack = ExitStack()
    for name in ("SUCCESSOR", "PROFILE", "PROVENANCE", "BINARY_DIR", "SOURCE_SEED",
                 "SYSTEM_LIB_DIRS", "LOCAL_DEVELOPMENT", "CONSUMER"):
        stack.enter_context(patch.object(recipe, name, getattr(recipe, name)))
    return stack


class NativeCutoffConsumerTests(unittest.TestCase):
    def api(self, name):
        function = getattr(recipe, name, None)
        self.assertTrue(callable(function), f"native-cutoff consumer missing: {name}")
        return function

    def main(self):
        with redirect_stderr(io.StringIO()):
            try:
                recipe.main()
            except SystemExit:
                self.fail("native-cutoff is not a --consumer choice")

    def test_gate_accepts_native_cutoff_in_both_lanes(self):
        for profile in ("native", "bounded-http-foundation"):
            with self.subTest(profile=profile), restored_globals(), \
                 tempfile.TemporaryDirectory() as temp, patch.dict(os.environ, {"RUNNER_TEMP": temp}), \
                 patch.object(sys, "argv", ["recipe", "gate", "--root", str(Path(temp) / "root"),
                                            "--profile", profile, "--consumer", "native-cutoff"]), \
                 patch.object(recipe, "gate") as gate, patch.object(recipe, "prepare") as prepare:
                self.main()
                gate.assert_called_once()
                prepare.assert_not_called()
                self.assertEqual(recipe.CONSUMER, "native-cutoff")

    def test_parent_prepare_stays_refused_for_native_cutoff(self):
        with restored_globals(), tempfile.TemporaryDirectory() as temp, \
             patch.dict(os.environ, {"RUNNER_TEMP": temp}), \
             patch.object(sys, "argv", ["recipe", "prepare", "--root", str(Path(temp) / "root"),
                                        "--profile", "native", "--consumer", "native-cutoff"]), \
             patch.object(recipe, "prepare") as prepare:
            with redirect_stderr(io.StringIO()):
                try:
                    recipe.main()
                except SystemExit:
                    self.fail("native-cutoff is not a --consumer choice")
                except ValueError as error:
                    self.assertIn("Parent preparation stays Ubuntu-only", str(error))
                else:
                    self.fail("parent prepare with native-cutoff was not refused")
            prepare.assert_not_called()

    def test_receipts_and_probe_are_per_consumer(self):
        consumer_receipts = self.api("consumer_receipts")
        consumer_probe = self.api("consumer_probe")
        root = Path("/synthetic/root")
        cases = (  # (successor, consumer) -> receipts; the existing native paths are unchanged.
            (False, "native", root / "receipts"),
            (True, "native", root / "receipts/native"),
            (False, "native-cutoff", root / "receipts/native-cutoff"),
            (True, "native-cutoff", root / "receipts/native-cutoff"),
        )
        for successor, consumer, receipts in cases:
            with self.subTest(successor=successor, consumer=consumer), \
                 patch.object(recipe, "SUCCESSOR", successor), patch.object(recipe, "CONSUMER", consumer):
                self.assertEqual(consumer_receipts(root), receipts)
        for consumer, probe in PROBES.items():
            with self.subTest(consumer=consumer), patch.object(recipe, "CONSUMER", consumer):
                self.assertEqual(consumer_probe(), probe)

    def run_inventory(self, *tests):
        cutoff_inventory = self.api("cutoff_inventory")
        build = Path("/synthetic/build")
        with patch.object(recipe, "binary_directory", return_value=build), \
             patch.object(recipe, "run", return_value=discovery(*tests)) as run:
            result = cutoff_inventory({}, Path("/synthetic/ctest"))
        arguments = [str(a) for a in run.call_args.args]
        self.assertEqual(arguments[0], "/synthetic/ctest")
        self.assertIn("--show-only=json-v1", arguments)
        self.assertIn(str(build), arguments)
        return result

    def test_inventory_accepts_one_ordinary_cutoff_suite(self):
        result = self.run_inventory(suite(), suite(name="native-websocket-profile.suite",
                                                   labels=["native-websocket-profile"], timeout=3300))
        self.assertEqual(result["ctest"]["name"], SUITE)
        self.assertEqual(len(result["methods"]), 25)  # E1–E19, C1073-4, C5-try_send, R1023-I1, V1023-I1/I2/I4
        self.assertTrue(all(m.startswith("Cutoff.test_") for m in result["methods"]))

    def test_inventory_refuses_a_suite_that_is_not_required_success(self):
        refused = {
            "intentional_red": suite(labels=LABELS + ["intentional-red"]),
            "missing_label": suite(labels=LABELS[:-1]),
            "timeout": suite(timeout=901),
            "will_fail": suite(WILL_FAIL=True),
            "disabled": suite(DISABLED=True),
            "skip_rewrite": suite(SKIP_RETURN_CODE=77),
        }
        for name, test in refused.items():
            with self.subTest(case=name):
                with self.assertRaisesRegex(ValueError, "Cutoff suite must be enabled required-success"):
                    self.run_inventory(test)
        owning = {"none": (),
                  "two": (suite(), suite(name="native-websocket-cutoff.extra")),
                  "label_only": (suite(), suite(name="other.suite"))}
        for name, tests in owning.items():
            with self.subTest(case=name):
                with self.assertRaisesRegex(ValueError, "Expected one cutoff owning suite"):
                    self.run_inventory(*tests)

    def run_gate(self, root, successor, fault=None):
        """gate() for native-cutoff with synthetic seams. Returns the recorded seam calls."""
        sdk, build = root / "sdk", root / "build"
        sdk.mkdir()
        for path in PROBES.values():  # Every candidate probe exists, so a wrong pick is visible.
            (build / path).parent.mkdir(parents=True, exist_ok=True)
            (build / path).write_bytes(b"synthetic stand-in for " + path.encode())
        ctest = root / "ctest"
        ctest.write_bytes(b"synthetic ctest")
        probe = (build / PROBES["native-cutoff"]).resolve()
        expected = {str(probe): recipe.file_identity(probe)}
        objects = [{"kind": "main", "path": str(probe)}, {"kind": "virtual", "path": "linux-vdso.so.1"}]
        if fault == "wrong-main":
            objects[0]["path"] = str((build / PROBES["native"]).resolve())
        if fault == "extra-map":
            other = root / "other.so"
            other.write_bytes(b"synthetic unexpected object")
            objects.append({"kind": "file", "path": str(other)})
        identity = {"event": "identity", "complete": True, "incomplete_reason": "none",
                    "backend": "stock_upstream" if fault == "backend" else "admitted_corrected",
                    "consumer_cplusplus": 202002, "loaded_objects": objects}
        result = subprocess.CompletedProcess([], 1 if fault == "exit" else 0, json.dumps(identity) + "\n",
                                             "fault" if fault == "stderr" else "")
        calls = {"cutoff_inventory": MagicMock(return_value={"inventory": "cutoff"}),
                 "passive_inventory": MagicMock(return_value={"inventory": "native"}),
                 "passive_closure": MagicMock(return_value={"closure": "synthetic"}),
                 "admit_symbols": MagicMock(return_value={"abi": "synthetic"}),
                 "run": MagicMock(return_value=result)}
        with patch.object(recipe, "SUCCESSOR", successor), patch.object(recipe, "CONSUMER", "native-cutoff"), \
             patch.object(recipe, "checked_seal", return_value={"seal": "synthetic"}), \
             patch.object(recipe, "configured_ctest", return_value=ctest), \
             patch.object(recipe, "binary_directory", return_value=build), \
             patch.object(recipe, "closure_inputs", return_value=(set(), None)), \
             patch.object(recipe, "passive_closure", calls["passive_closure"]), \
             patch.object(recipe, "check_sdk_libraries"), \
             patch.object(recipe, "admit_symbols", calls["admit_symbols"]), \
             patch.object(recipe, "identities", return_value=expected), \
             patch.object(recipe, "require_successor_marker"), \
             patch.object(recipe, "cutoff_inventory", calls["cutoff_inventory"], create=True), \
             patch.object(recipe, "passive_inventory", calls["passive_inventory"]), \
             patch.object(recipe.subprocess, "run", calls["run"]), \
             redirect_stdout(io.StringIO()):
            try:
                recipe.gate(root)
            except ValueError as error:
                calls["refused"] = str(error)
        calls["probe"], calls["ctest"] = probe, ctest
        return calls

    def assert_cutoff_wiring(self, calls):
        self.assertEqual(calls["passive_closure"].call_args.args[0], calls["probe"],
                         "gate does not select native_websocket_cutoff_probe")
        self.assertEqual(calls["admit_symbols"].call_args.args[2], calls["probe"])
        calls["cutoff_inventory"].assert_called_once()
        calls["passive_inventory"].assert_not_called()

    def assert_only_cutoff_receipts(self, root):
        receipts = root / "receipts"
        others = [p for p in receipts.rglob("*") if p.is_file() and
                  not p.is_relative_to(receipts / "native-cutoff")] if receipts.exists() else []
        self.assertEqual(others, [], "native-cutoff wrote outside receipts/native-cutoff")
        self.assertFalse((receipts / "native").exists())

    def test_gate_uses_the_cutoff_probe_inventory_and_receipts(self):
        for successor in (False, True):
            with self.subTest(successor=successor), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                calls = self.run_gate(root, successor)
                self.assertNotIn("refused", calls, f"gate refused: {calls.get('refused')}")
                self.assert_cutoff_wiring(calls)
                self.assertEqual(calls["run"].call_args.args[0], [str(calls["probe"]), "--identity"])
                command = root / "receipts/native-cutoff/ctest-command.txt"
                self.assertTrue(command.is_file(), "no per-consumer ctest-command receipt")
                self.assertEqual(command.read_text(encoding="utf-8"), f"{calls['ctest']}\n")
                self.assert_only_cutoff_receipts(root)

    def test_gate_refuses_identity_faults_without_an_execution_receipt(self):
        for successor in (False, True):
            for fault in ("exit", "stderr", "backend", "extra-map", "wrong-main"):
                with self.subTest(successor=successor, fault=fault), tempfile.TemporaryDirectory() as temp:
                    root = Path(temp)
                    calls = self.run_gate(root, successor, fault)
                    self.assert_cutoff_wiring(calls)  # The fault is met on the cutoff probe.
                    self.assertIn("refused", calls, "identity fault was not refused")
                    receipts = root / "receipts/native-cutoff"
                    self.assertFalse((receipts / "ctest-command.txt").exists())
                    self.assertFalse((receipts / "checked-identity.json").exists())
                    self.assert_only_cutoff_receipts(root)


if __name__ == "__main__":
    unittest.main()
