#!/usr/bin/env python3
"""Connect the owned rational clock to the prepared development TCG tree.
The reference binaries remain separate. SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"QEMU integration anchor is not unique: {old[:80]!r}")
    return text.replace(old, new, 1)


def project_vnext(source):
    source = once(source, "static void vnext_consume_c2a(void)", '#include "lqemu-rx-trace.inc"\n\nstatic void vnext_consume_c2a(void)')
    return once(source, "        if (event->kind == 2 && event->bytes >= 1 && vnext_chip->uart_rx)",
             "        if (event->kind == 2 && event->bytes >= 1) lq_trace_uart_rx(event->payload[0], event->bytes >= 2 ? event->payload[1] : 0);\n        if (event->kind == 2 && event->bytes >= 1 && vnext_chip->uart_rx)")


def project_clock_files(originals):
    """Return source/header overlays without touching the reference tree."""
    names = ("accel/tcg/icount-common.c", "include/sysemu/cpu-timers.h", "system/vnext_b.c")
    c = originals[names[0]]
    c = once(c, "void icount_start_warp_timer(void)", '#include "lqemu-warp-trace.inc"\n\nvoid icount_start_warp_timer(void)')
    c = once(c, "    if (deadline > 0) {", "    if (deadline > 0) {\n        lq_trace_warp(deadline);")
    c = once(c, "    /* VNEXT_B lockstep hold: the clock stays", """    /* A stopped vCPU is not a guest sleeping in WFI. During startup the
     * runstate may already be RUNNING before the host resumes the vCPU.
     * Advancing timers in that interval made host scheduling add 5 ms to boot.
     * Halted but resumed CPUs remain eligible for ordinary idle warping. */
    CPUState *warp_cpu;
    bool warp_has_resumed_cpu = false;
    CPU_FOREACH(warp_cpu) {
        if (!warp_cpu->stopped && !warp_cpu->stop) {
            warp_has_resumed_cpu = true;
            break;
        }
    }
    if (!warp_has_resumed_cpu) {
        return;
    }
    /* VNEXT_B lockstep hold: the clock stays""")
    c = once(c, "static double icount_cpu_ps_per_inst = 25000;\nstatic double icount_time_dilation = 1.0;\n", "")
    c = once(c, "double ps_per_inst = 25000;", "double ps_per_inst = 25000;\nstatic double icount_cpu_ps_per_inst = 25000;\nstatic double icount_time_dilation = 1.0;")
    c = once(c, "static bool icount_speculating;\n", "")
    c = once(c, "static double icount_global_ns;", "static double icount_global_ns;\nstatic bool icount_speculating;")
    c = once(c, "/* A vCPU on the timeline:", '#include "lqemu-rational-clock.inc"\n\n/* A vCPU on the timeline:')
    c = once(c, "static void icount_update_global_locked(void)\n{", "static void icount_update_global_locked(void)\n{\n    if (lq_icount_enabled()) { lq_icount_update_global(); return; }")
    c = once(c, "const double ns = (double)executed * ps_per_inst / 1000.0;\n        *icount_cpu_clock(cpu) += ns;",
             "const double ns = lq_icount_enabled() ? lq_icount_advance(cpu, executed) : (double)executed * ps_per_inst / 1000.0;\n        if (!lq_icount_enabled()) *icount_cpu_clock(cpu) += ns;")
    c = once(c, "*icount_cpu_clock(cpu) += (double)skip * ps_per_inst / 1000.0;",
             "if (lq_icount_enabled()) lq_icount_advance(cpu, skip);\n        else *icount_cpu_clock(cpu) += (double)skip * ps_per_inst / 1000.0;")
    c = once(c, "mark->clock = *icount_cpu_clock(cpu);", "mark->clock = *icount_cpu_clock(cpu);\n    if (lq_icount_enabled()) mark->rational_clock = lq_clock_read(lq_cpu_clock_storage(cpu));")
    c = once(c, "*icount_cpu_clock(cpu) = mark->clock;", "if (lq_icount_enabled()) lq_cpu_clock_store(cpu, &mark->rational_clock);\n    else *icount_cpu_clock(cpu) = mark->clock;")
    c = once(c, "int64_t icount_cpu_budget(CPUState *cpu, int64_t deadline_ns)\n{", "int64_t icount_cpu_budget(CPUState *cpu, int64_t deadline_ns)\n{\n    if (lq_icount_enabled()) return lq_icount_cpu_budget(cpu, deadline_ns);")
    c = once(c, "const double own = icount_cpu_ns[cpu->cpu_index];", "if (lq_icount_enabled()) return lq_icount_cpu_waits(cpu);\n    const double own = icount_cpu_ns[cpu->cpu_index];")
    c = once(c, "time_ns = qatomic_read_i64(&timers_state.qemu_icount_bias) + (int64_t)icount_global_ns;",
             "time_ns = qatomic_read_i64(&timers_state.qemu_icount_bias) +\n                  (lq_icount_enabled() ? lq_icount_ns(NULL, 0) : (int64_t)icount_global_ns);")
    c = once(c, "icount_get_raw_locked(); /* accounts what the running vCPU has executed so far */",
             "icount_get_raw_locked(); /* accounts what the running vCPU has executed so far */\n    if (lq_icount_enabled()) return qatomic_read_i64(&timers_state.qemu_icount_bias) + lq_icount_ns(cpu && cpu->running ? cpu : NULL, 0);")
    c = once(c, "const double ns = *icount_cpu_clock(cpu) + (double)icount_get_executed(cpu) * ps_per_inst / 1000.0;",
             "if (lq_icount_enabled()) return qatomic_read_i64(&timers_state.qemu_icount_bias) + lq_icount_ns(cpu, icount_get_executed(cpu));\n    const double ns = *icount_cpu_clock(cpu) + (double)icount_get_executed(cpu) * ps_per_inst / 1000.0;")
    c = once(c, "int64_t icount_cpu_insns_until(CPUState *cpu, int64_t ns)\n{", "int64_t icount_cpu_insns_until(CPUState *cpu, int64_t ns)\n{\n    if (lq_icount_enabled()) return lq_icount_before(cpu, ns);")
    c = once(c, "int64_t icount_to_ns(int64_t icount)\n{", "int64_t icount_to_ns(int64_t icount)\n{\n    if (lq_icount_enabled()) return lq_icount_counter_ns(icount);")
    c = once(c, "int64_t icount_round(int64_t count)\n{", "int64_t icount_round(int64_t count)\n{\n    if (lq_icount_enabled()) return lq_icount_round_ns(count);")
    c = once(c, "void icount_set_ps_per_inst(double ps)\n{", "void icount_set_ps_per_inst(double ps)\n{\n    if (lq_icount_requested() && ps > 0) { lq_icount_set_rate(ps, 0); return; }")
    c = once(c, "void icount_set_time_dilation(double dilation)\n{", "void icount_set_time_dilation(double dilation)\n{\n    if (lq_icount_requested() && dilation >= 1.0) { lq_icount_set_rate(0, dilation); return; }")
    c = once(c, "        ps_per_inst = m_arena->ps_per_inst;", "        if (lq_icount_requested()) icount_set_ps_per_inst(m_arena->ps_per_inst);\n        else ps_per_inst = m_arena->ps_per_inst;")
    h = once(originals[names[1]], '#include "qemu/timer.h"', '#include "qemu/timer.h"\n#include "lqemu/time.h"')
    h = once(h, "    double clock;\n    int64_t left;", "    double clock;\n    LqClock rational_clock;\n    int64_t left;")
    v = project_vnext(originals[names[2]])
    sources = [ROOT / "engine/core/src/time.c", ROOT / "engine/core/include/lqemu/time.h", Path(__file__).with_name("icount-rational.inc"), Path(__file__).with_name("rx-trace.inc")]
    payloads = {names[0]: c.encode("utf-8"), names[1]: h.encode("utf-8"), names[2]: v.encode("utf-8"), "include/lqemu/time.h": sources[1].read_bytes(),
                "system/lqemu-rx-trace.inc": sources[3].read_bytes(),
                "accel/tcg/lqemu-rational-clock.inc": sources[0].read_bytes() + b"\n" + sources[2].read_bytes()}
    warp_source = Path(__file__).with_name("warp-trace.inc")
    sources.append(warp_source)
    payloads["accel/tcg/lqemu-warp-trace.inc"] = warp_source.read_bytes()
    return payloads, sources


def stage(target):
    target = target.resolve()
    names = ("accel/tcg/icount-common.c", "include/sysemu/cpu-timers.h", "system/vnext_b.c")
    originals = {}
    for name in names:
        originals[name] = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"],
                                         check=True, capture_output=True).stdout.decode("utf-8").replace("\r\n", "\n")
    payloads, sources = project_clock_files(originals)
    marker = target / ".lqemu-rational-clock.json"
    prior = json.loads(marker.read_text(encoding="utf-8")) if marker.exists() else {}
    for name, payload in payloads.items():
        p = target / name
        if not p.exists():
            continue
        digest = hashlib.sha256(p.read_bytes()).hexdigest()
        baseline = originals.get(name)
        untouched = baseline is not None and p.read_text(encoding="utf-8") == baseline
        if not untouched and digest not in (prior.get("outputs", {}).get(name), hashlib.sha256(payload).hexdigest()):
            raise ValueError(f"unrecorded changes in {name}")
    for name, payload in payloads.items():
        p = target / name
        p.parent.mkdir(parents=True, exist_ok=True)
        if not p.exists() or p.read_bytes() != payload:
            p.write_bytes(payload)
    marker.write_text(json.dumps({"mode": "experimental rational TCG clock", "activation": "LASECSIMUL_LQEMU_CLOCK=rational",
                                 "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in sources},
                                 "outputs": {name: hashlib.sha256(payload).hexdigest() for name, payload in payloads.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    args = parser.parse_args()
    stage(args.qemu_worktree)
