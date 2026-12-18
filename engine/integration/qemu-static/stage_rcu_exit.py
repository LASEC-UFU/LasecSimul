#!/usr/bin/env python3
"""Compose cooperative fiber exit with experimental RCU callback draining.
Existing RCU sources retain their upstream notices. No module-unload approval.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
from stage_fiber_exit import payloads, once
ROOT = Path(__file__).resolve().parents[3]


def payloads_rcu(target):
    target = target.resolve()
    original, outputs = payloads(target)
    name = "util/rcu.c"
    rcu = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], check=True, capture_output=True).stdout.decode().replace("\r\n", "\n")
    original[name] = rcu
    rcu = once(rcu, "static int in_drain_call_rcu;", """static int in_drain_call_rcu;
static __thread bool lq_rcu_registered;
static bool lq_rcu_stopping, lq_rcu_joined;
static struct rcu_reader_data *lq_rcu_callback_reader;
#if defined(LQEMU_LIBRARY) && defined(_WIN32)
static QemuThread lq_rcu_thread;
#endif
#include "lqemu/rcu-lifecycle.h"
""")
    rcu = once(rcu, "    rcu_register_thread();\n\n    for (;;) {", "    rcu_register_thread();\n    qatomic_set(&lq_rcu_callback_reader, get_ptr_rcu_reader());\n\n    for (;;) {")
    rcu = once(rcu, "        while (n == 0 || (n < RCU_CALL_MIN_SIZE && ++tries <= 5)) {", "        while (n == 0 || (n < RCU_CALL_MIN_SIZE && ++tries <= 5)) {\n            if (qatomic_read(&lq_rcu_stopping)) {\n                if (!n) goto lq_rcu_done;\n                break;\n            }")
    rcu = once(rcu, "#endif\n                    qemu_event_wait(&rcu_call_ready_event);", "#endif\n                    if (qatomic_read(&lq_rcu_stopping)) goto lq_rcu_done;\n                    qemu_event_wait(&rcu_call_ready_event);")
    rcu = once(rcu, "    abort();\n}\n\nvoid call_rcu1", "lq_rcu_done:\n    rcu_unregister_thread();\n    qatomic_set(&lq_rcu_callback_reader, NULL);\n    return NULL;\n}\n\nvoid call_rcu1")
    rcu = once(rcu, "    node->func = func;", "    /* A late producer after the experimental join is a lifecycle bug, not\n     * work that may be silently stranded in a queue without a consumer. */\n    assert(!qatomic_read(&lq_rcu_joined));\n    node->func = func;")
    rcu = once(rcu, "    assert(get_ptr_rcu_reader()->ctr == 0);", "    assert(!lq_rcu_registered && get_ptr_rcu_reader()->ctr == 0);")
    rcu = once(rcu, "    QLIST_INSERT_HEAD(&registry, get_ptr_rcu_reader(), node);", "    QLIST_INSERT_HEAD(&registry, get_ptr_rcu_reader(), node);\n    lq_rcu_registered = true;")
    rcu = once(rcu, "    QLIST_REMOVE(get_ptr_rcu_reader(), node);", "    assert(lq_rcu_registered && get_ptr_rcu_reader()->ctr == 0);\n    QLIST_REMOVE(get_ptr_rcu_reader(), node);\n    lq_rcu_registered = false;")
    rcu = once(rcu, "    QemuThread thread;", "#if !defined(LQEMU_LIBRARY) || !defined(_WIN32)\n    QemuThread thread;\n#endif")
    rcu = once(rcu, '    qemu_thread_create(&thread, "call_rcu", call_rcu_thread,\n                       NULL, QEMU_THREAD_DETACHED);', """#if defined(LQEMU_LIBRARY) && defined(_WIN32)
    qemu_thread_create(&lq_rcu_thread, "call_rcu", call_rcu_thread, NULL, QEMU_THREAD_JOINABLE);
#else
    qemu_thread_create(&thread, "call_rcu", call_rcu_thread, NULL, QEMU_THREAD_DETACHED);
#endif""")
    own = [ROOT / "engine/integration/qemu-static/rcu-lifecycle.inc", ROOT / "engine/integration/qemu-static/include/lqemu/rcu-lifecycle.h"]
    outputs[name] = rcu.encode() + b'\n#include "lqemu-rcu-lifecycle.inc"\n'
    outputs["util/lqemu-rcu-lifecycle.inc"] = own[0].read_bytes()
    outputs["include/lqemu/rcu-lifecycle.h"] = own[1].read_bytes()
    rr = outputs["accel/tcg/tcg-accel-ops-rr.c"].decode()
    rr = once(rr, "static CPUState *rr_fiber_cpu;", "static CPUState *rr_fiber_cpu;\nstatic bool lq_rcu_fiber_started;")
    rr = once(rr, "void lqemu_inproc_vcpu_main(void *arg)\n{", "void lqemu_inproc_vcpu_main(void *arg)\n{\n    qatomic_set(&lq_rcu_fiber_started, true);")
    rr += "\n/* Used only after the host stopped driving and the I/O main loop returned.\n * A never-started fiber owns no RCU reader and is quiescent as well. */\nbool lqemu_inproc_vcpu_exited(void)\n{\n    return lqemu_inproc_fiber_mode() &&\n           (!qatomic_read(&lq_rcu_fiber_started) ||\n            (qatomic_read(&rr_fiber_exit_requested) && !qatomic_read(&rr_fiber_cpu)));\n}\n"
    rr = once(rr, '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "lqemu/rcu-lifecycle.h"')
    outputs["accel/tcg/tcg-accel-ops-rr.c"] = rr.encode()
    dll = outputs["system/lqemu-dll.c"].decode()
    dll = once(dll, '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "lqemu/rcu-lifecycle.h"')
    dll = once(dll, "    int status;", "    int status;\n    /* The DLL constructor ran on LoadLibrary's caller, not this I/O thread. */\n    lqemu_rcu_attach_main();")
    dll = once(dll, "    lqemu_inproc_log_close();", "    if (lqemu_inproc_vcpu_exited()) {\n        int result = lqemu_rcu_stop_callbacks();\n        if (result < 0) fprintf(stderr, \"[LQEMU] RCU shutdown refused: foreign readers remain\\n\");\n    }\n    lqemu_rcu_detach_current();\n    lqemu_inproc_log_close();")
    dll = once(dll, "    lqemu_inproc_set_fiber_mode(on != 0);", "    /* Called on the same IPC thread that loaded this module. */\n    lqemu_rcu_detach_current();\n    lqemu_inproc_set_fiber_mode(on != 0);")
    outputs["system/lqemu-dll.c"] = dll.encode()
    own += [Path(__file__).resolve(), Path(__file__).with_name("stage_fiber_exit.py").resolve()]
    return original, outputs, own


def stage(target):
    target = target.resolve()
    original, outputs, own = payloads_rcu(target)
    marker = target / ".lqemu-rcu-exit.json"
    prior = json.loads(marker.read_text(encoding="utf-8")) if marker.exists() else {}
    fiber_marker = target / ".lqemu-fiber-exit.json"
    fiber = json.loads(fiber_marker.read_text(encoding="utf-8")) if fiber_marker.exists() else {}
    for name, data in outputs.items():
        path = target / name
        if not path.exists(): continue
        current = path.read_bytes(); digest = hashlib.sha256(current).hexdigest()
        unchanged = name in original and path.read_text(encoding="utf-8") == original[name]
        if not unchanged and digest not in (prior.get("outputs", {}).get(name), fiber.get("outputs", {}).get(name), hashlib.sha256(data).hexdigest()):
            raise ValueError(f"unrecorded changes in {name}")
    for name, data in outputs.items():
        path = target / name; path.parent.mkdir(parents=True, exist_ok=True)
        if not path.exists() or path.read_bytes() != data: path.write_bytes(data)
    marker.write_text(json.dumps({"scope": "experimental RCU reader ownership/callback drain and join only; not full teardown", "activation": "LASECSIMUL_LQEMU_RCU_STOP=1",
                                 "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in own},
                                 "outputs": {name: hashlib.sha256(data).hexdigest() for name, data in outputs.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
