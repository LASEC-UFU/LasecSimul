#!/usr/bin/env python3
"""Verify compiled diagnostic replacement, original contracts and firmware equality.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
from verify_notify import verify
ROOT = Path(__file__).resolve().parents[3]
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "inventory", "dll", "differential", "contracts", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    report = json.loads(args.contracts.read_text())
    fixture = ROOT / "engine/integration/qemu-static/hexdump-test.c"
    if not report["passed"] or report["fixtureSha256"] != sha(fixture): raise ValueError("stale/failed diagnostic contracts")
    original = subprocess.run(["git", "-C", str(args.source), "show", "HEAD:util/hexdump.c"], check=True, capture_output=True).stdout
    expected = {"reference": hashlib.sha256(original).hexdigest(), "candidate": sha(ROOT / "engine/integration/qemu-static/hexdump.c")}
    for name, digest in expected.items():
        run = report["runs"][name]
        match = re.fullmatch(r"hexdump: (\d+) checks passed\s*", run["output"])
        if not run["passed"] or run["sourceSha256"] != digest or not match or int(match[1]) != 502178:
            raise ValueError("diagnostic contract source or coverage mismatch")
    result = verify(args.inventory, args.source, args.dll, args.differential,
        manifest_name=".lqemu-static-hexdump.json", entries=(("sources", "util/hexdump.c"),),
        scope="diagnostic formatting replacement only; remaining incompatible sources/headers and full LQEMU acceptance pending")
    if result["replacements"]["util/hexdump.c"]["sha256"] != expected["candidate"]: raise ValueError("compiled implementation differs")
    result["contractsSha256"] = sha(args.contracts)
    result["contractChecksPerVersion"] = 502178
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n")
    print("hexdump verified: original/candidate contracts and 56 firmware runs")
