#!/usr/bin/env python3
"""Verify the owned bitmap/spin-hint replacement, not the whole library.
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
    for name in ("inventory", "source", "dll", "differential", "reference-test", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    try:
        reference_test = json.loads(args.reference_test.read_text(encoding="utf-8"))
        if not reference_test["passed"]:
            raise ValueError("reference contract test did not pass")
        if not reference_test.get("qemu_unit", {}).get("passed"):
            raise ValueError("QEMU bitmap unit tests did not pass")
        for name, digest in reference_test["sources"].items():
            if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest:
                raise ValueError(f"reference contract test is stale: {name}")
        result = verify(args.inventory, args.source, args.dll, args.differential,
                        manifest_name=".lqemu-static-bitmap.json",
                        entries=(("sources", "util/bitmap.c"), ("includes", "include/lqemu/bitmap.h"), ("includes", "include/qemu/processor.h")),
                        scope="bitmap and host spin hint replacements only; not a distribution approval")
        result["reference_contract_test_sha256"] = hashlib.sha256(args.reference_test.read_bytes()).hexdigest()
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f"bitmap acceptance rejected: {error}\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"bitmap/spin replacement verified: {result['differential_runs']} runs")
