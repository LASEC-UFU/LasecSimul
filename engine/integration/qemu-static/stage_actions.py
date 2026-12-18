#!/usr/bin/env python3
"""Stage independently implemented MCU action selection and declarations.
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
    inputs = {"system/runstate-action.c": ROOT / "engine/integration/qemu-static/runstate-action.c",
              "include/sysemu/runstate-action.h": ROOT / "engine/integration/qemu-static/include/sysemu/runstate-action.h"}
    outputs = {name: path.read_bytes() for name, path in inputs.items()}
    marker = target / ".lqemu-static-actions.json"
    prior = json.loads(marker.read_text(encoding="utf-8")) if marker.exists() else {}
    for name, payload in outputs.items():
        current = (target / name).read_bytes()
        original = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], check=True, capture_output=True).stdout
        if current.replace(b"\r\n", b"\n") != original.replace(b"\r\n", b"\n") and hashlib.sha256(current).hexdigest() not in (prior.get("outputs", {}).get(name), hashlib.sha256(payload).hexdigest()):
            raise ValueError(f"unrecorded changes in {name}")
    for name, payload in outputs.items():
        p = target / name
        if p.read_bytes() != payload: p.write_bytes(payload)
    head = subprocess.run(["git", "-C", str(target), "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip()
    marker.write_text(json.dumps({"upstream_commit": head, "scope": "MCU lifecycle action selection only; not resource teardown",
                                 "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs.values()},
                                 "outputs": {name: hashlib.sha256(data).hexdigest() for name, data in outputs.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
