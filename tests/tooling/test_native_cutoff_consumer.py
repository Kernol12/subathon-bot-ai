# SPDX-License-Identifier: GPL-3.0-or-later
"""native-cutoff consumer selection and passive inventory (#1023, owner "cutoff gate yes").

Synthetic inputs only: no compiler, loader, SDK or real consumer runs here. The consumer
gates native_websocket_cutoff_probe and the native-websocket-cutoff.suite in both SDK lanes,
with its own receipts, and must refuse a suite that is not ordinary required-success.
"""
from contextlib import ExitStack
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import native_websocket_ci as recipe

SUITE = "native-websocket-cutoff.suite"
LABELS = ["native-websocket-cutoff", "acceptance", "server", "loopback"]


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
    def test_gate_accepts_native_cutoff_in_both_lanes(self):
        for profile in ("native", "bounded-http-foundation"):
            with self.subTest(profile=profile), restored_globals(), \
                 tempfile.TemporaryDirectory() as temp, patch.dict(os.environ, {"RUNNER_TEMP": temp}), \
                 patch.object(sys, "argv", ["recipe", "gate", "--root", str(Path(temp) / "root"),
                                            "--profile", profile, "--consumer", "native-cutoff"]), \
                 patch.object(recipe, "gate") as gate, patch.object(recipe, "prepare") as prepare:
                recipe.main()
                gate.assert_called_once()
                prepare.assert_not_called()
                self.assertEqual(recipe.CONSUMER, "native-cutoff")

    def test_parent_prepare_stays_refused_for_native_cutoff(self):
        with restored_globals(), tempfile.TemporaryDirectory() as temp, \
             patch.dict(os.environ, {"RUNNER_TEMP": temp}), \
             patch.object(sys, "argv", ["recipe", "prepare", "--root", str(Path(temp) / "root"),
                                        "--profile", "native", "--consumer", "native-cutoff"]), \
             patch.object(recipe, "prepare") as prepare:
            with self.assertRaisesRegex(ValueError, "Parent preparation stays Ubuntu-only"):
                recipe.main()
            prepare.assert_not_called()

    def test_receipts_and_probe_are_per_consumer(self):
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
                self.assertEqual(recipe.consumer_receipts(root), receipts)
        probes = {"native": "tests/native_websocket_profile/native_websocket_probe",
                  "native-cutoff": "tests/native_websocket_profile/native_websocket_cutoff_probe",
                  "foundation": "tests/bounded_http_foundation/bounded_http_probe"}
        for consumer, probe in probes.items():
            with self.subTest(consumer=consumer), patch.object(recipe, "CONSUMER", consumer):
                self.assertEqual(recipe.consumer_probe(), probe)

    def run_inventory(self, *tests):
        with patch.object(recipe, "binary_directory", return_value=Path("/synthetic/build")), \
             patch.object(recipe, "run", return_value=discovery(*tests)):
            return recipe.cutoff_inventory({}, Path("/synthetic/ctest"))

    def test_inventory_accepts_one_ordinary_cutoff_suite(self):
        result = self.run_inventory(suite(), suite(name="native-websocket-profile.suite",
                                                   labels=["native-websocket-profile"], timeout=3300))
        self.assertEqual(result["ctest"]["name"], SUITE)
        self.assertEqual(len(result["methods"]), 22)  # E1–E19, C1073-4, C5-try_send, R1023-I1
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
        for name, tests in {"none": (), "two": (suite(), suite(name="native-websocket-cutoff.extra"))}.items():
            with self.subTest(case=name):
                with self.assertRaisesRegex(ValueError, "Expected one cutoff owning suite"):
                    self.run_inventory(*tests)


if __name__ == "__main__":
    unittest.main()
