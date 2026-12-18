#!/usr/bin/env python3
"""Verify the installed registry replacement against a linked DLL and inventory.
This gate covers this component, not the rest of the library's licensing.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import ctypes
import hashlib
import json
from pathlib import Path


def verify_differential(report, dll):
    if not report["passed"] or report["unstableReference"] or report["rounds"] < 7:
        raise ValueError("differential acceptance has not passed")
    expected = {(case, version, turn) for case in ("1", "2", "3", "duas")
                for version in ("a", "b") for turn in range(report["rounds"])}
    observed = {(run["test"], run["version"], run["round"]) for run in report["runs"]}
    if expected != observed or len(report["runs"]) != len(expected):
        raise ValueError("differential case/round coverage is incomplete")
    if any(not run["same"] or run.get("startupNs") != 0 or not run.get("fiberConfirmed") for run in report["runs"]):
        raise ValueError("a differential run lacks controlled startup or in-process execution evidence")
    dll_hash = hashlib.sha256(dll.read_bytes()).hexdigest()
    if report["binaries"]["b"]["dllSha256"] != dll_hash:
        raise ValueError("tested DLL differs from the DLL being verified")
    # Recompute equality from the complete collected lines, not a stored flag.
    for case in ("1", "2", "3", "duas"):
        rows = [run for run in report["runs"] if run["test"] == case]
        baseline = rows[0].get("lines", [])
        if len(baseline) != 5 or any(run.get("lines") != baseline for run in rows):
            raise ValueError("differential lines are incomplete or unequal")
    return dll_hash


def verify(inventory_path, source, dll, differential):
    inventory = json.loads(inventory_path.read_text(encoding="utf-8"))
    manifest = json.loads((source / ".lqemu-static-registry.json").read_text(encoding="utf-8"))
    replacements = {}
    for group, name in (("sources", "util/module.c"), ("includes", "include/qemu/module.h"),
                        ("includes", "include/lqemu/init_registry.h")):
        item = inventory[group][name]
        digest = hashlib.sha256((source / name).read_bytes()).hexdigest()
        if item["sha256"] != digest or manifest["outputs"][name] != digest:
            raise ValueError(f"installed/compiled source mismatch: {name}")
        if item["spdx"] != ["GPL-3.0-or-later"] or item["historical_contributions_clause"]:
            raise ValueError(f"unexpected notice in replacement: {name}")
        replacements[name] = item
    if inventory["inputs_newer_than_object"]:
        raise ValueError("inventory contains inputs newer than their object files")
    library = ctypes.CDLL(str(dll.resolve()))
    library.lqemu_static_registry_count.restype = ctypes.c_size_t
    count = library.lqemu_static_registry_count()
    if not 0 < count <= 4096:
        raise ValueError("DLL did not initialize the replacement registry")
    report = json.loads(differential.read_text(encoding="utf-8"))
    dll_hash = verify_differential(report, dll)
    return {"scope": "static initialization registry replacement only; development library, not distribution approval",
            "upstream_commit": manifest["upstream_commit"], "dll_sha256": dll_hash,
            "registered_callbacks": count, "replacements": replacements,
            "inventory_sha256": hashlib.sha256(inventory_path.read_bytes()).hexdigest(),
            "unresolved_inventory_objects": inventory["unresolved_objects"],
            "differential_sha256": hashlib.sha256(differential.read_bytes()).hexdigest(),
            "differential_runs": len(report["runs"]), "differential_passed": True}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--inventory", type=Path, required=True)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--dll", type=Path, required=True)
    parser.add_argument("--differential", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        result = verify(args.inventory, args.source, args.dll, args.differential)
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f"registry acceptance rejected: {error}\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"registry verified: {result['registered_callbacks']} callbacks, {result['differential_runs']} differential runs")
