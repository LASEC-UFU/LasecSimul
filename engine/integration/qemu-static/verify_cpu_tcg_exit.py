#!/usr/bin/env python3
"""Check experimental CPU-owned TCG table retirement and measured retention delta.
No claim of full TCG-context, device, RAM or module cleanup.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from verify_registry import verify_differential
ROOT = Path(__file__).resolve().parents[3]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("inventory", "source", "dll", "core", "differential", "lifecycle", "memory-reference", "memory-candidate", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--matrix", type=Path, action="append", required=True)
    args = parser.parse_args()
    try:
        inventory = json.loads(args.inventory.read_text(encoding="utf-8"))
        manifest = json.loads((args.source / ".lqemu-cpu-tcg-exit.json").read_text(encoding="utf-8"))
        for name, digest in manifest["outputs"].items():
            section = "includes" if name.startswith("include/") or name.endswith(".inc") else "sources"
            if inventory[section][name]["sha256"] != digest or hashlib.sha256((args.source / name).read_bytes()).hexdigest() != digest:
                raise ValueError(f"TCG compiled source evidence mismatch: {name}")
        for name, digest in manifest["sources"].items():
            if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest: raise ValueError(f"TCG staging input changed: {name}")
        if inventory["inputs_newer_than_object"] or inventory["extra_objects_without_depfiles"]: raise ValueError("TCG inventory is stale/incomplete")
        differential = json.loads(args.differential.read_text(encoding="utf-8"))
        dll_hash = verify_differential(differential, args.dll)
        core_hash = hashlib.sha256(args.core.read_bytes()).hexdigest()
        states = set()
        lifecycle = json.loads(args.lifecycle.read_text(encoding="utf-8"))
        if not lifecycle["passed"] or not lifecycle["rcuSelftest"] or not lifecycle["tcgRelease"] or not lifecycle["cpuTcgRelease"] or not lifecycle["cpuTcgSelftest"] or len(lifecycle["checks"]) < 55:
            raise ValueError("TCG release lifecycle coverage incomplete")
        for path in [args.lifecycle, *args.matrix]:
            report = json.loads(path.read_text(encoding="utf-8"))
            if not report["passed"] or report["rounds"] < 6 or any(not c["passed"] for c in report["checks"]): raise ValueError("an option-matrix lifecycle test failed")
            if report["binary"]["dllSha256"] != dll_hash or report["coreSha256"] != core_hash: raise ValueError("option-matrix tested another DLL/Core")
            effective = report["rcuStop"] and report["tcgReleaseRequested"] and report["cpuTcgReleaseRequested"]
            if report["cpuTcgRelease"] != effective: raise ValueError("CPU release dependency gate mismatch")
            states.add((report["rcuStop"], report["tcgReleaseRequested"], report["cpuTcgReleaseRequested"]))
        if states != {(False, False, False), (True, True, False), (True, False, True), (False, True, True), (True, True, True)}: raise ValueError("RCU/TCG option matrix incomplete")
        before = json.loads(args.memory_reference.read_text(encoding="utf-8"))
        after = json.loads(args.memory_candidate.read_text(encoding="utf-8"))
        for name, report, expected in (("reference", before, differential["binaries"]["a"]["dllSha256"]), ("candidate", after, dll_hash)):
            if not report["passed"] or report["rounds"] < 5 or len(report["samples"]) != report["rounds"]: raise ValueError(f"memory {name} coverage incomplete")
            if report["binary"]["dllSha256"] != expected or report["coreSha256"] != core_hash: raise ValueError(f"memory {name} tested another binary")
            if report["fiberCreations"] != report["rounds"] or report["fiberExits"] != report["rounds"] or any(not s["rcuJoined"] for s in report["samples"]):
                raise ValueError(f"memory {name} lacks fiber/RCU exit evidence")
        if any(s["retiredCpuBytes"] != 0 for s in before["samples"]): raise ValueError("reference retired CPU tables")
        if any(s["releasedCodeBytes"] != 134217728 for r in (before, after) for s in r["samples"]): raise ValueError("code release differs between memory campaigns")
        for sample in after["samples"]:
            if sample["retiredCpuBytes"] <= 0: raise ValueError("CPU retirement evidence missing")
            code = sample["releasedCodeBytes"]
            if not code or sample["loaded"]["privateBytes"] - sample["stopped"]["privateBytes"] < code * 0.9: raise ValueError("private-byte drop does not support code release")
        growth = lambda r: r["samples"][-1]["stopped"]["privateBytes"] - r["samples"][0]["stopped"]["privateBytes"]
        if growth(before) <= 0 or growth(before) - growth(after) < sum(s["retiredCpuBytes"] for s in after["samples"][1:]) * 0.5: raise ValueError("retained-memory growth did not materially improve in the measured campaign")
        result = {"scope": "experimental Windows CPU TCG table retirement only; NOT full CPU/context/RAM/device cleanup, unload or distribution approval",
                  "activation": manifest["activation"], "dll_sha256": dll_hash, "core_sha256": core_hash,
                  "differential_passed": True, "differential_runs": len(differential["runs"]), "lifecycle_checks": len(lifecycle["checks"]),
                  "retention": {"reference_stopped_last_bytes": before["samples"][-1]["stopped"]["privateBytes"],
                                "candidate_stopped_last_bytes": after["samples"][-1]["stopped"]["privateBytes"],
                                "reference_growth_bytes": growth(before), "candidate_growth_bytes": growth(after),
                                "retired_cpu_bytes_per_instance": [s["retiredCpuBytes"] for s in after["samples"]]},
                  "evidence": {str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in
                               [args.inventory, args.differential, args.lifecycle, args.memory_reference, args.memory_candidate, *args.matrix]},
                  "unresolved_inventory_objects": inventory["unresolved_objects"]}
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f"TCG release evidence rejected: {error}\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print("experimental CPU TCG table retirement verified; residual instance memory remains")
