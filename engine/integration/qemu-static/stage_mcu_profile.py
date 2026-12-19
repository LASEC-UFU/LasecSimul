#!/usr/bin/env python3
"""Compose the overlapping MCU memory/lifecycle and exclusion profile in one plan.
Independent registry/clock/AIO/UART/socket stages remain prerequisites.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import re
from pathlib import Path
import subprocess
from stage_no_hmp import payloads_no_hmp, between
from stage_no_migration_transport import payloads_no_migration
from stage_no_snapshot import payloads_no_snapshot
from stage_fiber_exit import once

ROOT = Path(__file__).resolve().parents[3]
MARKER = ".lqemu-mcu-profile.json"
PREVIOUS = (MARKER, ".lqemu-no-snapshot.json", ".lqemu-no-migration-transport.json", ".lqemu-no-hmp.json",
            ".lqemu-owned-mmio.json", ".lqemu-cpu-tcg-exit.json", ".lqemu-rational-clock.json")
sha = lambda data: hashlib.sha256(data).hexdigest()


def plan(target):
    original, outputs, inputs, removed = payloads_no_hmp(target)
    migration, migration_inputs, migration_removed = payloads_no_migration(target)
    snapshot, snapshot_inputs = payloads_no_snapshot(target)
    # The order is explicit: later transformations own the final shared file.
    outputs.update(migration)
    outputs.update(snapshot)
    meson = outputs["migration/meson.build"].decode()
    meson = once(meson, "  'block-dirty-bitmap.c',", "")
    meson += "\nsystem_ss.add(files('lqemu-no-dirty-bitmap.c'))\n"
    outputs["migration/meson.build"] = meson.encode()
    bitmap_source = Path(__file__).with_name("no-dirty-bitmap.c")
    outputs["migration/lqemu-no-dirty-bitmap.c"] = bitmap_source.read_bytes()
    inputs.append(bitmap_source)
    multifd_removed = ["multifd.c", "multifd-nocomp.c", "multifd-zlib.c", "multifd-zero-page.c"]
    meson = outputs["migration/meson.build"].decode()
    for name in multifd_removed:
        meson = once(meson, f"  '{name}',", "")
    meson += "\nsystem_ss.add(files('lqemu-no-multifd.c'))\n"
    outputs["migration/meson.build"] = meson.encode()
    multifd_source = Path(__file__).with_name("no-multifd.c")
    outputs["migration/lqemu-no-multifd.c"] = multifd_source.read_bytes()
    inputs.append(multifd_source)
    options = subprocess.run(["git", "-C", str(target), "show", "HEAD:migration/options.c"], check=True, capture_output=True).stdout.decode().replace("\r\n", "\n")
    options = once(options, "    MigrationState *s = migrate_get_current();\n    MigrationCapabilityStatusList *cap;", '''    /* Excluded parallel migration cannot be enabled, even as part of a
     * larger request. Validate before any capability assignment. */
    for (MigrationCapabilityStatusList *item = params; item; item = item->next) {
        if (item->value->capability == MIGRATION_CAPABILITY_MULTIFD && item->value->state) {
            error_setg(errp, "Multifd is unavailable in the LQEMU MCU library profile");
            return;
        }
    }
    MigrationState *s = migrate_get_current();
    MigrationCapabilityStatusList *cap;''')
    cap_start = "bool migrate_caps_check(bool *old_caps, bool *new_caps, Error **errp)\n{"
    options = once(options, cap_start, cap_start + '''
    /* Apply exclusion to every caller, including startup properties. */
    if (new_caps[MIGRATION_CAPABILITY_MULTIFD]) {
        error_setg(errp, "Multifd is unavailable in the LQEMU MCU library profile");
        return false;
    }
    if (new_caps[MIGRATION_CAPABILITY_X_COLO]) {
        error_setg(errp, "COLO is unavailable in the LQEMU MCU library profile");
        return false;
    }
''')
    outputs["migration/options.c"] = options.encode()
    meson = outputs["migration/meson.build"].decode()
    outputs["migration/meson.build"] = once(meson, "'postcopy-ram.c'", "'lqemu-no-postcopy.c'").encode()
    postcopy_source = Path(__file__).with_name("no-postcopy.c")
    outputs["migration/lqemu-no-postcopy.c"] = postcopy_source.read_bytes()
    inputs.append(postcopy_source)
    meson = outputs["migration/meson.build"].decode()
    meson = once(meson, """if get_option('replication').allowed()
  system_ss.add(files('colo-failover.c', 'colo.c'))
else
  system_ss.add(files('colo-stubs.c'))
endif""", "system_ss.add(files('lqemu-no-colo.c'))")
    outputs["migration/meson.build"] = meson.encode()
    colo_source = Path(__file__).with_name("no-colo.c")
    outputs["migration/lqemu-no-colo.c"] = colo_source.read_bytes()
    inputs.append(colo_source)
    for name in ("misc.h", "blocker.h"):
        header = Path(__file__).parent / "include/migration" / name
        outputs["include/migration/" + name] = header.read_bytes()
        inputs.append(header)
    qom = outputs["qom/meson.build"].decode()
    outputs["qom/meson.build"] = once(qom, "qmp_ss.add(files('qom-qmp-cmds.c'))", "qmp_ss.add(files('lqemu-no-qom-control.c'))").encode()
    qom_source = Path(__file__).with_name("no-qom-control.c")
    outputs["qom/lqemu-no-qom-control.c"] = qom_source.read_bytes()
    inputs.append(qom_source)
    ui = outputs["ui/meson.build"].decode()
    outputs["ui/meson.build"] = once(ui, "'ui-qmp-cmds.c'", "'lqemu-no-display-control.c'").encode()
    display_source = Path(__file__).with_name("no-display-control.c")
    display_header = Path(__file__).parent / "include/monitor/qmp-helpers.h"
    outputs["ui/lqemu-no-display-control.c"] = display_source.read_bytes()
    outputs["include/monitor/qmp-helpers.h"] = display_header.read_bytes()
    inputs.extend([display_source, display_header])
    monitor = outputs["monitor/meson.build"].decode()
    outputs["monitor/meson.build"] = once(monitor, "'qmp-cmds.c'", "'lqemu-mcu-control.c'").encode()
    # The historical mixed source is no longer built; do not stage edits to it.
    outputs.pop("monitor/qmp-cmds.c")
    control_source = Path(__file__).with_name("mcu-control.c")
    outputs["monitor/lqemu-mcu-control.c"] = control_source.read_bytes()
    inputs.append(control_source)
    # Keep platform-specific headers out of consumers that do not need them.
    def current_or_upstream(name):
        if name in outputs: return outputs[name].decode()
        return subprocess.run(["git", "-C", str(target), "show", "HEAD:" + name], check=True, capture_output=True).stdout.decode().replace("\r\n", "\n")
    for name in ("block/file-win32.c", "block/win32-aio.c"):
        outputs[name] = once(current_or_upstream(name), '#include "block/raw-aio.h"', '#include "block/mcu-file-aio.h"').encode()
    outputs["util/async.c"] = once(current_or_upstream("util/async.c"), '#include "block/raw-aio.h"', '#ifndef _WIN32\n#include "block/raw-aio.h"\n#endif').encode()
    outputs["system/vl.c"] = once(current_or_upstream("system/vl.c"), '#include "sysemu/seccomp.h"', '#ifdef CONFIG_SECCOMP\n#include "sysemu/seccomp.h"\n#endif').encode()
    file_header = Path(__file__).parent / "include/block/mcu-file-aio.h"
    outputs["include/block/mcu-file-aio.h"] = file_header.read_bytes()
    inputs.append(file_header)
    meson = outputs["migration/meson.build"].decode()
    outputs["migration/meson.build"] = once(meson, "'migration.c'", "'lqemu-no-migration-state.c'").encode()
    outputs.pop("migration/migration.c")
    state_source = Path(__file__).with_name("no-migration-state.c")
    outputs["migration/lqemu-no-migration-state.c"] = state_source.read_bytes()
    inputs.append(state_source)
    meson = outputs["migration/meson.build"].decode()
    for name in ("page_cache.c", "xbzrle.c", "cpu-throttle.c"):
        meson = once(meson, f"  '{name}',", "")
    meson = once(meson, "files('ram.c',", "files(")
    meson += "\nsystem_ss.add(files('lqemu-no-migration-ram.c'))\n"
    outputs["migration/meson.build"] = meson.encode()
    ram_source = Path(__file__).with_name("no-migration-ram.c")
    outputs["migration/lqemu-no-migration-ram.c"] = ram_source.read_bytes()
    inputs.append(ram_source)
    parameter_start = "void qmp_migrate_set_parameters(MigrateSetParameters *params, Error **errp)\n{"
    options = outputs["migration/options.c"].decode()
    options = once(options, parameter_start, parameter_start + '''
    if (params->has_xbzrle_cache_size) {
        error_setg(errp, "RAM migration is unavailable in the LQEMU MCU library profile");
        return;
    }
''')
    outputs["migration/options.c"] = options.encode()
    inputs.extend(migration_inputs + snapshot_inputs + [Path(__file__).resolve()])
    root_meson = current_or_upstream("meson.build")
    outputs["meson.build"] = once(root_meson, """  if config_host_data.get('CONFIG_REPLICATION')
    block_ss.add(files('replication.c'))
  endif""", "  # Replication state is excluded from the MCU library profile.").encode()
    block_meson = current_or_upstream("block/meson.build")
    outputs["block/meson.build"] = once(block_meson, """if get_option('replication').allowed()
  block_ss.add(files('replication.c'))
endif""", "# Replication driver is excluded from the MCU library profile.").encode()
    net_meson = outputs["net/meson.build"].decode()
    outputs["net/meson.build"] = between(net_meson,
        "if get_option('replication').allowed() or \\\n",
        "system_ss.add(when: 'CONFIG_TCG',", "# COLO packet filters and comparison are excluded.\n\n").encode()
    compare_header = Path(__file__).parent / "include/net/colo-compare.h"
    outputs["net/colo-compare.h"] = compare_header.read_bytes()
    inputs.append(compare_header)
    state_header = Path(__file__).parent / "include/migration/migration.h"
    outputs["migration/migration.h"] = state_header.read_bytes()
    inputs.append(state_header)
    # Exclude both ends of the network block protocol and its client driver.
    outputs["nbd/meson.build"] = b"# No NBD transport in the MCU library profile.\n"
    outputs["block/meson.build"] = once(current_or_upstream("block/meson.build"), "  'nbd.c',", "").encode()
    outputs["meson.build"] = once(current_or_upstream("meson.build"), "'blockdev-nbd.c'", "'lqemu-no-nbd.c'").encode()
    nbd_source = Path(__file__).with_name("no-nbd.c")
    outputs["lqemu-no-nbd.c"] = nbd_source.read_bytes()
    inputs.append(nbd_source)
    # The generic block core never uses the protocol declarations.
    outputs["block.c"] = once(current_or_upstream("block.c"), '#include "block/nbd.h"', "").encode()
    exports = current_or_upstream("block/export/export.c")
    exports = once(exports, '#include "block/nbd.h"', "")
    outputs["block/export/export.c"] = once(exports, "    &blk_exp_nbd,", "").encode()
    nbd_removed = ["nbd/client.c", "nbd/client-connection.c", "nbd/common.c", "nbd/server.c", "block/nbd.c", "blockdev-nbd.c"]
    coroutines = current_or_upstream("block/coroutines.h")
    coroutines, count = re.subn(r'int[^;{}]*\bnbd_(?:co_)?do_establish_connection\([^;]+;', "", coroutines)
    if count != 2: raise ValueError("unexpected NBD coroutine boundary")
    outputs["block/coroutines.h"] = coroutines.encode()
    from stage_mcu_neon import project
    neon_removed = project(current_or_upstream, outputs, inputs)
    from stage_mcu_platform import project as project_platform
    platform_removed = project_platform(current_or_upstream, outputs, inputs)
    from stage_mcu_pci import project as project_pci
    pci_removed = project_pci(current_or_upstream, outputs, inputs)
    from stage_mcu_vm_services import project as project_vm_services
    vm_services_removed = project_vm_services(current_or_upstream, outputs, inputs)
    from stage_mcu_host_platform import project as project_host_platform
    project_host_platform(current_or_upstream, outputs, inputs)
    from stage_mcu_interfaces import project as project_interfaces
    interfaces_removed = project_interfaces(current_or_upstream, outputs, inputs)
    from stage_tcg_context_exit import project as project_context_exit
    project_context_exit(current_or_upstream, outputs, inputs)
    from stage_cpu_address_space import project as project_cpu_address_space
    project_cpu_address_space(current_or_upstream, outputs, inputs)
    from stage_cpu_work import project as project_cpu_work
    project_cpu_work(current_or_upstream, outputs, inputs)
    from stage_simul_cleanup import project as project_simul_cleanup
    project_simul_cleanup(current_or_upstream, outputs, inputs)
    from stage_stop_protocol import project as project_stop_protocol
    project_stop_protocol(current_or_upstream, outputs, inputs)
    from stage_vnext_release import project as project_vnext_release
    project_vnext_release(current_or_upstream, outputs, inputs)
    from stage_cpu_address_space_exit import project as project_cpu_address_space_exit
    project_cpu_address_space_exit(current_or_upstream, outputs, inputs)
    from stage_cpu_unrealize import project as project_cpu_unrealize
    project_cpu_unrealize(current_or_upstream, outputs, inputs)
    from stage_arm_mpu_exit import project as project_arm_mpu_exit
    project_arm_mpu_exit(current_or_upstream, outputs, inputs)
    from stage_cpu_debug_exit import project as project_cpu_debug_exit
    project_cpu_debug_exit(current_or_upstream, outputs, inputs)
    from stage_mcu_host_audio import project as project_host_audio
    host_audio_removed = project_host_audio(current_or_upstream, outputs, inputs)
    # The memory root is now wholly owned, not assembled from upstream bodies.
    # Its explicit include list is also the installation list for its own units.
    runtime_source = Path(__file__).with_name("memory-runtime.c")
    runtime = runtime_source.read_bytes()
    outputs["system/memory.c"] = runtime
    inputs.append(runtime_source)
    units = re.findall(r'^#include "(lqemu-memory-[A-Za-z0-9-]+\.inc)"$', runtime.decode(), re.M)
    if not units or len(units) != len(set(units)):
        raise ValueError("missing or duplicate memory runtime units")
    for name in units:
        implementation = Path(__file__).with_name(name.removeprefix("lqemu-"))
        outputs["system/" + name] = implementation.read_bytes()
        inputs.append(implementation)
    for name in ("memory.h", "lqemu-memory-types.h", "lqemu-memory-api.h", "lqemu-memory-inline.h", "address-spaces.h"):
        header = Path(__file__).parent / "include/exec" / name
        outputs["include/exec/" + name] = header.read_bytes()
        inputs.append(header)
    replication_removed = ["replication.c", "block/replication.c", "net/colo.c", "net/colo-compare.c", "net/colo-stubs.c", "net/filter-rewriter.c"]
    removed = sorted(set(removed + migration_removed + ["migration/channel-block.c", "migration/block-dirty-bitmap.c"] +
                         ["migration/" + name for name in multifd_removed + ["ram.c", "page_cache.c", "xbzrle.c", "cpu-throttle.c", "postcopy-ram.c", "colo.c", "colo-failover.c", "colo-stubs.c"]] + ["qom/qom-qmp-cmds.c", "ui/ui-qmp-cmds.c", "monitor/qmp-cmds.c", "migration/migration.c"] + replication_removed + nbd_removed + neon_removed + platform_removed + pci_removed + vm_services_removed + interfaces_removed + host_audio_removed))
    # Capture immutable originals for every tracked output before preflight.
    for name in outputs:
        if name in original: continue
        run = subprocess.run(["git", "-C", str(target), "show", "HEAD:" + name], capture_output=True)
        if run.returncode == 0: original[name] = run.stdout.decode().replace("\r\n", "\n")
    return original, outputs, sorted(set(inputs)), removed


def preflight(target, original, outputs, accepted, check=False):
    """Read/validate the WHOLE plan without writing any output or manifest."""
    for name, payload in outputs.items():
        path = target / name
        if not path.exists():
            if check: raise ValueError("missing installed profile file: " + name)
            continue
        current = path.read_bytes()
        if current == payload: continue
        if check: raise ValueError("installed profile differs: " + name)
        unchanged = name in original and current.replace(b"\r\n", b"\n") == original[name].encode()
        known = any(manifest.get("outputs", {}).get(name) == sha(current) for manifest in accepted)
        if not unchanged and not known: raise ValueError("unrecorded changes in " + name)


def stage(target, check=False):
    target = target.resolve()
    original, outputs, inputs, removed = plan(target)
    accepted = [json.loads((target / name).read_text()) for name in PREVIOUS if (target / name).exists()]
    preflight(target, original, outputs, accepted, check)
    result = {"scope": "composed MCU memory/lifecycle; no HMP, external QOM/display control, migration transport/channel, snapshots, dirty bitmap migration or multifd; remaining dependencies not approved",
        "upstream_commit": subprocess.run(["git", "-C", str(target), "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip(),
        "removed_sources": removed,
        "sources": {p.relative_to(ROOT).as_posix(): sha(p.read_bytes()) for p in inputs},
        "outputs": {name: sha(data) for name, data in outputs.items()}}
    if not check:
        for name, payload in outputs.items():
            path = target / name
            path.parent.mkdir(parents=True, exist_ok=True)
            if not path.exists() or path.read_bytes() != payload: path.write_bytes(payload)
        marker = target / MARKER
        data = (json.dumps(result, indent=2) + "\n").encode()
        if not marker.exists() or marker.read_bytes() != data: marker.write_bytes(data)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    parser.add_argument("--check", action="store_true", help="validate the recomposed installed outputs without writing anything")
    args = parser.parse_args()
    result = stage(args.qemu_worktree, args.check)
    print(f"MCU profile {'checked' if args.check else 'installed'}: {len(result['outputs'])} outputs, {len(result['removed_sources'])} excluded source entries")
