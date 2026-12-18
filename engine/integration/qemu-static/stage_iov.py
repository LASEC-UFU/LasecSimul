#!/usr/bin/env python3
"""Install the independently implemented static MCU IOV interface.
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
    inputs = {"util/iov.c": ROOT / "engine/integration/qemu-static/iov.c",
              "include/qemu/iov.h": ROOT / "engine/integration/qemu-static/include/qemu/iov.h"}
    outputs = {name: p.read_bytes() for name, p in inputs.items()}
    marker = target / ".lqemu-static-iov.json"
    prior = json.loads(marker.read_text(encoding="utf-8")) if marker.exists() else {}
    for name, payload in outputs.items():
        current = (target / name).read_bytes()
        original = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], check=True, capture_output=True).stdout
        digest = hashlib.sha256(current).hexdigest()
        if current.replace(b"\r\n", b"\n") != original.replace(b"\r\n", b"\n") and digest not in (
                prior.get("outputs", {}).get(name), hashlib.sha256(payload).hexdigest()):
            raise ValueError(f"unrecorded changes in {name}; refusing to overwrite")
    for name, payload in outputs.items():
        installed = target / name
        if installed.read_bytes() != payload:
            installed.write_bytes(payload)
    head = subprocess.run(["git", "-C", str(target), "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip()
    marker.write_text(json.dumps({"upstream_commit": head, "scope": "static MCU IOV interface",
                                 "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs.values()},
                                 "outputs": {name: hashlib.sha256(payload).hexdigest() for name, payload in outputs.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
