#!/usr/bin/env python3
"""Stage independently implemented Windows host readiness adapter.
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
    inputs = {"util/aio-win32.c": ROOT / "engine/integration/qemu-static/aio-win32.c",
              "include/block/aio.h": ROOT / "engine/integration/qemu-static/include/block/aio.h"}
    outputs = {name: path.read_bytes() for name, path in inputs.items()}
    runtime = "util/oslib-win32.c"
    original_runtime = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{runtime}"], check=True, capture_output=True).stdout
    anchor = b"SetHandleInformation((HANDLE)s, flags, flags)"
    if original_runtime.count(anchor) != 1: raise ValueError("socket-close restoration anchor changed")
    outputs[runtime] = original_runtime.replace(anchor, b"SetHandleInformation((HANDLE)s, HANDLE_FLAG_PROTECT_FROM_CLOSE, flags)")
    marker = target / ".lqemu-static-aio-win32.json"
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
    marker.write_text(json.dumps({"upstream_commit": head, "scope": "Windows readiness and context-header replacement; async/BH infrastructure remain",
                                 "platform": "Windows only; owned context layout requires recompiling every consumer",
                                 "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in [*inputs.values(), Path(__file__).resolve()]},
                                 "outputs": {name: hashlib.sha256(data).hexdigest() for name, data in outputs.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
