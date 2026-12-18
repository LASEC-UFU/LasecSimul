#!/usr/bin/env python3
"""Exclude migration transports/channels and reject migration startup.
Apply after stage_no_hmp. SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
from stage_fiber_exit import once

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent

def payloads_no_migration(target):
    def upstream(name):
        return subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"], check=True, capture_output=True).stdout.decode().replace("\r\n", "\n")
    meson_name = "migration/meson.build"
    meson = upstream(meson_name)
    # Compose the HMP exclusion from immutable upstream text.
    meson = once(meson, "  'migration-hmp-cmds.c',", "  ")
    removed = ("exec.c", "fd.c", "socket.c", "file.c", "tls.c", "channel.c")
    for name in removed:
        meson = once(meson, f"  '{name}',", "")
    meson += "\nsystem_ss.add(files('lqemu-no-migration-transport.c'))\n"
    name = "migration/migration.c"
    original = upstream(name)
    migration = original
    reject = '\n    error_setg(errp, "Migration is unavailable in the LQEMU MCU library profile");\n    return;\n'
    for function in ("qmp_migrate", "qmp_migrate_incoming", "qmp_migrate_recover", "qmp_migrate_start_postcopy"):
        start = migration.index("void " + function + "(")
        body = migration.index("{", start) + 1
        migration = migration[:body] + reject + migration[body:]
    # CLI -incoming uses this path directly, outside the QMP entry point.
    start = migration.index("void qemu_start_incoming_migration(") if "void qemu_start_incoming_migration(" in migration else -1
    if start < 0: raise ValueError("incoming migration entry anchor missing")
    body = migration.index("{", start) + 1
    migration = migration[:body] + reject + migration[body:]
    source = HERE / "no-migration-transport.c"
    outputs = {meson_name: meson.encode(), name: migration.encode(),
               "migration/lqemu-no-migration-transport.c": source.read_bytes()}
    # These historical headers belong to the excluded implementations. Keep
    # only independently declared call boundaries needed by retained code.
    headers = {
        "exec.h": '#include "qapi/qapi-types-common.h"\nconst char *exec_get_cmd_path(void);\nvoid exec_start_incoming_migration(strList *, Error **);\nvoid exec_start_outgoing_migration(MigrationState *, strList *, Error **);\n',
        "fd.h": 'void fd_start_incoming_migration(const char *, Error **);\nvoid fd_start_outgoing_migration(MigrationState *, const char *, Error **);\n',
        "socket.h": '#include "io/task.h"\n#include "qapi/qapi-types-sockets.h"\nvoid socket_send_channel_create(QIOTaskFunc, void *);\nvoid socket_start_incoming_migration(SocketAddress *, Error **);\nvoid socket_start_outgoing_migration(MigrationState *, SocketAddress *, Error **);\nvoid socket_cleanup_outgoing_migration(void);\n',
        "channel.h": '#include "io/channel.h"\nvoid migration_channel_process_incoming(QIOChannel *);\nvoid migration_channel_connect(MigrationState *, QIOChannel *, const char *, Error *);\nint migration_channel_read_peek(QIOChannel *, const char *, const size_t, Error **);\n'}
    for header, declarations in headers.items():
        guard = "LQEMU_DISABLED_MIGRATION_" + header.replace(".", "_").upper()
        outputs["migration/" + header] = (f"/* SPDX-License-Identifier: GPL-3.0-or-later */\n#ifndef {guard}\n#define {guard}\n#include \"qemu/typedefs.h\"\n" + declarations + "#endif\n").encode()
    return outputs, [source, Path(__file__).resolve()], ["migration/" + name for name in removed]


def stage(target):
    marker = target / ".lqemu-no-migration-transport.json"
    before = json.loads((target / ".lqemu-no-hmp.json").read_text())
    prior = json.loads(marker.read_text()) if marker.exists() else {}
    outputs, inputs, removed = payloads_no_migration(target)
    digest = lambda data: hashlib.sha256(data).hexdigest()
    for path, data in outputs.items():
        file = target / path
        if not file.exists(): continue
        current = file.read_bytes()
        old = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{path}"], capture_output=True).stdout
        if current.replace(b"\r\n", b"\n") != old.replace(b"\r\n", b"\n") and digest(current) not in (
            before["outputs"].get(path), prior.get("outputs", {}).get(path), digest(data)):
            raise ValueError(f"unrecorded changes in {path}")
    for path, data in outputs.items():
        file = target / path
        if not file.exists() or file.read_bytes() != data: file.write_bytes(data)
    marker.write_text(json.dumps({"scope": "migration start rejected; socket/fd/exec/file/TLS/channel implementations excluded; migration state/VMState/channel-block/multifd remain",
        "upstream_commit": subprocess.run(["git", "-C", str(target), "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip(),
        "removed_sources": removed,
        "sources": {p.relative_to(ROOT).as_posix(): digest(p.read_bytes()) for p in inputs},
        "outputs": {name: digest(data) for name, data in outputs.items()}}, indent=2) + "\n")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree.resolve())
