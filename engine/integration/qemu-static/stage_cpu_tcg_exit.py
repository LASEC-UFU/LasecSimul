#!/usr/bin/env python3
"""Compose cache/RCU exit with CPU-owned TCG table retirement.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
from stage_tcg_exit import payloads_tcg
from stage_fiber_exit import once
ROOT = Path(__file__).resolve().parents[3]


def payloads_cpu(target):
    target = target.resolve()
    original, outputs, inputs = payloads_tcg(target)
    name = "accel/tcg/cpu-exec.c"
    original[name] = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], check=True, capture_output=True).stdout.decode().replace("\r\n", "\n")
    cpu = once(original[name], '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "lqemu/tcg-lifecycle.h"')
    cpu = once(cpu, "void tcg_exec_unrealizefn(CPUState *cpu)\n{", "void tcg_exec_unrealizefn(CPUState *cpu)\n{\n    /* May already have been retired by the quiescent library shutdown. */\n    CPUJumpCache *cache = cpu->tb_jmp_cache;\n    if (!cache) return;")
    cpu = once(cpu, "    call_rcu(cpu->tb_jmp_cache, tb_jmp_cache_free, rcu);", "    cpu->tb_jmp_cache = NULL;\n    call_rcu(cache, tb_jmp_cache_free, rcu);")
    own = ROOT / "engine/integration/qemu-static/tcg-cpu-exit.inc"
    outputs[name] = cpu.encode() + b'\n#include "lqemu-tcg-cpu-exit.inc"\n'
    outputs["accel/tcg/lqemu-tcg-cpu-exit.inc"] = own.read_bytes()
    header = outputs["include/lqemu/tcg-lifecycle.h"].decode()
    header = once(header, "#endif", "size_t lqemu_tcg_release_cpu_resources(void);\n#endif")
    outputs["include/lqemu/tcg-lifecycle.h"] = header.encode()
    maintenance = outputs["accel/tcg/tb-maint.c"].decode()
    maintenance = once(maintenance, "    do_tb_flush(first_cpu, RUN_ON_CPU_HOST_INT(qatomic_read(&tb_ctx.tb_flush_count)));", "    do_tb_flush(first_cpu, RUN_ON_CPU_HOST_INT(qatomic_read(&tb_ctx.tb_flush_count)));\n    lqemu_tcg_release_cpu_resources();")
    outputs["accel/tcg/tb-maint.c"] = maintenance.encode()
    inputs += [own, Path(__file__).resolve()]
    return original, outputs, inputs


def stage(target):
    target = target.resolve()
    original, outputs, inputs = payloads_cpu(target)
    marker = target / ".lqemu-cpu-tcg-exit.json"
    previous = [json.loads(p.read_text(encoding="utf-8")) for p in
                (marker, target / ".lqemu-tcg-exit.json", target / ".lqemu-rcu-exit.json", target / ".lqemu-fiber-exit.json") if p.exists()]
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
    marker.write_text(json.dumps({"scope": "experimental CPU TCG/TLB retirement plus cache release; CPU/context/RAM/module ownership not complete",
                                 "activation": "LASECSIMUL_LQEMU_CPU_TCG_RELEASE=1 with RCU_STOP=1 and TCG_RELEASE=1",
                                 "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
                                 "outputs": {name: hashlib.sha256(data).hexdigest() for name, data in outputs.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
