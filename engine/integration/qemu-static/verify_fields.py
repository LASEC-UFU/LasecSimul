#!/usr/bin/env python3
"""Verify register-field replacement in the tested MCU development profile.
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
        contracts = json.loads(args.reference_test.read_text(encoding="utf-8"))
        if not contracts["passed"] or contracts["checksums"]["old"] != contracts["checksums"]["new"]:
            raise ValueError("field contract comparison did not pass")
        if contracts["facade_fields"] < 60 or contracts["rounds"] < 256:
            raise ValueError("field contract comparison has insufficient coverage")
        if not contracts.get("engine_bitwise_oracle", {}).get("passed"):
            raise ValueError("independent bitwise oracle did not pass")
        for name, digest in contracts["sources"].items():
            if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest:
                raise ValueError(f"field contract evidence is stale: {name}")
        result = verify(args.inventory, args.source, args.dll, args.differential,
                        manifest_name=".lqemu-static-fields.json",
                        entries=(("includes", "include/hw/registerfields.h"), ("includes", "include/lqemu/field.h")),
                        scope="register-field helpers/facade only in the Windows MCU development profile; not peripheral behavior or distribution approval")
        result["contract_test_sha256"] = hashlib.sha256(args.reference_test.read_bytes()).hexdigest()
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f"field acceptance rejected: {error}\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"register-field replacement verified: {result['differential_runs']} runs")
