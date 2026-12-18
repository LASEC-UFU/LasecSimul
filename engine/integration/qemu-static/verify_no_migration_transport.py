#!/usr/bin/env python3
"""Verify excluded migration transports, rejection state and real firmware.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
from verify_registry import verify_differential
ROOT = Path(__file__).resolve().parents[3]
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()

def verify(args):
    inventory = json.loads(args.inventory.read_text())
    manifest = json.loads((args.source / ".lqemu-no-migration-transport.json").read_text())
    if inventory["inputs_newer_than_object"] or inventory["extra_objects_without_depfiles"]: raise ValueError("stale/incomplete build evidence")
    expected_removed = {"migration/" + name for name in ("exec.c", "fd.c", "socket.c", "file.c", "tls.c", "channel.c")}
    if set(manifest["removed_sources"]) != expected_removed: raise ValueError("transport/channel exclusion coverage incomplete")
    if any(name in inventory["sources"] for name in manifest["removed_sources"]): raise ValueError("migration transport still linked")
    for name, digest in manifest["sources"].items():
        if sha(ROOT / name) != digest: raise ValueError("staging input changed")
    for name, digest in manifest["outputs"].items():
        if sha(args.source / name) != digest: raise ValueError(f"installed output changed: {name}")
        if name.endswith("meson.build"): continue
        section = "includes" if name.endswith(".h") else "sources"
        if inventory[section][name]["sha256"] != digest: raise ValueError(f"compiled output mismatch: {name}")
        if name != "migration/migration.c" and inventory[section][name]["spdx"] != ["GPL-3.0-or-later"]:
            raise ValueError("unexpected notice in independent rejection boundary")
    # migration.c deliberately retains upstream copyright/license: this pass
    # does not claim to replace the remaining migration state machine.
    diff = json.loads(args.differential.read_text())
    dll = verify_differential(diff, args.dll)
    if sha(args.exe.parent / "lqemu-arm.dll") != dll: raise ValueError("adjacent DLL differs")
    controls = json.loads(args.controls.read_text())
    if not controls["passed"] or not controls["noMigration"] or controls["exeSha256"] != sha(args.exe): raise ValueError("wrong control artifacts/mode")
    if "Migration is unavailable" not in controls.get("incomingRejectedStderr", ""): raise ValueError("CLI migration rejection missing")
    replies = controls["replies"]
    if len(replies) != 20: raise ValueError("migration control coverage incomplete")
    for index in range(2, 15):
        if "Migration is unavailable" not in replies[index].get("error", {}).get("desc", ""): raise ValueError("migration entry not rejected")
    if replies[15].get("return") != {}: raise ValueError("rejected request mutated migration state")
    for index in (0,16,17,18,19):
        if "return" not in replies[index]: raise ValueError("retained QMP control failed")
    qmp = json.loads(args.qmp.read_text())
    if not qmp["passed"] or qmp["runs"]["candidate"]["exe_sha256"] != sha(args.exe) or qmp["runs"]["candidate"]["commands"] != 117:
        raise ValueError("retained QMP actions failed")
    lifecycle = json.loads(args.lifecycle.read_text())
    if not lifecycle["passed"] or lifecycle["rounds"] < 6 or len(lifecycle["runs"]) != lifecycle["rounds"] or any(not c["passed"] for c in lifecycle["checks"]):
        raise ValueError("reload evidence incomplete")
    if lifecycle["binary"]["dllSha256"] != dll or lifecycle["coreSha256"] != sha(args.core): raise ValueError("reload artifacts differ")
    env = {**os.environ, "LASECSIMUL_LQEMU_MEMORY": "owned", "LASECSIMUL_LQEMU_STORAGE": "owned", "LASECSIMUL_LQEMU_TLB": "owned", "LASECSIMUL_LQEMU_BITBAND": "owned"}
    run = subprocess.run(["node", "scripts/test-stm32-gdb.mjs", "--qemu-arm", str(args.exe.resolve()), "--no-hmp", "--owned-mmio", "--owned-storage", "--owned-bitband"],
        cwd=ROOT, env=env, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=120)
    output = run.stdout + run.stderr
    if run.returncode or any(s not in output for s in ("GDB without HMP terminal", "issue 2697", "issue 105", "owned DBGMCU", "owned storage", "SRAM bitband")):
        raise ValueError(f"guest GDB regression: {output}")
    return {"passed": True, "scope": manifest["scope"], "dllSha256": dll, "exeSha256": sha(args.exe), "coreSha256": sha(args.core),
        "linkedObjects": inventory["linked_objects"], "removedSources": manifest["removed_sources"],
        "inventorySha256": sha(args.inventory), "manifestSha256": sha(args.source / ".lqemu-no-migration-transport.json"),
        "differentialSha256": sha(args.differential), "controlsSha256": sha(args.controls), "lifecycleSha256": sha(args.lifecycle),
        "qmpSha256": sha(args.qmp),
        "gdb": {"scriptSha256": sha(ROOT / "scripts/test-stm32-gdb.mjs"), "output": output}}

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "inventory", "dll", "exe", "core", "differential", "controls", "lifecycle", "qmp", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args(); result = verify(args)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n")
    print("migration transport exclusion verified")
