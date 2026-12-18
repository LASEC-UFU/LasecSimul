#!/usr/bin/env python3
"""Stage owned register-field operations and the MCU declaration facade.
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
    inputs = [ROOT / "engine/core/include/lqemu/field.h", ROOT / "engine/integration/qemu-static/include/hw/registerfields.h"]
    # Preserve the compatible bitops include relied on by existing callers.
    outputs = {"include/lqemu/field.h": inputs[0].read_bytes(),
               "include/hw/registerfields.h": b'#include "qemu/bitops.h"\n' + inputs[1].read_bytes()}
    marker = target / ".lqemu-static-fields.json"
    prior = json.loads(marker.read_text(encoding="utf-8")) if marker.exists() else {}
    for name, payload in outputs.items():
        p = target / name
        if not p.exists():
            continue
        original = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], capture_output=True)
        current = p.read_bytes()
        unchanged = original.returncode == 0 and current.replace(b"\r\n", b"\n") == original.stdout.replace(b"\r\n", b"\n")
        digest = hashlib.sha256(current).hexdigest()
        if not unchanged and digest not in (prior.get("outputs", {}).get(name), hashlib.sha256(payload).hexdigest()):
            raise ValueError(f"unrecorded changes in {name}; refusing to overwrite")
    for name, payload in outputs.items():
        p = target / name
        p.parent.mkdir(parents=True, exist_ok=True)
        if not p.exists() or p.read_bytes() != payload:
            p.write_bytes(payload)
    head = subprocess.run(["git", "-C", str(target), "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip()
    marker.write_text(json.dumps({"upstream_commit": head, "scope": "register-field operations and declarations only",
                                 "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
                                 "outputs": {name: hashlib.sha256(payload).hexdigest() for name, payload in outputs.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
