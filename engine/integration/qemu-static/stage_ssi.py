#!/usr/bin/env python3
"""Stage the owned synchronous SPI resolver and SSI compatibility facade.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
ROOT = Path(__file__).resolve().parents[3]


def stage(target, reference_contract_only=False):
    target = target.resolve()
    inputs = [ROOT / p for p in ("engine/signal/src/spi.c", "engine/signal/include/lqemu/spi.h",
                                 "engine/integration/qemu-static/ssi.c", "engine/integration/qemu-static/ssi-selftest.inc")]
    outputs = {"hw/ssi/ssi.c": b'#include "qemu/osdep.h"\n' + inputs[0].read_bytes() + b"\n" + inputs[2].read_bytes() + b'\n#include "lqemu-ssi-selftest.inc"\n',
               "include/lqemu/spi.h": inputs[1].read_bytes(), "hw/ssi/lqemu-ssi-selftest.inc": inputs[3].read_bytes()}
    if reference_contract_only:
        original = subprocess.run(["git", "-C", str(target), "show", "HEAD:hw/ssi/ssi.c"], check=True, capture_output=True).stdout
        outputs["hw/ssi/ssi.c"] = original + b'\n#include "lqemu-ssi-selftest.inc"\n'
    marker = target / ".lqemu-static-ssi.json"
    prior = json.loads(marker.read_text(encoding="utf-8")) if marker.exists() else {}
    for name, payload in outputs.items():
        path = target / name
        if not path.exists(): continue
        current = path.read_bytes()
        original = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], capture_output=True)
        unchanged = original.returncode == 0 and current.replace(b"\r\n", b"\n") == original.stdout.replace(b"\r\n", b"\n")
        if not unchanged and hashlib.sha256(current).hexdigest() not in (prior.get("outputs", {}).get(name), hashlib.sha256(payload).hexdigest()):
            raise ValueError(f"unrecorded changes in {name}")
    for name, payload in outputs.items():
        path = target / name; path.parent.mkdir(parents=True, exist_ok=True)
        if not path.exists() or path.read_bytes() != payload: path.write_bytes(payload)
    head = subprocess.run(["git", "-C", str(target), "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip()
    marker.write_text(json.dumps({"upstream_commit": head, "reference_contract_only": reference_contract_only, "scope": "synchronous SPI frame resolution/SSI facade",
                                 "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
                                 "outputs": {name: hashlib.sha256(data).hexdigest() for name, data in outputs.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    parser.add_argument("--reference-contract-only", action="store_true", help="test-only upstream source plus identical contract fixture; never accepted as replacement")
    args = parser.parse_args()
    stage(args.qemu_worktree, args.reference_contract_only)
