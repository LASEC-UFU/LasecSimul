#!/usr/bin/env python3
"""Verify linked HMP exclusion, retained controls and actual guest debugging.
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
    manifest = json.loads((args.source / ".lqemu-no-hmp.json").read_text())
    inventory = json.loads(args.inventory.read_text())
    baseline = json.loads(args.baseline_inventory.read_text())
    if inventory["inputs_newer_than_object"] or inventory["extra_objects_without_depfiles"]:
        raise ValueError("stale or incomplete compilation evidence")
    for name, digest in manifest["sources"].items():
        if sha(ROOT / name) != digest: raise ValueError(f"staging input changed: {name}")
    for name, digest in manifest["outputs"].items():
        if sha(args.source / name) != digest: raise ValueError(f"installed output changed: {name}")
        if name.endswith("meson.build"): continue
        section = "includes" if name.startswith("include/") or name.endswith(".inc") else "sources"
        if inventory[section][name]["sha256"] != digest: raise ValueError(f"compiled output differs: {name}")
    removed = set(manifest["removed_sources"])
    actual = set(baseline["sources"]) - set(inventory["sources"])
    expected = removed & set(baseline["sources"])
    if len(expected) != 20 or not expected <= actual or removed & set(inventory["sources"]):
        raise ValueError("dedicated HMP sources remain linked or coverage changed")
    if ("monitor/hmp.c" not in expected or "monitor/hmp-target.c" not in expected or
        inventory["includes"]["include/monitor/hmp.h"]["spdx"] != ["GPL-3.0-or-later"]):
        raise ValueError("HMP parser/table/header exclusion incomplete")
    for name in ("monitor/lqemu-no-hmp.c", "monitor/lqemu-monitor-cpu.c"):
        if inventory["sources"][name]["spdx"] != ["GPL-3.0-or-later"]: raise ValueError("unexpected replacement notice")
    diff = json.loads(args.differential.read_text())
    dll = verify_differential(diff, args.dll)
    if sha(args.exe.parent / "lqemu-arm.dll") != dll: raise ValueError("wrong adjacent DLL")
    controls = json.loads(args.controls.read_text())
    if not controls["passed"] or controls["exeSha256"] != sha(args.exe) or len(controls["replies"]) != 6:
        raise ValueError("no-HMP control coverage missing")
    replies = controls["replies"]
    if "HMP is unavailable" not in replies[1].get("error", {}).get("desc", "") or any("return" not in r for i,r in enumerate(replies) if i != 1):
        raise ValueError("HMP rejection or retained QMP behavior failed")
    qmp = json.loads(args.qmp.read_text())
    if not qmp["passed"] or qmp["runs"]["candidate"]["exe_sha256"] != sha(args.exe) or qmp["runs"]["candidate"]["commands"] != 117:
        raise ValueError("retained QMP action coverage failed")
    lifecycle = json.loads(args.lifecycle.read_text())
    if not lifecycle["passed"] or lifecycle["rounds"] < 6 or len(lifecycle["runs"]) != lifecycle["rounds"] or any(not c["passed"] for c in lifecycle["checks"]):
        raise ValueError("firmware reload coverage failed")
    if lifecycle["binary"]["dllSha256"] != dll or lifecycle["coreSha256"] != sha(args.core): raise ValueError("reload artifact mismatch")
    env = {**os.environ, "LASECSIMUL_LQEMU_MEMORY": "owned", "LASECSIMUL_LQEMU_STORAGE": "owned",
           "LASECSIMUL_LQEMU_TLB": "owned", "LASECSIMUL_LQEMU_BITBAND": "owned"}
    run = subprocess.run(["node", "scripts/test-stm32-gdb.mjs", "--qemu-arm", str(args.exe.resolve()), "--no-hmp",
        "--owned-mmio", "--owned-storage", "--owned-bitband"], cwd=ROOT, env=env, capture_output=True,
        text=True, encoding="utf-8", errors="replace", timeout=120)
    output = run.stdout + run.stderr
    if run.returncode or any(s not in output for s in ("GDB without HMP terminal", "issue 2697", "issue 105", "owned DBGMCU", "owned storage", "SRAM bitband")):
        raise ValueError(f"guest GDB regressions failed: {output}")
    return {"passed": True, "scope": "dedicated HMP/parser/table exclusion only; QMP/monitor core, mixed-source HMP helpers, migration/block and other audited dependencies remain",
        "dllSha256": dll, "exeSha256": sha(args.exe), "coreSha256": sha(args.core), "linkedObjects": inventory["linked_objects"],
        "removedLinkedSources": sorted(actual), "removedDedicatedHmp": sorted(expected),
        "inventorySha256": sha(args.inventory), "baselineInventorySha256": sha(args.baseline_inventory),
        "manifestSha256": sha(args.source / ".lqemu-no-hmp.json"), "differentialSha256": sha(args.differential),
        "controlsSha256": sha(args.controls), "qmpSha256": sha(args.qmp), "lifecycleSha256": sha(args.lifecycle),
        "gdb": {"scriptSha256": sha(ROOT / "scripts/test-stm32-gdb.mjs"), "output": output}}

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "inventory", "baseline-inventory", "dll", "exe", "core", "differential", "controls", "qmp", "lifecycle", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    result = verify(args)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"no-HMP verified: {len(result['removedDedicatedHmp'])} dedicated sources excluded; {result['linkedObjects']} linked objects")
