#!/usr/bin/env python3
"""Exclude HMP command sources/tables and its GDB console from the MCU profile.
Compose after the memory/lifecycle bridge. SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
from stage_mmio import payloads_mmio
from stage_fiber_exit import once

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent


def between(text, start, end, replacement=""):
    if text.count(start) != 1 or text.count(end) != 1: raise ValueError(f"nonunique no-HMP boundary: {start}")
    begin = text.index(start)
    finish = text.index(end, begin)
    return text[:begin] + replacement + text[finish:]


def payloads_no_hmp(target):
    target = target.resolve()
    original, outputs, inputs = payloads_mmio(target)
    def upstream(name):
        text = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], check=True, capture_output=True).stdout.decode().replace("\r\n", "\n")
        original[name] = text
        return text
    removed = []
    # Remove the entire dedicated HMP translation units from their source sets.
    tracked = subprocess.run(["git", "-C", str(target), "ls-tree", "-r", "--name-only", "HEAD"], check=True, capture_output=True, text=True).stdout.splitlines()
    for name in sorted(n for n in tracked if n.endswith("meson.build")):
        path = target / name
        # Inspect the upstream source, not a previously stripped file: staging
        # must produce the same manifest and outputs on every invocation.
        text = upstream(name)
        names = re.findall(r"'([^']*hmp[^']*\.c)'", text)
        if not names: continue
        for filename in names:
            removed.append((path.parent.relative_to(target) / filename).as_posix())
            text = re.sub(r"'" + re.escape(filename) + r"'\s*,?", "", text)
        outputs[name] = text.encode()
    if len(removed) < 20: raise ValueError("HMP source exclusion incomplete")
    monitor_meson = outputs["monitor/meson.build"].decode()
    monitor_meson += "\nsystem_ss.add(files('lqemu-no-hmp.c'))\nspecific_ss.add(when: 'CONFIG_SYSTEM_ONLY', if_true: files('lqemu-monitor-cpu.c'))\n"
    outputs["monitor/meson.build"] = monitor_meson.encode()
    qmp = upstream("monitor/qmp-cmds.c")
    qmp = between(qmp, "char *qmp_human_monitor_command(", "static void __attribute__((__constructor__)) monitor_init_qmp_commands")
    outputs["monitor/qmp-cmds.c"] = qmp.encode()
    tcg = upstream("accel/tcg/monitor.c")
    tcg = between(tcg, "static void hmp_tcg_register(void)", "type_init(hmp_tcg_register);", "")
    tcg = once(tcg, "type_init(hmp_tcg_register);", "/* No HMP registration in the MCU library profile. */")
    outputs["accel/tcg/monitor.c"] = tcg.encode()
    gdb = outputs["gdbstub/system.c"].decode()
    gdb = between(gdb, "static int gdb_monitor_write(", "static int gdb_chr_can_receive(")
    gdb = between(gdb, "        /* Initialize a monitor terminal for gdb */", "    } else {\n        qemu_chr_fe_deinit", "        mon_chr = NULL; /* GDB execution/memory support has no HMP terminal. */\n")
    gdb = between(gdb, "static void register_types(void)", "/* Tell the remote gdb that the process has exited.  */")
    gdb = between(gdb, "void gdb_handle_query_rcmd(", "/*\n * Execution state helpers", "void gdb_handle_query_rcmd(GArray *params, void *ctx)\n{\n    gdb_put_packet(\"\"); /* Unsupported RSP monitor command; debugging remains available. */\n}\n\n")
    outputs["gdbstub/system.c"] = gdb.encode()
    copies = {"monitor/lqemu-no-hmp.c": HERE / "no-hmp.c", "monitor/lqemu-monitor-cpu.c": HERE / "monitor-cpu.c",
              "include/monitor/hmp.h": HERE / "include/monitor/hmp.h"}
    for name, source in copies.items():
        if name == "include/monitor/hmp.h": upstream(name)
        inputs.append(source)
        outputs[name] = source.read_bytes()
    inputs.append(Path(__file__).resolve())
    return original, outputs, inputs, removed


def stage(target):
    target = target.resolve()
    original, outputs, inputs, removed = payloads_no_hmp(target)
    marker = target / ".lqemu-no-hmp.json"
    prior = [json.loads(p.read_text()) for p in (marker, target / ".lqemu-owned-mmio.json") if p.exists()]
    digest = lambda b: hashlib.sha256(b).hexdigest()
    for name, data in outputs.items():
        path = target / name
        if not path.exists(): continue
        current = path.read_bytes()
        unchanged = name in original and current.replace(b"\r\n", b"\n") == original[name].encode()
        if not unchanged and digest(current) not in [p.get("outputs", {}).get(name) for p in prior] + [digest(data)]:
            raise ValueError(f"unrecorded changes in {name}")
    for name, data in outputs.items():
        path = target / name
        path.parent.mkdir(parents=True, exist_ok=True)
        if not path.exists() or path.read_bytes() != data: path.write_bytes(data)
    marker.write_text(json.dumps({"scope": "no interactive HMP/parser/command units; QMP, migration, block and mixed-source helpers remain",
        "removed_sources": sorted(removed), "sources": {p.relative_to(ROOT).as_posix(): digest(p.read_bytes()) for p in inputs},
        "outputs": {name: digest(data) for name, data in outputs.items()}}, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
