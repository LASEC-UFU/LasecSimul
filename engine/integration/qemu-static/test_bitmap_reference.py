#!/usr/bin/env python3
"""Compare owned bitsets with a preserved, actually compiled reference object.
The reference stays outside this repository and is never staged into the DLL.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def compare(reference, output, qemu_build=None):
    reference = reference.resolve()
    listing = subprocess.run(["nm", "-g", "--defined-only", str(reference)], check=True, capture_output=True, text=True).stdout
    names = [line.split()[-1] for line in listing.splitlines() if line.split() and line.split()[-1].startswith(("bitmap_", "slow_bitmap_"))]
    if len(names) != 21:
        raise ValueError(f"unexpected reference API: {names}")
    with tempfile.TemporaryDirectory(prefix="lqemu-bitmap-reference-") as tmp:
        obj = Path(tmp) / "reference.obj"
        command = ["objcopy"]
        for name in names:
            command += ["--redefine-sym", f"{name}=ref_{name}"]
        subprocess.run(command + [str(reference), str(obj)], check=True)
        exe = Path(tmp) / "bitmap-reference.exe"
        subprocess.run(["gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-DLQ_BITMAP_REFERENCE",
                        "-I" + str(ROOT / "engine/core/include"), "-I" + str(ROOT / "engine/integration/qemu-static/include"),
                        str(ROOT / "engine/core/src/bitmap.c"), str(ROOT / "engine/tests/bitmap_test.c"), str(obj), "-o", str(exe)], check=True)
        result = subprocess.run([str(exe)], capture_output=True, text=True)
        print(result.stdout, end="")
        print(result.stderr, end="")
        report = {"passed": result.returncode == 0, "reference_object_sha256": hashlib.sha256(reference.read_bytes()).hexdigest(),
                  "renamed_reference_functions": names, "stdout": result.stdout, "stderr": result.stderr,
                  "sources": {str(p.relative_to(ROOT)).replace("\\", "/"): hashlib.sha256(p.read_bytes()).hexdigest() for p in
                              (ROOT / "engine/core/src/bitmap.c", ROOT / "engine/core/include/lqemu/bitmap.h",
                               ROOT / "engine/integration/qemu-static/bitmap.c", ROOT / "engine/integration/qemu-static/include/qemu/processor.h",
                               ROOT / "engine/tests/bitmap_test.c")}}
        if qemu_build is not None:
            # The P5 library profile's whole-test link drags in its logging
            # indirection. Link just the actual test/bitmap/bitops objects;
            # no vCPU, QOM or host logging stub is needed by this unit test.
            build = qemu_build.resolve()
            unit_obj = "tests/unit/test-bitmap.exe.p/test-bitmap.c.obj"
            subprocess.run(["ninja", "-C", str(build), "-j6", "-l24", unit_obj], check=True, capture_output=True)
            unit_exe = Path(tmp) / "qemu-bitmap-unit.exe"
            objects = [build / unit_obj, build / "libqemuutil.a.p/util_bitmap.c.obj", build / "libqemuutil.a.p/util_bitops.c.obj"]
            subprocess.run(["gcc", *map(str, objects), "-lglib-2.0", "-lintl", "-liconv", "-o", str(unit_exe)], check=True)
            unit = subprocess.run([str(unit_exe)], capture_output=True, text=True)
            print(unit.stdout, end="")
            print(unit.stderr, end="")
            report["qemu_unit"] = {"passed": unit.returncode == 0, "stdout": unit.stdout, "stderr": unit.stderr,
                                   "objects": {p.relative_to(build).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in objects}}
            report["passed"] &= unit.returncode == 0
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        if not report["passed"]:
            raise ValueError("bitmap reference comparison failed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference_object", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--qemu-build", type=Path)
    args = parser.parse_args()
    compare(args.reference_object, args.output, args.qemu_build)
