#!/usr/bin/env python3
"""Verify the Windows socket service replacement and run guest GDB regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
from verify_registry import verify_differential

ROOT = Path(__file__).resolve().parents[3]
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()


def verify(args):
    inventory = json.loads(args.inventory.read_text())
    manifest = json.loads((args.source / ".lqemu-static-sockets.json").read_text())
    if inventory["inputs_newer_than_object"] or inventory["extra_objects_without_depfiles"]:
        raise ValueError("stale/incomplete compilation evidence")
    owned = inventory["sources"]["util/qemu-sockets.c"]
    digest = sha(ROOT / "engine/integration/qemu-static/sockets.c")
    if (owned["sha256"] != digest or manifest["outputs"]["util/qemu-sockets.c"] != digest or
        sha(args.source / "util/qemu-sockets.c") != digest or owned["spdx"] != ["GPL-3.0-or-later"] or owned["historical_contributions_clause"]):
        raise ValueError("installed/compiled socket source differs from independent replacement")
    for name, expected in manifest["sources"].items():
        if sha(ROOT / name) != expected: raise ValueError("staging input changed")
    differential = json.loads(args.differential.read_text())
    dll = verify_differential(differential, args.dll)
    if sha(args.exe.parent / "lqemu-arm.dll") != dll: raise ValueError("executable selects a different adjacent DLL")
    fixture = sha(Path(__file__).with_name("sockets-test.c"))
    original = hashlib.sha256(subprocess.run(["git", "-C", str(args.source), "show", "HEAD:util/qemu-sockets.c"], check=True, capture_output=True).stdout).hexdigest()
    reports = []
    for path, reference in ((args.reference, True), (args.candidate, False)):
        report = json.loads(path.read_text())
        if not report["passed"] or report["returncode"] or report["fixtureSha256"] != fixture or report["reference"] != reference or report["strict"] == reference:
            raise ValueError("socket contracts did not cover the expected fixture/mode")
        if report["installedSourceSha256"] != (original if reference else digest):
            raise ValueError("contract source hash mismatch")
        if not reference and report["objectSha256"] != sha(args.build / "libqemuutil.a.p/util_qemu-sockets.c.obj"):
            raise ValueError("contract object differs from current linked socket object")
        markers = ("ok parse/family", "ok TCP4/", "ok TCP6/", "ok UDP/", "ok Unix/", "ok occupied-port/range", "ok dual-stack/deep-clone")
        if any(m not in report["output"] for m in markers): raise ValueError("missing socket protocol coverage")
        handles = re.search(r"ok handles: (\d+) -> (\d+); (\d+) checks", report["output"])
        if not handles or handles[1] != handles[2] or int(handles[3]) < 1700:
            raise ValueError("socket lifetime/handle coverage incomplete")
        if not reference and "ok validation/ownership" not in report["output"]: raise ValueError("strict ownership/validation coverage missing")
        reports.append({"sha256": sha(path), "reference": reference, "handles": int(handles[1]), "checks": int(handles[3])})
    reference_report = json.loads(args.reference.read_text())
    candidate_report = json.loads(args.candidate.read_text())
    uris = lambda r: [line for line in r["output"].splitlines() if line.startswith("uri ")]
    if uris(reference_report) != uris(candidate_report): raise ValueError("socket URI compatibility changed")
    lifecycle = json.loads(args.lifecycle.read_text())
    if not lifecycle["passed"] or lifecycle["rounds"] < 6 or len(lifecycle["runs"]) != lifecycle["rounds"] or any(not c["passed"] for c in lifecycle["checks"]):
        raise ValueError("Core reload/firmware evidence incomplete")
    if lifecycle["binary"]["dllSha256"] != dll or lifecycle["coreSha256"] != sha(args.core):
        raise ValueError("Core reload artifacts differ")
    aio = json.loads(args.aio.read_text())
    if not aio["passed"] or "ok handles: 100 socket lifetimes" not in aio["output"] or any(m not in aio["output"] for m in ("ok partial:", "ok removal:", "ok capacity:")):
        raise ValueError("real AIO socket regressions incomplete")
    if aio.get("socket_source_sha256") != digest or aio.get("socket_object_sha256") != candidate_report["objectSha256"]:
        raise ValueError("AIO contracts used a different socket object")
    # Exercise the real guest debugger with this exact executable/DLL/Core.
    command = ["node", "scripts/test-stm32-gdb.mjs", "--qemu-arm", str(args.exe.resolve()), "--core", str(args.core.resolve()),
               "--owned-mmio", "--owned-storage", "--owned-bitband"]
    env = {**os.environ, "LASECSIMUL_QEMU_INPROC": "fiber", "LASECSIMUL_LQEMU_MEMORY": "owned", "LASECSIMUL_LQEMU_STORAGE": "owned",
           "LASECSIMUL_LQEMU_TLB": "owned", "LASECSIMUL_LQEMU_BITBAND": "owned"}
    gdb = subprocess.run(command, cwd=ROOT, env=env, capture_output=True, text=True, timeout=120, encoding="utf-8", errors="replace")
    output = gdb.stdout + gdb.stderr
    if gdb.returncode or any(marker not in output for marker in ("issue 2697", "issue 105", "owned DBGMCU:", "owned storage:", "SRAM bitband:")):
        raise ValueError(f"real guest GDB regressions failed: {output}")
    return {"passed": True, "scope": "Windows socket/address replacement only; remaining monitor, memory, migration and other dependencies are not approved",
        "dllSha256": dll, "exeSha256": sha(args.exe), "coreSha256": sha(args.core), "replacementSha256": digest,
        "inventorySha256": sha(args.inventory), "manifestSha256": sha(args.source / ".lqemu-static-sockets.json"),
        "contracts": reports, "differentialSha256": sha(args.differential), "differentialRuns": len(differential["runs"]),
        "lifecycleSha256": sha(args.lifecycle), "aioSha256": sha(args.aio),
        "gdb": {"scriptSha256": sha(ROOT / "scripts/test-stm32-gdb.mjs"), "returncode": gdb.returncode, "output": output}}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "build", "inventory", "dll", "exe", "core", "reference", "candidate", "differential", "lifecycle", "aio", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    args = parser.parse_args()
    result = verify(args)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"sockets verified: {result['differentialRuns']} differential runs and real GDB regressions")
