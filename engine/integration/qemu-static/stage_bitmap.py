#!/usr/bin/env python3
"""Stage the owned word-bitset implementation and host spin hint.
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
    files = [ROOT / "engine/core/src/bitmap.c", ROOT / "engine/core/include/lqemu/bitmap.h",
             ROOT / "engine/integration/qemu-static/bitmap.c", ROOT / "engine/integration/qemu-static/include/qemu/processor.h"]
    outputs = {"util/bitmap.c": b'#include "qemu/osdep.h"\n' + files[0].read_bytes() + b"\n" + files[2].read_bytes(),
               "include/lqemu/bitmap.h": files[1].read_bytes(), "include/qemu/processor.h": files[3].read_bytes()}
    marker = target / ".lqemu-static-bitmap.json"
    prior = json.loads(marker.read_text(encoding="utf-8")) if marker.exists() else {}
    for name, payload in outputs.items():
        installed = target / name
        if not installed.exists():
            continue
        original = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], capture_output=True)
        current = installed.read_bytes()
        digest = hashlib.sha256(current).hexdigest()
        unchanged = original.returncode == 0 and current.replace(b"\r\n", b"\n") == original.stdout.replace(b"\r\n", b"\n")
        if not unchanged and digest not in (prior.get("outputs", {}).get(name), hashlib.sha256(payload).hexdigest()):
            raise ValueError(f"unrecorded changes in {name}; refusing to overwrite")
    for name, payload in outputs.items():
        installed = target / name
        installed.parent.mkdir(parents=True, exist_ok=True)
        if not installed.exists() or installed.read_bytes() != payload:
            installed.write_bytes(payload)
    head = subprocess.run(["git", "-C", str(target), "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip()
    marker.write_text(json.dumps({"upstream_commit": head, "scope": "owned bitsets and host spin hint",
                                 "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in files},
                                 "outputs": {name: hashlib.sha256(payload).hexdigest() for name, payload in outputs.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
