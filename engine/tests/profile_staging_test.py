"""Staging cannot overwrite unknown edits, including after a known earlier file.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import sys
import tempfile
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "integration/qemu-static"))
from stage_mcu_profile import preflight, sha


class StagingTest(unittest.TestCase):
    def test_conflicting_later_file_leaves_entire_plan_untouched(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "first.c").write_bytes(b"known prior implementation")
            (root / "last.c").write_bytes(b"user edit")
            payloads = {"first.c": b"new first", "missing.c": b"new file", "last.c": b"new last"}
            accepted = [{"outputs": {"first.c": sha((root / "first.c").read_bytes())}}]
            with self.assertRaisesRegex(ValueError, "last.c"):
                preflight(root, {}, payloads, accepted)
            self.assertEqual((root / "first.c").read_bytes(), b"known prior implementation")
            self.assertEqual((root / "last.c").read_bytes(), b"user edit")
            self.assertFalse((root / "missing.c").exists())

    def test_check_requires_exact_complete_profile(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "a").write_bytes(b"installed")
            preflight(root, {}, {"a": b"installed"}, [], check=True)
            with self.assertRaisesRegex(ValueError, "missing"):
                preflight(root, {}, {"a": b"installed", "missing": b"value"}, [], check=True)
            # A known historical hash is insufficient for --check.
            with self.assertRaisesRegex(ValueError, "differs"):
                preflight(root, {}, {"a": b"updated"}, [{"outputs": {"a": sha(b"installed")}}], check=True)
            self.assertEqual((root / "a").read_bytes(), b"installed")

    def test_accepts_upstream_line_endings_and_known_outputs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "a").write_bytes(b"upstream\r\n")
            (root / "b").write_bytes(b"known stage")
            preflight(root, {"a": "upstream\n"}, {"a": b"updated", "b": b"new"},
                      [{"outputs": {"b": sha(b"known stage")}}])
            self.assertEqual((root / "a").read_bytes(), b"upstream\r\n")
            self.assertEqual((root / "b").read_bytes(), b"known stage")


if __name__ == "__main__":
    unittest.main()
