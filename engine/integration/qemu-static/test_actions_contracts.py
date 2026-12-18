#!/usr/bin/env python3
"""Exhaustively compare optional action updates and watchdog-visible ordering.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shlex
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[3]


def test(source, build, output):
    source, build = source.resolve(), build.resolve()
    flags = shlex.split(subprocess.run(["pkg-config", "--cflags", "glib-2.0"], check=True, capture_output=True, text=True).stdout)
    fixture = ROOT / "engine/tests/actions_test.c"
    runs, reference_hashes = {}, {}
    with tempfile.TemporaryDirectory(prefix="lqemu-actions-") as temp:
        temp = Path(temp)
        old_c, old_h = temp / "old.c", temp / "sysemu/runstate-action.h"
        old_h.parent.mkdir()
        for name, path in (("system/runstate-action.c", old_c), ("include/sysemu/runstate-action.h", old_h)):
            original = subprocess.run(["git", "-C", str(source), "show", f"HEAD:{name}"], check=True, capture_output=True).stdout
            path.write_bytes(original); reference_hashes[name] = hashlib.sha256(original).hexdigest()
        for name in ("reference", "candidate"):
            include = temp if name == "reference" else ROOT / "engine/integration/qemu-static/include"
            implementation = old_c if name == "reference" else ROOT / "engine/integration/qemu-static/runstate-action.c"
            exe = temp / f"{name}.exe"
            subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                            *flags, "-I" + str(include), "-I" + str(build), "-I" + str(source / "include"), "-I" + str(source),
                            str(fixture), str(implementation), "-o", str(exe)], check=True)
            result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            match = re.search(r"lifecycle actions: (\d+) cases, (\d+) failures", result.stdout)
            runs[name] = {"passed": result.returncode == 0, "cases": int(match[1]) if match else 0, "stdout": result.stdout, "stderr": result.stderr}
            print(name, result.stdout.strip(), result.stderr)
    inputs = [fixture, ROOT / "engine/integration/qemu-static/runstate-action.c", ROOT / "engine/integration/qemu-static/include/sysemu/runstate-action.h", Path(__file__).resolve()]
    passed = all(r["passed"] for r in runs.values()) and runs["reference"]["cases"] == runs["candidate"]["cases"] and runs["candidate"]["cases"] >= 1024
    report = {"passed": passed, "scope": "action defaults/optional updates/watchdog order and callback effects; not actual shutdown/resource cleanup",
              "runs": runs, "reference_sources": reference_hashes,
              "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}}
    output.parent.mkdir(parents=True, exist_ok=True); output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    if not passed: raise ValueError("action contracts did not pass")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "build", "output"): parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args(); test(args.source, args.build, args.output)
