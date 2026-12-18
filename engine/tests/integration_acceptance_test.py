"""Acceptance requires actual line equality, coverage, fiber and binary identity.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import copy
import hashlib
import importlib.util
from pathlib import Path
import tempfile
import unittest

path = Path(__file__).resolve().parents[1] / "integration/qemu-static/verify_registry.py"
spec = importlib.util.spec_from_file_location("verify_registry", path)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class AcceptanceTest(unittest.TestCase):
    def test_rejects_incomplete_or_inconsistent_evidence(self):
        with tempfile.TemporaryDirectory() as tmp:
            dll = Path(tmp) / "test.dll"
            dll.write_bytes(b"test identity")
            report = {"passed": True, "rounds": 7, "unstableReference": [],
                      "binaries": {"b": {"dllSha256": hashlib.sha256(dll.read_bytes()).hexdigest()}},
                      "runs": [{"test": case, "version": version, "round": turn, "same": True,
                                "startupNs": 0, "fiberConfirmed": True, "lines": [f"[V] {i}" for i in range(5)]}
                               for case in ("1", "2", "3", "duas") for version in ("a", "b") for turn in range(7)]}
            self.assertEqual(module.verify_differential(report, dll), report["binaries"]["b"]["dllSha256"])
            variants = []
            for key, value in (("startupNs", 1), ("fiberConfirmed", False), ("same", False),
                               ("lines", ["[V] truncated"]), ("lines", ["[V] different"] * 5)):
                changed = copy.deepcopy(report)
                changed["runs"][0][key] = value
                variants.append(changed)
            changed = copy.deepcopy(report)
            changed["runs"].pop()
            variants.append(changed)
            changed = copy.deepcopy(report)
            changed["runs"][-1] = changed["runs"][0]
            variants.append(changed)
            changed = copy.deepcopy(report)
            changed["binaries"]["b"]["dllSha256"] = "other"
            variants.append(changed)
            for changed in variants:
                with self.assertRaises(ValueError):
                    module.verify_differential(changed, dll)


if __name__ == "__main__":
    unittest.main()
