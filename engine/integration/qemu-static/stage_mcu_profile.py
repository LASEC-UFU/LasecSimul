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
            ".lqemu-owned-mmio.json", ".lqemu-cpu-tcg-exit.json")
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
    memory = current_or_upstream("system/memory.c")
    memory = between(memory,
        "/* Render a memory region into the global view.  Ranges in @view obscure\n * ranges in @mr.\n */",
        "void flatview_for_each_range(", '#include "lqemu-memory-topology.inc"\n\n')
    memory = once(memory, "render_memory_region(view, mr, int128_zero(),", "lqemu_render_memory_region(view, mr, int128_zero(),")
    memory = between(memory, "static FlatView *flatview_new(", "static bool memory_region_big_endian(",
                     '#include "lqemu-memory-view.inc"\n\n')
    for old, new in (("flatview_new(", "lqemu_view_create("), ("flatview_ref(", "lqemu_view_acquire("), ("flatview_simplify(", "lqemu_view_compact(")):
        if old not in memory: raise ValueError("memory view call boundary missing: " + old)
        memory = memory.replace(old, new)
    view_source = Path(__file__).with_name("memory-view.inc")
    outputs["system/lqemu-memory-view.inc"] = view_source.read_bytes()
    memory = between(memory, "static int cmp_flatrange_addr(", "bool memory_region_is_mapped(",
                     '#include "lqemu-memory-lookup.inc"\n\n')
    memory = once(memory, "fr = flatview_lookup(view, range);", "fr = lqemu_view_lookup(view, range);")
    memory = once(memory, "static GHashTable *flat_views;", "/* View cache is owned by lqemu-memory-publication.inc. */")
    memory = between(memory, "static MemoryRegion *memory_region_get_flatview_root(",
                     "static void address_space_add_del_ioeventfds(", "")
    memory = between(memory, "static void flatviews_init(", "void memory_region_transaction_begin(",
                     '#include "lqemu-memory-publication.inc"\n\n')
    memory = once(memory, "flatviews_reset();", "lqemu_view_cache_rebuild();")
    memory = once(memory, "address_space_set_flatview(as);", "lqemu_view_publish(as);")
    memory = once(memory, "address_space_update_topology(as);", "lqemu_view_publish(as);")
    memory = once(memory, "static unsigned memory_region_transaction_depth;", "/* Nesting is owned by lqemu-memory-updates.inc. */")
    memory = between(memory, "static bool addrrange_equal(", "static Int128 addrrange_end(", "")
    memory = between(memory, "static bool flatrange_equal(", '#include "lqemu-memory-view.inc"', "")
    memory = between(memory, "static void address_space_update_topology_pass(",
                     '#include "lqemu-memory-publication.inc"', '#include "lqemu-memory-updates.inc"\n\n')
    memory = between(memory, "void memory_region_transaction_begin(", "static void memory_region_destructor_none(", "")
    updates_source = Path(__file__).with_name("memory-updates.inc")
    outputs["system/lqemu-memory-updates.inc"] = updates_source.read_bytes()
    inputs.append(updates_source)
    memory = between(memory, "static void listener_add_address_space(", "void address_space_init(",
                     '#include "lqemu-memory-listeners.inc"\n\n')
    listeners_source = Path(__file__).with_name("memory-listeners.inc")
    outputs["system/lqemu-memory-listeners.inc"] = listeners_source.read_bytes()
    inputs.append(listeners_source)
    memory = between(memory, "static AddressSpace *memory_region_to_address_space(",
                     '#include "lqemu-memory-topology.inc"', "")
    memory = between(memory, "void flatview_for_each_range(", "static void address_space_add_del_ioeventfds(", "")
    memory = between(memory, "FlatView *address_space_get_flatview(", "static void address_space_update_ioeventfds(", "")
    memory = between(memory, "/* Same as memory_region_find, but it does not add a reference to the\n", "void memory_global_dirty_log_sync(",
                     '#include "lqemu-memory-query.inc"\n\n')
    query_source = Path(__file__).with_name("memory-query.inc")
    outputs["system/lqemu-memory-query.inc"] = query_source.read_bytes()
    inputs.append(query_source)
    memory = between(memory, "static bool memory_region_ioeventfd_before(", "/* Range of memory in the global map.",
                     '#include "lqemu-memory-eventfd-key.inc"\n\n')
    memory = between(memory, "static void address_space_add_del_ioeventfds(", "/*\n * Notify the memory listeners about the coalesced IO change events of\n",
                     '#include "lqemu-memory-eventfds.inc"\n\n')
    memory = between(memory, "void memory_region_add_eventfd(", "static void memory_region_update_container_subregions(", "")
    memory = once(memory, "memory_region_ioeventfd_equal(&ioeventfd, &mr->ioeventfds[i])", "lqemu_event_matches(&ioeventfd, &mr->ioeventfds[i])")
    memory = once(memory, "address_space_update_ioeventfds(as);", "lqemu_events_refresh(as);")
    for name in ("memory-eventfd-key.inc", "memory-eventfds.inc"):
        event_source = Path(__file__).with_name(name)
        outputs["system/lqemu-" + name] = event_source.read_bytes()
        inputs.append(event_source)
    memory = between(memory, "/*\n * Notify the memory listeners about the coalesced IO change events of\n",
                     '#include "lqemu-memory-updates.inc"', '#include "lqemu-memory-coalesced.inc"\n\n')
    memory = between(memory, "/*\n * Call proper memory listeners about the change on the newly\n",
                     "static void memory_region_update_container_subregions(", "")
    coalesced_source = Path(__file__).with_name("memory-coalesced.inc")
    outputs["system/lqemu-memory-coalesced.inc"] = coalesced_source.read_bytes()
    inputs.append(coalesced_source)
    memory = between(memory, "static AddrRange addrrange_shift(", "static bool addrrange_contains(", "")
    memory = between(memory, "static AddrRange addrrange_intersection(", "enum ListenerDirection", "")
    memory = between(memory, "static void memory_region_update_container_subregions(", "uint64_t memory_region_get_alignment(",
                     '#include "lqemu-memory-graph.inc"\n\n')
    graph_source = Path(__file__).with_name("memory-graph.inc")
    outputs["system/lqemu-memory-graph.inc"] = graph_source.read_bytes()
    inputs.append(graph_source)
    memory = between(memory, "static void memory_region_finalize(", "uint8_t memory_region_get_dirty_log_mask(",
                     '#include "lqemu-memory-region-state.inc"\n\n')
    memory = between(memory, "void memory_region_set_readonly(", "void memory_region_reset_dirty(", "")
    region_state_source = Path(__file__).with_name("memory-region-state.inc")
    outputs["system/lqemu-memory-region-state.inc"] = region_state_source.read_bytes()
    inputs.append(region_state_source)
    memory = between(memory, "static void memory_region_destructor_none(", "static void iommu_memory_region_initfn(",
                     '#include "lqemu-memory-region-init.inc"\n\n')
    for old, new in (("memory_region_do_init(", "lqemu_region_initialize("),
                     ("memory_region_destructor_ram", "lqemu_region_dispose_ram")):
        if old not in memory: raise ValueError("region initialization boundary missing: " + old)
        memory = memory.replace(old, new)
    memory, bootstrap_calls = re.subn(r'\bmemory_region_initfn\b', 'lqemu_region_bootstrap', memory)
    if bootstrap_calls != 1: raise ValueError("region bootstrap selection boundary changed")
    region_init_source = Path(__file__).with_name("memory-region-init.inc")
    outputs["system/lqemu-memory-region-init.inc"] = region_init_source.read_bytes()
    inputs.append(region_init_source)
    memory = between(memory, "/* The sizes (bit n:", "void memory_region_init_iommu(",
                     '#include "lqemu-memory-region-builders.inc"\n\n')
    builders_source = Path(__file__).with_name("memory-region-builders.inc")
    outputs["system/lqemu-memory-region-builders.inc"] = builders_source.read_bytes()
    inputs.append(builders_source)
    memory = between(memory, "void address_space_init(", "static const char *memory_region_type(",
                     '#include "lqemu-memory-address-space.inc"\n\n')
    address_space_source = Path(__file__).with_name("memory-address-space.inc")
    outputs["system/lqemu-memory-address-space.inc"] = address_space_source.read_bytes()
    inputs.append(address_space_source)
    memory = between(memory, "static const char *memory_region_type(", "bool memory_region_init_ram(",
                     "/* HMP memory-tree diagnostics are excluded from the MCU profile. */\n\n")
    memory = once(memory, '#include "qemu/qemu-print.h"\n', "")
    memory = between(memory, "static uint64_t unassigned_mem_read(", "static MemTxResult memory_region_dispatch_read1(",
                     '#include "lqemu-memory-access-policy.inc"\n\n')
    memory = once(memory, "*pval = unassigned_mem_read(mr, addr, size);", "*pval = lqemu_unassigned_read(mr, addr, size);")
    memory = once(memory, "unassigned_mem_write(mr, addr, data, size);", "lqemu_unassigned_write(mr, addr, data, size);")
    policy_source = Path(__file__).with_name("memory-access-policy.inc")
    outputs["system/lqemu-memory-access-policy.inc"] = policy_source.read_bytes()
    inputs.append(policy_source)
    memory = between(memory, "static bool memory_region_big_endian(", '#include "lqemu-memory-topology.inc"',
                     '#include "lqemu-memory-access-engine.inc"\n\n')
    memory = between(memory, "static MemTxResult memory_region_dispatch_read1(", "int64_t memory_region_read_holds_until;",
                     '#include "lqemu-memory-dispatch.inc"\n\n')
    for name in ("memory-access-engine.inc", "memory-dispatch.inc"):
        dispatch_source = Path(__file__).with_name(name)
        outputs["system/lqemu-" + name] = dispatch_source.read_bytes()
        inputs.append(dispatch_source)
    memory = between(memory, "uint8_t memory_region_get_dirty_log_mask(",
                     "static int memory_region_update_iommu_notify_flags(",
                     '#include "lqemu-memory-dirty.inc"\n\n')
    memory = between(memory, "void memory_region_set_log(",
                     "int memory_region_get_fd(", "")
    dirty_source = Path(__file__).with_name("memory-dirty.inc")
    outputs["system/lqemu-memory-dirty.inc"] = dirty_source.read_bytes()
    inputs.append(dirty_source)
    memory = between(memory, "void memory_global_dirty_log_sync(",
                     '#include "lqemu-memory-listeners.inc"',
                     '#include "lqemu-memory-dirty-global.inc"\n\n')
    global_dirty_source = Path(__file__).with_name("memory-dirty-global.inc")
    outputs["system/lqemu-memory-dirty-global.inc"] = global_dirty_source.read_bytes()
    inputs.append(global_dirty_source)
    memory = between(memory, "int memory_region_get_fd(",
                     '#include "lqemu-memory-graph.inc"',
                     '#include "lqemu-memory-ram.inc"\n\n')
    memory = between(memory, "bool memory_region_init_ram(",
                     "/*\n * Support system builds with CONFIG_FUZZ", "")
    ram_source = Path(__file__).with_name("memory-ram.inc")
    outputs["system/lqemu-memory-ram.inc"] = ram_source.read_bytes()
    inputs.append(ram_source)
    memory = between(memory, "static void iommu_memory_region_initfn(",
                     '#include "lqemu-memory-access-policy.inc"',
                     '#include "lqemu-memory-iommu.inc"\n\n')
    memory = between(memory, "void memory_region_init_iommu(",
                     '#include "lqemu-memory-region-state.inc"', "")
    memory = between(memory, "static int memory_region_update_iommu_notify_flags(",
                     "RamDiscardManager *memory_region_get_ram_discard_manager(", "")
    memory, iommu_bootstrap_calls = re.subn(r'\biommu_memory_region_initfn\b', 'lqemu_iommu_bootstrap', memory)
    if iommu_bootstrap_calls != 1: raise ValueError("IOMMU bootstrap selection boundary changed")
    iommu_source = Path(__file__).with_name("memory-iommu.inc")
    outputs["system/lqemu-memory-iommu.inc"] = iommu_source.read_bytes()
    inputs.append(iommu_source)
    memory = between(memory, "RamDiscardManager *memory_region_get_ram_discard_manager(",
                     '#include "lqemu-memory-ram.inc"',
                     '#include "lqemu-memory-discard.inc"\n\n#include "lqemu-memory-iommu-translate.inc"\n\n')
    for name in ("memory-discard.inc", "memory-iommu-translate.inc"):
        physical_source = Path(__file__).with_name(name)
        outputs["system/lqemu-" + name] = physical_source.read_bytes()
        inputs.append(physical_source)
    memory = between(memory, "typedef struct AddrRange AddrRange;",
                     '#include "lqemu-memory-view.inc"',
                     '#include "lqemu-memory-private.inc"\n\n#include "lqemu-memory-notifications.inc"\n\n#include "lqemu-memory-eventfd-key.inc"\n\n')
    for name in ("memory-private.inc", "memory-notifications.inc"):
        support_source = Path(__file__).with_name(name)
        outputs["system/lqemu-" + name] = support_source.read_bytes()
        inputs.append(support_source)
    publication_source = Path(__file__).with_name("memory-publication.inc")
    outputs["system/lqemu-memory-publication.inc"] = publication_source.read_bytes()
    inputs.append(publication_source)
    outputs["system/memory.c"] = memory.encode()
    lookup_source = Path(__file__).with_name("memory-lookup.inc")
    outputs["system/lqemu-memory-lookup.inc"] = lookup_source.read_bytes()
    inputs.append(lookup_source)
    inputs.append(view_source)
    topology_source = Path(__file__).with_name("memory-topology.inc")
    outputs["system/lqemu-memory-topology.inc"] = topology_source.read_bytes()
    inputs.append(topology_source)
    replication_removed = ["replication.c", "block/replication.c", "net/colo.c", "net/colo-compare.c", "net/colo-stubs.c", "net/filter-rewriter.c"]
    removed = sorted(set(removed + migration_removed + ["migration/channel-block.c", "migration/block-dirty-bitmap.c"] +
                         ["migration/" + name for name in multifd_removed + ["ram.c", "page_cache.c", "xbzrle.c", "cpu-throttle.c", "postcopy-ram.c", "colo.c", "colo-failover.c", "colo-stubs.c"]] + ["qom/qom-qmp-cmds.c", "ui/ui-qmp-cmds.c", "monitor/qmp-cmds.c", "migration/migration.c"] + replication_removed))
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
