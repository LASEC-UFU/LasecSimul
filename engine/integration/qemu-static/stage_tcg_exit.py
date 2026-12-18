#!/usr/bin/env python3
"""Compose RCU drain with experimental Windows TCG code-cache release.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
from stage_rcu_exit import payloads_rcu
from stage_fiber_exit import once
ROOT = Path(__file__).resolve().parents[3]


def payloads_tcg(target):
    target = target.resolve()
    original, outputs, inputs = payloads_rcu(target)
    own = [ROOT / "engine/integration/qemu-static" / p for p in
           ("include/lqemu/tcg-lifecycle.h", "tcg-jit-exit.inc", "tcg-region-exit.inc")]
    for name in ("tcg/tcg.c", "tcg/region.c", "accel/tcg/tb-maint.c"):
        original[name] = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], check=True, capture_output=True).stdout.decode().replace("\r\n", "\n")
    jit = once(original["tcg/tcg.c"], '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "lqemu/tcg-lifecycle.h"')
    outputs["tcg/tcg.c"] = jit.encode() + b'\n#include "lqemu-tcg-jit-exit.inc"\n'
    region = once(original["tcg/region.c"], '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "lqemu/tcg-lifecycle.h"')
    region = once(region, "static struct tcg_region_state region;", "static struct tcg_region_state region;\nstatic size_t lq_tcg_allocation_bytes;")
    start = region.index("#elif defined(_WIN32)")
    end = region.index("#else\nstatic int alloc_code_gen_buffer_anon", start)
    window = once(region[start:end], "    region.total_size = size;", "    region.total_size = size;\n    lq_tcg_allocation_bytes = size;")
    region = region[:start] + window + region[end:]
    outputs["tcg/region.c"] = region.encode() + b'\n#include "lqemu-tcg-region-exit.inc"\n'
    maintenance = once(original["accel/tcg/tb-maint.c"], '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "qemu/main-loop.h"\n#include "lqemu/tcg-lifecycle.h"')
    maintenance += """
/* Called only with all vCPUs quiescent and before the final RCU drain. */
void lqemu_tcg_prepare_release(void)
{
    bool locked = bql_locked();
    if (!locked) bql_lock();
    do_tb_flush(first_cpu, RUN_ON_CPU_HOST_INT(qatomic_read(&tb_ctx.tb_flush_count)));
    if (!locked) bql_unlock();
}
"""
    outputs["accel/tcg/tb-maint.c"] = maintenance.encode()
    dll = once(outputs["system/lqemu-dll.c"].decode(), '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "lqemu/tcg-lifecycle.h"')
    dll = once(dll, "int result = lqemu_rcu_stop_callbacks();", "int result = lqemu_rcu_stop_callbacks_prepared(lqemu_tcg_release_requested() ? lqemu_tcg_prepare_release : NULL);\n        if (result == 1 && lqemu_tcg_release_requested()) lqemu_tcg_release_code();")
    outputs["system/lqemu-dll.c"] = dll.encode()
    outputs["include/lqemu/tcg-lifecycle.h"] = own[0].read_bytes()
    outputs["tcg/lqemu-tcg-jit-exit.inc"] = own[1].read_bytes()
    outputs["tcg/lqemu-tcg-region-exit.inc"] = own[2].read_bytes()
    inputs += own + [Path(__file__).resolve()]
    return original, outputs, inputs


def stage(target):
    target = target.resolve()
    original, outputs, inputs = payloads_tcg(target)
    marker = target / ".lqemu-tcg-exit.json"
    previous = [json.loads(p.read_text(encoding="utf-8")) for p in
                (marker, target / ".lqemu-rcu-exit.json", target / ".lqemu-fiber-exit.json") if p.exists()]
    for name, data in outputs.items():
        p = target / name
        if not p.exists(): continue
        digest = hashlib.sha256(p.read_bytes()).hexdigest()
        unchanged = name in original and p.read_text(encoding="utf-8") == original[name]
        if not unchanged and digest not in [item.get("outputs", {}).get(name) for item in previous] + [hashlib.sha256(data).hexdigest()]:
            raise ValueError(f"unrecorded changes in {name}")
    for name, data in outputs.items():
        p = target / name; p.parent.mkdir(parents=True, exist_ok=True)
        if not p.exists() or p.read_bytes() != data: p.write_bytes(data)
    marker.write_text(json.dumps({"scope": "experimental executable TCG cache release only; not full device/module teardown", "activation": "LASECSIMUL_LQEMU_RCU_STOP=1 and LASECSIMUL_LQEMU_TCG_RELEASE=1",
                                 "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
                                 "outputs": {name: hashlib.sha256(data).hexdigest() for name, data in outputs.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
