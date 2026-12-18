#!/usr/bin/env python3
"""Exercise actual QOM/SSI APIs in both contract-instrumented executables.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
ROOT = Path(__file__).resolve().parents[3]


def test(reference, candidate, output):
    runs = {}
    for name, path in (("reference", reference), ("candidate", candidate)):
        path = path.resolve()
        process = subprocess.Popen([str(path), "-M", "stm32f405-simul", "-display", "none", "-serial", "null", "-monitor", "none", "-S"],
                                   env={**os.environ, "LASECSIMUL_SSI_SELFTEST": "1"}, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        try:
            raw = process.communicate(timeout=3)[0]
        except subprocess.TimeoutExpired:
            process.terminate(); raw = process.communicate(timeout=5)[0]
        text = raw.decode(errors="replace")
        match = re.search(r"\[LQEMU_SSI_TEST\] passed (\d+) checks", text)
        runs[name] = {"exe_sha256": hashlib.sha256(path.read_bytes()).hexdigest(), "checks": int(match[1]) if match else 0, "output": text}
        print(name, text.strip())
    inputs = [ROOT / p for p in ("engine/signal/include/lqemu/spi.h", "engine/signal/src/spi.c", "engine/tests/spi_test.c",
                                 "engine/integration/qemu-static/ssi.c", "engine/integration/qemu-static/ssi-selftest.inc")]
    passed = runs["reference"]["checks"] >= 21 and runs["candidate"]["checks"] == runs["reference"]["checks"]
    report = {"passed": passed, "scope": "actual SSI QOM lifecycle/selection/response contracts; not migration or physical signal timing",
              "runs": runs, "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}}
    output.parent.mkdir(parents=True, exist_ok=True); output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    if not passed: raise ValueError("SSI contract test did not pass")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("reference", "candidate", "output"): parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args(); test(args.reference, args.candidate, args.output)
