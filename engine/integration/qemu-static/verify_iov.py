#!/usr/bin/env python3
"""Verify the IOV replacement in the tested Windows MCU profile only.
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
        if not contracts["passed"] or not contracts.get("native_streams", {}).get("passed") or not contracts.get("qemu_unit", {}).get("passed"):
            raise ValueError("IOV contract, native stream or QEMU unit tests have not passed")
        for name, digest in contracts["sources"].items():
            if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest:
                raise ValueError(f"IOV contract test is stale: {name}")
        result = verify(args.inventory, args.source, args.dll, args.differential,
                        manifest_name=".lqemu-static-iov.json",
                        entries=(("sources", "util/iov.c"), ("includes", "include/qemu/iov.h")),
                        scope="IOV replacement in the Windows MCU development profile; not POSIX, datagram or distribution approval")
        result["contract_test_sha256"] = hashlib.sha256(args.reference_test.read_bytes()).hexdigest()
        result["known_reference_difference"] = contracts["known_reference_difference"]
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f"IOV acceptance rejected: {error}\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"IOV replacement verified: {result['differential_runs']} runs")
