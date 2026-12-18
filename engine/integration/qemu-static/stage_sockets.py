#!/usr/bin/env python3
"""Install independent Windows socket/address services in the MCU worktree.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]


def stage(target):
    target = target.resolve()
    source = Path(__file__).with_name("sockets.c")
    name = "util/qemu-sockets.c"
    payload = source.read_bytes()
    digest = lambda data: hashlib.sha256(data).hexdigest()
    marker = target / ".lqemu-static-sockets.json"
    prior = json.loads(marker.read_text()) if marker.exists() else {}
    current = (target / name).read_bytes()
    original = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], check=True, capture_output=True).stdout
    if current.replace(b"\r\n", b"\n") != original.replace(b"\r\n", b"\n") and digest(current) not in (digest(payload), prior.get("outputs", {}).get(name)):
        raise ValueError(f"unrecorded changes in {name}")
    if current != payload: (target / name).write_bytes(payload)
    commit = subprocess.run(["git", "-C", str(target), "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip()
    marker.write_text(json.dumps({"upstream_commit": commit,
        "scope": "Windows socket/address service replacement; legacy monitor lookup remains opaque and separately linked",
        "sources": {source.relative_to(ROOT).as_posix(): digest(payload)}, "outputs": {name: digest(payload)}}, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
