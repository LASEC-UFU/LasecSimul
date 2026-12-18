#!/usr/bin/env python3
"""Exclude block-backed snapshot persistence and asynchronous snapshot jobs.
Apply after stage_no_migration_transport. SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
from stage_no_hmp import between
from stage_fiber_exit import once
ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent

def payloads_no_snapshot(target):
    def upstream(name):
        return subprocess.run(["git", "-C", str(target), "show", "HEAD:" + name], check=True, capture_output=True).stdout.decode().replace("\r\n", "\n")
    meson = upstream("migration/meson.build")
    for name in ("migration-hmp-cmds.c", "exec.c", "fd.c", "socket.c", "file.c", "tls.c", "channel.c", "channel-block.c"):
        meson = once(meson, f"  '{name}',", "")
    meson += "\nsystem_ss.add(files('lqemu-no-migration-transport.c', 'lqemu-no-snapshot.c'))\n"
    savevm = upstream("migration/savevm.c")
    savevm = once(savevm, '#include "migration/channel-block.h"\n', "")
    savevm = between(savevm, "static QEMUFile *qemu_fopen_bdrv(", "/* QEMUFile timer support.")
    savevm = between(savevm, "bool save_snapshot(", "void vmstate_register_ram(")
    savevm = between(savevm, "static int qemu_savevm_state(QEMUFile *f, Error **errp)", "void qemu_savevm_live_state(")
    savevm = savevm[:savevm.index("typedef struct SnapshotJob {")]
    source = HERE / "no-snapshot.c"
    outputs = {"migration/meson.build": meson.encode(), "migration/savevm.c": savevm.encode(),
               "migration/lqemu-no-snapshot.c": source.read_bytes()}
    return outputs, [source, Path(__file__).resolve()]


def stage(target):
    base = json.loads((target / ".lqemu-no-migration-transport.json").read_text())
    marker = target / ".lqemu-no-snapshot.json"
    prior = json.loads(marker.read_text()) if marker.exists() else {}
    outputs, inputs = payloads_no_snapshot(target)
    digest = lambda b: hashlib.sha256(b).hexdigest()
    for name, data in outputs.items():
        path = target / name
        if not path.exists(): continue
        current = path.read_bytes()
        old = subprocess.run(["git", "-C", str(target), "show", "HEAD:" + name], capture_output=True).stdout
        if current.replace(b"\r\n", b"\n") != old.replace(b"\r\n", b"\n") and digest(current) not in (
            base["outputs"].get(name), prior.get("outputs", {}).get(name), digest(data)):
            raise ValueError("unrecorded changes in " + name)
    for name,data in outputs.items():
        path=target/name
        if not path.exists() or path.read_bytes()!=data: path.write_bytes(data)
    marker.write_text(json.dumps({"scope": "snapshot persistence/jobs and channel-block excluded; VMState/savevm migration stream remain",
        "removed_sources": ["migration/channel-block.c"], "sources": {p.relative_to(ROOT).as_posix():digest(p.read_bytes()) for p in inputs},
        "outputs":{name:digest(data) for name,data in outputs.items()}},indent=2)+"\n")

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument("qemu_worktree",type=Path)
    stage(parser.parse_args().qemu_worktree.resolve())
