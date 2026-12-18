#!/usr/bin/env python3
"""Verify the notification replacement in the tested development DLL only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from verify_registry import verify_differential


def verify(inventory_path, source, dll, differential, *, manifest_name=".lqemu-notify.json",
           entries=(("sources", "util/notify.c"), ("includes", "include/qemu/notify.h")),
           scope="notification list replacement only; not a distribution approval"):
    inventory = json.loads(inventory_path.read_text(encoding="utf-8"))
    manifest = json.loads((source / manifest_name).read_text(encoding="utf-8"))
    replacements = {}
    for group, name in entries:
        item = inventory[group][name]
        digest = hashlib.sha256((source / name).read_bytes()).hexdigest()
        if item["sha256"] != digest or manifest["outputs"][name] != digest:
            raise ValueError(f"installed/compiled source mismatch: {name}")
        if item["spdx"] != ["GPL-3.0-or-later"] or item["historical_contributions_clause"]:
            raise ValueError(f"unexpected notice in replacement: {name}")
        replacements[name] = item
    if inventory["inputs_newer_than_object"] or inventory.get("extra_objects_without_depfiles", ["unknown"]):
        raise ValueError("inventory contains stale or incomplete input evidence")
    report = json.loads(differential.read_text(encoding="utf-8"))
    if report.get("clocks", {}).get("a") != report.get("clocks", {}).get("b"):
        raise ValueError("component differential must use the same clock mode")
    digest = verify_differential(report, dll)
    return {"scope": scope,
            "upstream_commit": manifest["upstream_commit"], "dll_sha256": digest,
            "replacements": replacements, "differential_passed": True,
            "differential_runs": len(report["runs"]),
            "inventory_sha256": hashlib.sha256(inventory_path.read_bytes()).hexdigest(),
            "unresolved_inventory_objects": inventory["unresolved_objects"],
            "differential_sha256": hashlib.sha256(differential.read_bytes()).hexdigest()}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("inventory", "source", "dll", "differential", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    try:
        result = verify(args.inventory, args.source, args.dll, args.differential)
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f"notification acceptance rejected: {error}\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"notification replacement verified: {result['differential_runs']} runs")
