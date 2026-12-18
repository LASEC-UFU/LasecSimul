#!/usr/bin/env python3
"""Add cooperative fiber unwinding; keep the reference tree/binaries intact.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def once(text, old, new):
    if text.count(old) != 1: raise ValueError(f"fiber integration anchor not unique: {old[:90]!r}")
    return text.replace(old, new, 1)


def payloads(target):
    target = target.resolve()
    names = ("accel/tcg/tcg-accel-ops-rr.c", "system/lqemu-dll.c", "include/lasecsimul/lqemu_inproc.h")
    original = {name: subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], check=True, capture_output=True).stdout.decode().replace("\r\n", "\n") for name in names}
    c = original[names[0]]
    c = once(c, "static CPUState *rr_fiber_cpu;", "static CPUState *rr_fiber_cpu;\nstatic bool rr_fiber_exit_requested;\n\nvoid lqemu_inproc_vcpu_prepare_stop(void)\n{\n    /* Host owns the suspended fiber and holds its drive mutex. */\n    assert(lqemu_inproc_fiber_mode());\n    qatomic_set(&rr_fiber_exit_requested, true);\n}\n")
    c = once(c, "    while (all_cpu_threads_idle()) {", "    while (all_cpu_threads_idle()) {\n        if (qatomic_read(&rr_fiber_exit_requested)) return;")
    c = once(c, "    vnext_b_lockstep_awake();", "    if (qatomic_read(&rr_fiber_exit_requested)) return;\n    vnext_b_lockstep_awake();")
    c = once(c, "    while (first_cpu->stopped) {", "    while (first_cpu->stopped && !qatomic_read(&rr_fiber_exit_requested)) {")
    c = once(c, "    rr_start_kick_timer();\n\n    cpu = first_cpu;", "    if (qatomic_read(&rr_fiber_exit_requested)) goto fiber_done;\n    rr_start_kick_timer();\n\n    cpu = first_cpu;")
    c = once(c, "    while (1) {\n#ifdef _WIN32", "    while (!qatomic_read(&rr_fiber_exit_requested)) {\n#ifdef _WIN32")
    c = once(c, "        rr_wait_io_event();\n        rr_deal_with_unplugged_cpus();", "        rr_wait_io_event();\n        if (qatomic_read(&rr_fiber_exit_requested)) break;\n        rr_deal_with_unplugged_cpus();")
    c = once(c, "    g_assert_not_reached();\n}", """fiber_done:
    assert(lqemu_inproc_fiber_mode());
    rr_stop_kick_timer();
    qatomic_set(&rr_current_cpu, NULL);
    qatomic_set(&rr_fiber_cpu, NULL);
    rcu_remove_force_rcu_notifier(&force_rcu);
    rcu_unregister_thread();
    current_cpu = NULL;
    bql_unlock();
    fprintf(stderr, "[LQEMU] vcpu fiber exited; RCU reader detached\\n");
    return NULL;
}""")
    dll = original[names[1]] + "\nLQEMU_EXPORT void lqemu_vcpu_prepare_stop(void)\n{\n    lqemu_inproc_vcpu_prepare_stop();\n}\n"
    h = once(original[names[2]], "void lqemu_inproc_vcpu_main(void *arg);", "void lqemu_inproc_vcpu_main(void *arg);\n/* Cooperatively exit on the next host resume, before main-loop shutdown. */\nvoid lqemu_inproc_vcpu_prepare_stop(void);")
    h = h.replace("The fiber entry: runs the vCPU loop on the host thread, giving the turn back where it would sleep. Never returns.", "The fiber entry: runs on the host thread; returns after cooperative stop.")
    outputs = {names[0]: c.encode(), names[1]: dll.encode(), names[2]: h.encode()}
    return original, outputs


def stage(target):
    target = target.resolve()
    original, outputs = payloads(target)
    marker = target / ".lqemu-fiber-exit.json"
    prior = json.loads(marker.read_text(encoding="utf-8")) if marker.exists() else {}
    for name, payload in outputs.items():
        p = target / name; current = p.read_bytes()
        if p.read_text(encoding="utf-8") != original[name] and hashlib.sha256(current).hexdigest() not in (prior.get("outputs", {}).get(name), hashlib.sha256(payload).hexdigest()):
            raise ValueError(f"unrecorded changes in {name}")
    for name, payload in outputs.items():
        p = target / name
        if p.read_bytes() != payload: p.write_bytes(payload)
    marker.write_text(json.dumps({"scope": "cooperative owner-thread vCPU fiber exit only; not full DLL teardown",
                                 "upstream_commit": subprocess.run(["git", "-C", str(target), "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip(),
                                 "sources": {"engine/integration/qemu-static/stage_fiber_exit.py": hashlib.sha256(Path(__file__).read_bytes()).hexdigest()},
                                 "outputs": {name: hashlib.sha256(payload).hexdigest() for name, payload in outputs.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
