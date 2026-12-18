#!/usr/bin/env python3
"""Compare IOV contracts with the preserved object, outside the DLL.
Uses a controlled stream backend plus a separate native WinSock stream test.
The hexdump backend is unchanged and is not invoked by these fixtures.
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
    names = [line.split()[-1] for line in listing.splitlines() if line.split() and line.split()[-1].startswith(("iov_", "qemu_iovec_"))]
    if len(names) < 25:
        raise ValueError("reference object does not contain the expected IOV API")
    inputs = [ROOT / "engine/integration/qemu-static/iov.c", ROOT / "engine/integration/qemu-static/include/qemu/iov.h",
              ROOT / "engine/tests/iov_test.c", ROOT / "engine/tests/iov_socket_test.c"]
    with tempfile.TemporaryDirectory(prefix="lqemu-iov-reference-") as tmp:
        obj, exe = Path(tmp) / "reference.obj", Path(tmp) / "iov-reference.exe"
        command = ["objcopy"]
        for name in names:
            command += ["--redefine-sym", f"{name}=ref_{name}"]
        subprocess.run(command + [str(reference), str(obj)], check=True)
        subprocess.run(["gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-DLQEMU_IOV_STANDALONE", "-DLQ_IOV_REFERENCE", "-DLQEMU_IOV_TEST_HOST",
                        "-I" + str(ROOT / "engine/integration/qemu-static/include"), str(inputs[0]), str(inputs[2]), str(obj),
                        "-lglib-2.0", "-lintl", "-liconv", "-lssp", "-o", str(exe)], check=True)
        result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        print(result.stdout, end=""); print(result.stderr, end="")
        report = {"scope": "memory/descriptor contracts and controlled host stream transfers; Windows native streams; not POSIX or hexdump",
                  "passed": result.returncode == 0, "reference_object_sha256": hashlib.sha256(reference.read_bytes()).hexdigest(),
                  "renamed_reference_functions": names, "stdout": result.stdout, "stderr": result.stderr,
                  "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}}
        socket_exe = Path(tmp) / "iov-sockets.exe"
        subprocess.run(["gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-DLQEMU_IOV_STANDALONE", "-DLQEMU_IOV_TEST_HOST",
                        "-I" + str(ROOT / "engine/integration/qemu-static/include"), str(inputs[0]), str(inputs[3]), "-lws2_32", "-o", str(socket_exe)], check=True)
        native = subprocess.run([str(socket_exe)], capture_output=True, text=True, timeout=30)
        print(native.stdout, end=""); print(native.stderr, end="")
        report["native_streams"] = {"passed": native.returncode == 0, "stdout": native.stdout, "stderr": native.stderr}
        report["passed"] &= native.returncode == 0
        report["known_reference_difference"] = "zero-progress send is stopped; the legacy sender repeats a zero result (guarded after two calls in the fixture)"
        if qemu_build is not None:
            build = qemu_build.resolve()
            unit_obj = build / "tests/unit/test-iov.exe.p/test-iov.c.obj"
            subprocess.run(["ninja", "-C", str(build), "-j6", "-l24", str(unit_obj.relative_to(build)).replace("\\", "/")], check=True, capture_output=True)
            own_obj, unit_exe = Path(tmp) / "owned.obj", Path(tmp) / "qemu-iov-unit.exe"
            subprocess.run(["gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-DLQEMU_IOV_STANDALONE",
                            "-I" + str(ROOT / "engine/integration/qemu-static/include"), "-c", str(inputs[0]), "-o", str(own_obj)], check=True)
            subprocess.run(["gcc", str(unit_obj), str(own_obj), "-lglib-2.0", "-lintl", "-liconv", "-lssp", "-o", str(unit_exe)], check=True)
            unit = subprocess.run([str(unit_exe)], capture_output=True, text=True, timeout=30)
            print(unit.stdout, end=""); print(unit.stderr, end="")
            report["qemu_unit"] = {"passed": unit.returncode == 0, "stdout": unit.stdout, "stderr": unit.stderr,
                                   "qemu_test_object_sha256": hashlib.sha256(unit_obj.read_bytes()).hexdigest()}
            report["passed"] &= unit.returncode == 0
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        if not report["passed"]:
            raise ValueError("IOV reference comparison failed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference_object", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--qemu-build", type=Path)
    args = parser.parse_args()
    compare(args.reference_object, args.output, args.qemu_build)
