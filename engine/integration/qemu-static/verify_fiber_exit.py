#!/usr/bin/env python3
"""Verify cooperative vCPU-fiber exit, explicitly excluding full DLL cleanup.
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
    for name in ("inventory", "source", "dll", "core", "differential", "lifecycle", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    try:
        inventory = json.loads(args.inventory.read_text(encoding="utf-8"))
        manifest = json.loads((args.source / ".lqemu-fiber-exit.json").read_text(encoding="utf-8"))
        for name, digest in manifest["outputs"].items():
            section = inventory["includes" if name.startswith("include/") else "sources"]
            if section[name]["sha256"] != digest or hashlib.sha256((args.source / name).read_bytes()).hexdigest() != digest:
                raise ValueError(f"fiber integration compiled-source mismatch: {name}")
        for name, digest in manifest["sources"].items():
            if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest: raise ValueError("fiber staging script changed since build")
        if inventory["inputs_newer_than_object"] or inventory["extra_objects_without_depfiles"]:
            raise ValueError("fiber inventory is stale or incomplete")
        lifecycle = json.loads(args.lifecycle.read_text(encoding="utf-8"))
        if not lifecycle["passed"] or lifecycle["rounds"] < 6 or len(lifecycle["checks"]) < 17 or any(not c["passed"] for c in lifecycle["checks"]):
            raise ValueError("cooperative fiber lifecycle coverage did not pass")
        core_hash = hashlib.sha256(args.core.read_bytes()).hexdigest()
        if lifecycle["coreSha256"] != core_hash: raise ValueError("lifecycle tested another Core")
        differential = json.loads(args.differential.read_text(encoding="utf-8"))
        dll_hash = verify_differential(differential, args.dll)
        if lifecycle["binary"]["dllSha256"] != dll_hash: raise ValueError("lifecycle tested another DLL")
        result = {"scope": "cooperative owner-thread vCPU fiber unwind/RCU reader detach; NOT callback RCU thread shutdown, TCG freeing or FreeLibrary approval",
                  "dll_sha256": dll_hash, "core_sha256": core_hash, "lifecycle_passed": True,
                  "differential_passed": True, "differential_runs": len(differential["runs"]),
                  "upstream_commit": manifest["upstream_commit"], "installed_sources": manifest["outputs"],
                  "evidence": {name: hashlib.sha256(path.read_bytes()).hexdigest() for name, path in
                               (("inventory", args.inventory), ("differential", args.differential), ("lifecycle", args.lifecycle))},
                  "unresolved_inventory_objects": inventory["unresolved_objects"]}
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f"fiber exit acceptance rejected: {error}\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print("cooperative fiber exit verified; full module cleanup remains incomplete")
