#!/usr/bin/env python3
"""Verify the MCU action-policy replacement, without claiming cleanup.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from verify_notify import verify
ROOT = Path(__file__).resolve().parents[3]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("inventory", "source", "dll", "exe", "differential", "contracts", "qmp", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    try:
        contracts = json.loads(args.contracts.read_text(encoding="utf-8"))
        if not contracts["passed"] or contracts["runs"]["candidate"]["cases"] < 1792: raise ValueError("action contracts incomplete")
        for name, digest in contracts["sources"].items():
            if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest: raise ValueError(f"stale action contracts: {name}")
        qmp = json.loads(args.qmp.read_text(encoding="utf-8"))
        if not qmp["passed"] or qmp["runs"]["candidate"]["commands"] < 117: raise ValueError("actual QMP commands did not pass")
        if qmp["runs"]["candidate"]["exe_sha256"] != hashlib.sha256(args.exe.read_bytes()).hexdigest(): raise ValueError("QMP tested another executable")
        result = verify(args.inventory, args.source, args.dll, args.differential,
                        manifest_name=".lqemu-static-actions.json",
                        entries=(("sources", "system/runstate-action.c"), ("includes", "include/sysemu/runstate-action.h")),
                        scope="action-policy interface only in the Windows MCU development profile; not RCU/TCG teardown or distribution approval")
        result["contracts_sha256"] = hashlib.sha256(args.contracts.read_bytes()).hexdigest()
        result["qmp_sha256"] = hashlib.sha256(args.qmp.read_bytes()).hexdigest()
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f"action acceptance rejected: {error}\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"action replacement verified: {result['differential_runs']} runs")
