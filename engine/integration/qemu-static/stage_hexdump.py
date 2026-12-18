#!/usr/bin/env python3
"""Install independent diagnostic formatting without altering the reference tree.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]
sha = lambda b: hashlib.sha256(b).hexdigest()

def stage(target):
    source = Path(__file__).with_name("hexdump.c")
    payload = source.read_bytes()
    name = "util/hexdump.c"
    marker = target / ".lqemu-static-hexdump.json"
    prior = json.loads(marker.read_text()) if marker.exists() else {}
    current = (target / name).read_bytes()
    original = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], check=True, capture_output=True).stdout
    if current.replace(b"\r\n", b"\n") != original.replace(b"\r\n", b"\n") and sha(current) not in (sha(payload), prior.get("outputs", {}).get(name)):
        raise ValueError("unrecorded changes in util/hexdump.c")
    if current != payload: (target / name).write_bytes(payload)
    marker.write_text(json.dumps({"scope": "diagnostic hexadecimal/ASCII formatting only",
        "upstream_commit": subprocess.run(["git", "-C", str(target), "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip(),
        "sources": {source.relative_to(ROOT).as_posix(): sha(payload)}, "outputs": {name: sha(payload)}}, indent=2) + "\n")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree.resolve())
