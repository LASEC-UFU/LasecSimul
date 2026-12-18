#!/usr/bin/env python3
"""Verify experimental RCU exit evidence, not complete shutdown or unload.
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
        manifest = json.loads((args.source / ".lqemu-rcu-exit.json").read_text(encoding="utf-8"))
        for name, digest in manifest["outputs"].items():
            section = "includes" if name.startswith("include/") or name.endswith(".inc") else "sources"
            if inventory[section][name]["sha256"] != digest or hashlib.sha256((args.source / name).read_bytes()).hexdigest() != digest:
                raise ValueError(f"RCU source/object evidence mismatch: {name}")
        for name, digest in manifest["sources"].items():
            if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest: raise ValueError(f"RCU stage input changed: {name}")
        if inventory["inputs_newer_than_object"] or inventory["extra_objects_without_depfiles"]: raise ValueError("RCU inventory is stale or incomplete")
        lifecycle = json.loads(args.lifecycle.read_text(encoding="utf-8"))
        if not lifecycle["passed"] or not lifecycle.get("rcuStop") or not lifecycle.get("rcuSelftest") or lifecycle["rounds"] < 6 or len(lifecycle["checks"]) < 31:
            raise ValueError("recursive RCU lifecycle coverage incomplete")
        if any(not item["passed"] for item in lifecycle["checks"]): raise ValueError("an RCU lifecycle check failed")
        if lifecycle["coreSha256"] != hashlib.sha256(args.core.read_bytes()).hexdigest(): raise ValueError("lifecycle tested another Core")
        differential = json.loads(args.differential.read_text(encoding="utf-8"))
        dll_hash = verify_differential(differential, args.dll)
        if lifecycle["binary"]["dllSha256"] != dll_hash: raise ValueError("lifecycle tested another DLL")
        result = {"scope": "experimental ownership correction and RCU callback drain/join in the measured MCU lifecycle; NOT full teardown, memory reclamation or FreeLibrary approval",
                  "activation": manifest["activation"], "dll_sha256": dll_hash, "core_sha256": lifecycle["coreSha256"],
                  "lifecycle_passed": True, "lifecycle_checks": len(lifecycle["checks"]), "differential_passed": True, "differential_runs": len(differential["runs"]),
                  "installed_sources": manifest["outputs"], "unresolved_inventory_objects": inventory["unresolved_objects"],
                  "evidence": {name: hashlib.sha256(path.read_bytes()).hexdigest() for name, path in
                               (("inventory", args.inventory), ("differential", args.differential), ("lifecycle", args.lifecycle))}}
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f"experimental RCU exit evidence rejected: {error}\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print("experimental RCU exit verified; complete library teardown remains unproved")
