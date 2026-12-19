#!/usr/bin/env python3
"""Verify the recomposed installed profile against actual compilation and runtime evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import re
import subprocess
from pathlib import Path
from stage_mcu_profile import ROOT, MARKER, stage, sha

def file_sha(path):
    return sha(path.read_bytes())

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "inventory", "dll", "exe", "core", "acceptance", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--dirty-bitmap", type=Path, help="additional actual QMP parameter-rejection evidence")
    parser.add_argument("--multifd", type=Path, help="additional actual QMP capability-rejection evidence")
    parser.add_argument("--qom", type=Path, help="actual external QOM control rejection evidence")
    parser.add_argument("--display", type=Path, help="actual remote display control rejection evidence")
    parser.add_argument("--mcu-control", type=Path, help="actual named-guest stop/cont/client rejection evidence")
    parser.add_argument("--control-firmware", type=Path, help="firmware used by the MCU control fixture")
    parser.add_argument("--file-io", type=Path, help="Windows thread/IOCP file backend runtime evidence")
    parser.add_argument("--nbd-reference", type=Path, help="actual NBD export before exclusion; requires current --file-io --no-nbd report")
    parser.add_argument("--nbd-reference-dir", type=Path)
    parser.add_argument("--nbd-reference-acceptance", type=Path)
    parser.add_argument("--cpu-profile", type=Path, help="actual scalar FPU/DSP/fault and incompatible CPU evidence")
    parser.add_argument("--cpu-reference-dir", type=Path)
    parser.add_argument("--cpu-reference-acceptance", type=Path)
    parser.add_argument("--platform-contracts", type=Path, help="actual CXL/SMBIOS rejection and retained MCU control")
    parser.add_argument("--platform-reference-dir", type=Path)
    parser.add_argument("--platform-reference-acceptance", type=Path)
    parser.add_argument("--pci-contracts", type=Path)
    parser.add_argument("--pci-reference-dir", type=Path)
    parser.add_argument("--pci-reference-acceptance", type=Path)
    parser.add_argument("--vm-services-contracts", type=Path)
    parser.add_argument("--vm-services-reference-dir", type=Path)
    parser.add_argument("--vm-services-reference-acceptance", type=Path)
    for name in ('contracts', 'reference-dir', 'reference-acceptance'):
        parser.add_argument('--host-audio-' + name, type=Path)
    parser.add_argument("--host-platform-contracts", type=Path)
    parser.add_argument("--host-platform-reference-contracts", type=Path)
    parser.add_argument("--host-platform-reference-dir", type=Path)
    parser.add_argument("--host-platform-reference-acceptance", type=Path)
    parser.add_argument("--profile-interface-contracts", type=Path)
    parser.add_argument("--profile-interface-reference-contracts", type=Path)
    parser.add_argument("--profile-interface-reference-dir", type=Path)
    parser.add_argument("--profile-interface-reference-acceptance", type=Path)
    for name in ('lifecycle', 'reference-lifecycle', 'reference-dir', 'reference-acceptance',
                 'off', 'no-rcu', 'no-code', 'no-cpu'):
        parser.add_argument('--tcg-context-'+name, type=Path)
    for name in ('contracts', 'reference-contracts', 'reference-component', 'reference-dir', 'reference-acceptance'):
        parser.add_argument('--cpu-address-space-'+name, type=Path)
    for name in ('lifecycle', 'default', 'reference', 'reference-dir', 'reference-acceptance'):
        parser.add_argument('--cpu-work-'+name, type=Path)
    for name in ('lifecycle', 'off', 'reference', 'reference-dir', 'reference-acceptance',
                 'sockets', 'reference-sockets', 'off-sockets', 'legacy', 'observer-control'):
        parser.add_argument('--io-cleanup-'+name, type=Path)
    for name in ('lifecycle', 'normal', 'native', 'reference-dir', 'reference-acceptance', 'interop', 'legacy'):
        parser.add_argument('--stop-protocol-'+name, type=Path)
    for name in ('objects','reference-dir','reference-acceptance'):
        parser.add_argument('--vnext-release-'+name,type=Path)
    for name in ('contracts','reference-dir','reference-acceptance'):
        parser.add_argument('--cpu-as-exit-'+name,type=Path)
    for name in ('contracts','reference-dir','reference-acceptance'):
        parser.add_argument('--cpu-unrealize-'+name,type=Path)
    for name in ('contracts','reference-dir','reference-acceptance'):
        parser.add_argument('--arm-mpu-'+name,type=Path)
    for name in ('contracts','reference-dir','reference-acceptance'):
        parser.add_argument('--cpu-debug-'+name,type=Path)
    parser.add_argument("--migration-state", type=Path, help="inactive migration state contract evidence")
    parser.add_argument("--ram-contracts", type=Path, help="excluded RAM migration/cache/throttle contract evidence")
    parser.add_argument("--ram-control", type=Path, help="actual atomic cache-parameter rejection evidence")
    parser.add_argument("--postcopy-contracts", type=Path, help="excluded postcopy and own migration boundary evidence")
    parser.add_argument("--colo-contracts", type=Path, help="excluded COLO/failover contract evidence")
    parser.add_argument("--colo-control", type=Path, help="actual atomic COLO capability and startup rejection evidence")
    parser.add_argument("--replication-contracts", type=Path, help="absent replication/proxy class contracts with retained general filters")
    parser.add_argument("--migration-header", type=Path, help="contracts/layout evidence for the independent central state header")
    parser.add_argument("--header-reference", type=Path, help="same fixture measured before changing the state header")
    parser.add_argument("--header-reference-dll", type=Path)
    parser.add_argument("--header-reference-parameters", type=Path, help="pre-change QMP dirty-bitmap control report (baseline parameters)")
    parser.add_argument("--topology-contracts", type=Path, help="independent physical view construction contracts")
    parser.add_argument("--topology-reference", type=Path, help="same complete-runtime fixture linked with upstream memory.c")
    parser.add_argument("--view-contracts", type=Path, help="immutable view ownership and concurrent reader contracts")
    parser.add_argument("--lookup-contracts", type=Path, help="first overlapping interval and boundary query contracts")
    parser.add_argument("--publication-contracts", type=Path, help="shared cache, nested transactions and publication/listener contracts")
    parser.add_argument("--update-contracts", type=Path, help="ordered map delta, dirty logging, transaction and eventfd contracts")
    parser.add_argument("--listener-contracts", type=Path, help="listener replay, priority ties, re-registration and bulk removal contracts")
    parser.add_argument("--query-contracts", type=Path, help="relative queries, retained section copies and range iteration contracts")
    parser.add_argument("--eventfd-contracts", type=Path, help="memory event registration, alias projection, signal/filter and endian contracts")
    parser.add_argument("--coalesced-contracts", type=Path, help="coalesced clipping/flush and explicit upstream replay-gap correction evidence")
    parser.add_argument("--graph-contracts", type=Path, help="region hierarchy priority/move, alias mapping counts and size mutation contracts")
    parser.add_argument("--region-state-contracts", type=Path, help="actual owner/finalizer, retained section and attribute contracts")
    parser.add_argument("--region-init-contracts", type=Path, help="region construction, escaped names, default state and QOM property contracts")
    parser.add_argument("--region-builders-contracts", type=Path, help="typed IO/RAM/ROM/alias/pointer/resize constructors over retained backing APIs")
    parser.add_argument("--address-space-contracts", type=Path, help="shared address-space teardown, retained handles and explicit stale-cache correction evidence")
    parser.add_argument("--no-memory-tree", action="store_true", help="verify HMP-only memory-tree implementation and entry symbol are excluded")
    parser.add_argument("--memory-tree-reference-dll", type=Path)
    parser.add_argument("--memory-tree-reference", type=Path, help="previous accepted profile containing the memory-tree entry")
    parser.add_argument("--access-policy-contracts", type=Path, help="MMIO acceptance ordering/attributes and native RAM-device width contracts")
    parser.add_argument("--dispatch-contracts", type=Path, help="MMIO chunk/endian/attribute/error composition and nested guard/abandonment contracts")
    parser.add_argument("--dirty-contracts", type=Path, help="region dirty-mask/refcount, listener clipping/sync and physical snapshot/reset contracts")
    parser.add_argument("--global-dirty-contracts", type=Path, help="global dirty-log activation, rollback, reasons, active replay and postponed-stop cancellation contracts")
    parser.add_argument("--ram-services-contracts", type=Path, help="RAM alias/host lookup, resize errors/maps and registered RAM/ROM constructor contracts")
    parser.add_argument("--iommu-contracts", type=Path, help="IOMMU construction, notifier registration/rejection/order/index/clipping, replay and optional-method contracts")
    parser.add_argument("--discard-contracts", type=Path, help="discard-manager delegation and physical IOMMU RAM validation/optional-output/failure contracts")
    parser.add_argument("--support-contracts", type=Path, help="private span/map/event records and typed sparse listener/payload/order/zero-width boundary contracts")
    parser.add_argument("--runtime-contracts", type=Path, help="wholly owned memory root, QOM registration/hierarchy and graph visibility/getter contracts")
    parser.add_argument("--memory-api-contracts", type=Path, help="public memory declarations/inline API and measured layout contracts")
    parser.add_argument("--memory-api-reference", type=Path)
    parser.add_argument("--memory-api-reference-acceptance", type=Path)
    parser.add_argument("--memory-api-reference-dir", type=Path)
    args = parser.parse_args()
    manifest = json.loads((args.source / MARKER).read_text())
    recomposed = stage(args.source, check=True)
    if manifest != recomposed: raise ValueError("installed profile manifest differs from current composition")
    inventory = json.loads(args.inventory.read_text())
    if inventory["inputs_newer_than_object"] or inventory["extra_objects_without_depfiles"]:
        raise ValueError("stale or incomplete compilation evidence")
    compiled = 0
    for name, digest in manifest["outputs"].items():
        if name.endswith("meson.build"): continue
        section = "includes" if name.startswith("include/") or name.endswith((".inc", ".h")) else "sources"
        if inventory[section][name]["sha256"] != digest: raise ValueError("compiled output differs: " + name)
        compiled += 1
    if any(name in inventory["sources"] for name in manifest["removed_sources"]):
        raise ValueError("excluded source remains linked")
    acceptance = json.loads(args.acceptance.read_text())
    identity = {"dllSha256": file_sha(args.dll), "exeSha256": file_sha(args.exe), "coreSha256": file_sha(args.core)}
    if not acceptance["passed"] or any(acceptance.get(key) != digest for key, digest in identity.items()):
        raise ValueError("runtime acceptance belongs to different binaries")
    if identity["dllSha256"] != file_sha(args.exe.parent / "lqemu-arm.dll"):
        raise ValueError("executable selects a different adjacent DLL")
    bitmap_evidence = {}
    if args.dirty_bitmap:
        if "migration/block-dirty-bitmap.c" in inventory["sources"]:
            raise ValueError("old dirty bitmap migration implementation still linked")
        own = inventory["sources"]["migration/lqemu-no-dirty-bitmap.c"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"]:
            raise ValueError("unexpected replacement notice")
        report = json.loads(args.dirty_bitmap.read_text())
        if not report["passed"] or not report["noDirtyBitmap"] or report["exeSha256"] != identity["exeSha256"]:
            raise ValueError("dirty bitmap parameter test belongs to another binary")
        if report["dirtyBitmapIds"] != [23,24,25,26,27] or len(report["replies"]) != 29:
            raise ValueError("dirty bitmap parameter coverage incomplete")
        rows = report["replies"]
        if "Dirty bitmap migration is unavailable" not in rows[26].get("error", {}).get("desc", ""):
            raise ValueError("nonempty mapping not rejected")
        if rows[25].get("return") != rows[27].get("return") or "return" not in rows[24]:
            raise ValueError("mapping rejection changed parameters or empty mapping failed")
        baseline = dict(rows[23]["return"])
        after = dict(rows[25]["return"])
        baseline.pop("block-bitmap-mapping", None)
        if after.pop("block-bitmap-mapping", None) != [] or baseline != after:
            raise ValueError("empty mapping altered unrelated parameters")
        bitmap_evidence = {"dirtyBitmapControlSha256": file_sha(args.dirty_bitmap), "dirtyBitmapImplementationExcluded": True}
    multifd_evidence = {}
    if args.multifd:
        excluded = {"migration/" + name for name in ("multifd.c", "multifd-nocomp.c", "multifd-zlib.c", "multifd-zero-page.c")}
        if excluded & set(inventory["sources"]): raise ValueError("multifd implementation still linked")
        own = inventory["sources"]["migration/lqemu-no-multifd.c"]
        if own["spdx"] != ["GPL-3.0-or-later"]: raise ValueError("unexpected multifd boundary license")
        report = json.loads(args.multifd.read_text())
        if not report["passed"] or not report["noMultifd"] or report["exeSha256"] != identity["exeSha256"]:
            raise ValueError("multifd controls belong to another binary")
        if report["multifdIds"] != [23,24,25,26,27] or len(report["replies"]) != 29:
            raise ValueError("multifd capability coverage incomplete")
        rows = report["replies"]
        if "Multifd is unavailable" not in rows[24].get("error", {}).get("desc", ""):
            raise ValueError("multifd activation was not rejected")
        if (rows[23].get("return") != rows[25].get("return") or rows[23].get("return") != rows[27].get("return") or
            "return" not in rows[26]): raise ValueError("capabilities partially changed or disable failed")
        caps = {row["capability"]: row["state"] for row in rows[23]["return"]}
        if caps.get("multifd") is not False or caps.get("xbzrle") is not False:
            raise ValueError("capability fixture did not start with disabled features")
        multifd_evidence = {"multifdControlSha256": file_sha(args.multifd), "multifdImplementationsExcluded": sorted(excluded)}
    qom_evidence = {}
    if args.qom:
        if "qom/qom-qmp-cmds.c" in inventory["sources"]: raise ValueError("old QOM control remains linked")
        own = inventory["sources"]["qom/lqemu-no-qom-control.c"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"]:
            raise ValueError("unexpected QOM control boundary notice")
        report = json.loads(args.qom.read_text())
        if not report["passed"] or not report["noQom"] or report["exeSha256"] != identity["exeSha256"]:
            raise ValueError("QOM control evidence belongs to another binary")
        if report["qomIds"] != list(range(23,31)) or len(report["replies"]) != 35:
            raise ValueError("QOM control coverage incomplete")
        for index in report["qomIds"]:
            if "QOM control is unavailable" not in report["replies"][index].get("error", {}).get("desc", ""):
                raise ValueError("QOM command not rejected")
        if any("return" not in report["replies"][index] for index in range(31,35)):
            raise ValueError("retained controls failed after QOM rejection")
        qom_evidence = {"qomControlSha256": file_sha(args.qom), "externalQomImplementationExcluded": True}
    display_evidence = {}
    if args.display:
        if "ui/ui-qmp-cmds.c" in inventory["sources"]: raise ValueError("old display control remains linked")
        for section, name in (("sources", "ui/lqemu-no-display-control.c"), ("includes", "include/monitor/qmp-helpers.h")):
            own = inventory[section][name]
            if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"]:
                raise ValueError("unexpected display boundary notice")
        report = json.loads(args.display.read_text())
        if not report["passed"] or not report["noDisplay"] or report["exeSha256"] != identity["exeSha256"]:
            raise ValueError("display control evidence belongs to another binary")
        if report["displayIds"] != list(range(23,28)) or len(report["replies"]) != 32:
            raise ValueError("display control coverage incomplete")
        for index in report["displayIds"]:
            if "Display control is unavailable" not in report["replies"][index].get("error", {}).get("desc", ""):
                raise ValueError("display command not rejected")
        if any("return" not in report["replies"][index] for index in range(28,32)):
            raise ValueError("retained controls failed after display rejection")
        display_evidence = {"displayControlSha256": file_sha(args.display), "remoteDisplayImplementationExcluded": True}
    control_evidence = {}
    if args.mcu_control:
        if not args.control_firmware: raise ValueError("MCU control firmware required")
        if "monitor/qmp-cmds.c" in inventory["sources"]: raise ValueError("old mixed monitor control remains linked")
        own = inventory["sources"]["monitor/lqemu-mcu-control.c"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"]:
            raise ValueError("unexpected MCU control notice")
        report = json.loads(args.mcu_control.read_text())
        if not report["passed"] or report["exeSha256"] != identity["exeSha256"] or report.get("controlFirmwareSha256") != file_sha(args.control_firmware):
            raise ValueError("MCU control artifact identity mismatch")
        rows = report["replies"]
        if report["controlIds"] != list(range(23,43)) or len(rows) != 44:
            raise ValueError("MCU control coverage incomplete")
        if rows[23].get("return") != {"name": "lqemu-control-fixture"}:
            raise ValueError("query-name regressed")
        if "External clients are unavailable" not in rows[24].get("error", {}).get("desc", ""):
            raise ValueError("client boundary not rejected")
        for turn in range(3):
            start = 25 + turn * 6
            for offset in (0,2,4):
                if "return" not in rows[start + offset]: raise ValueError("stop/cont command failed")
            for offset, running in ((1,False),(3,True),(5,False)):
                if rows[start + offset].get("return", {}).get("running") is not running:
                    raise ValueError("stop/cont transition failed")
        if "return" not in rows[43]: raise ValueError("quit failed after stop/cont")
        control_evidence = {"mcuControlSha256": file_sha(args.mcu_control), "controlFirmwareSha256": file_sha(args.control_firmware), "mixedMonitorControlExcluded": True}
    file_evidence = {}
    if args.file_io:
        for name in ("include/block/raw-aio.h", "include/sysemu/seccomp.h"):
            if name in inventory["includes"]: raise ValueError("unneeded platform header still included: " + name)
        own = inventory["includes"]["include/block/mcu-file-aio.h"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 2:
            raise ValueError("unexpected Windows file boundary provenance")
        report = json.loads(args.file_io.read_text())
        if not report["passed"] or report["exeSha256"] != identity["exeSha256"]:
            raise ValueError("file I/O evidence belongs to another binary")
        if len(report["runs"]) != 2 or {r["mode"] for r in report["runs"]} != {"threads", "native"}:
            raise ValueError("file I/O mode coverage incomplete")
        for run in report["runs"]:
            done = run["completed"]
            if (not run["passed"] or run["bytes"] != 262144 or run["sourceSha256"] != report["payloadSha256"] or
                run["targetSha256"] != report["payloadSha256"] or "error" in done or
                done.get("type") != "backup" or done.get("len") != run["bytes"] or done.get("offset") != run["bytes"]):
                raise ValueError("file I/O payload/completion verification failed")
            adds = [r["arguments"] for r in run["requests"] if r["execute"] == "blockdev-add"]
            if report.get("noReplication"):
                denied = [a for a in adds if a.get("driver") == "replication"]
                if len(denied) != 1 or denied[0].get("file") != "source": raise ValueError("replication fixture request missing")
                adds = [a for a in adds if a.get("driver") != "replication"]
            if report.get("noNbd"):
                adds = [a for a in adds if a.get("driver") != "nbd"]
            if len(adds) != 2 or any(a["file"]["aio"] != run["mode"] or a["file"]["cache"]["direct"] != (run["mode"] == "native") for a in adds):
                raise ValueError("file I/O selected a different backend")
        file_evidence = {"fileIoSha256": file_sha(args.file_io), "unusedPlatformHeadersExcluded": True}
    if args.nbd_reference:
        from verify_no_nbd import verify
        file_evidence.update(verify(args, inventory, identity))
    state_evidence = {}
    if args.migration_state:
        if "migration/migration.c" in inventory["sources"]: raise ValueError("old migration state machine remains linked")
        own = inventory["sources"]["migration/lqemu-no-migration-state.c"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"]:
            raise ValueError("unexpected inactive-state notice")
        report = json.loads(args.migration_state.read_text())
        obj = args.dll.parent / "libcommon.a.p/migration_lqemu-no-migration-state.c.obj"
        if (not report["passed"] or report["returncode"] != 0 or report["checks"] != 151 or
            report["dllSha256"] != identity["dllSha256"] or report["stateObjectSha256"] != file_sha(obj) or
            report["fixtureSha256"] != file_sha(ROOT / "engine/integration/qemu-static/migration-state-test.c")):
            raise ValueError("inactive migration contracts are incomplete or belong to other artifacts")
        state_evidence = {"inactiveMigrationContractsSha256": file_sha(args.migration_state), "migrationStateMachineExcluded": True}
    ram_evidence = {}
    if args.ram_contracts:
        if not args.ram_control: raise ValueError("RAM migration QMP controls required")
        excluded = {"migration/" + n for n in ("ram.c", "page_cache.c", "xbzrle.c", "cpu-throttle.c")}
        if excluded & set(inventory["sources"]): raise ValueError("RAM migration implementation remains linked")
        own = inventory["sources"]["migration/lqemu-no-migration-ram.c"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"]:
            raise ValueError("unexpected RAM migration boundary notice")
        report = json.loads(args.ram_contracts.read_text())
        obj = args.dll.parent / "libcommon.a.p/migration_lqemu-no-migration-ram.c.obj"
        if (not report["passed"] or report["returncode"] != 0 or report["checks"] != 167 or not report["ramExcluded"] or
            report["dllSha256"] != identity["dllSha256"] or report["ramObjectSha256"] != file_sha(obj) or
            report["fixtureSha256"] != file_sha(ROOT / "engine/integration/qemu-static/migration-state-test.c")):
            raise ValueError("RAM migration contracts are incomplete or belong to other artifacts")
        report = json.loads(args.ram_control.read_text())
        if not report["passed"] or not report["noRamMigration"] or report["exeSha256"] != identity["exeSha256"]:
            raise ValueError("RAM migration controls belong to another binary")
        rows = report["replies"]
        if report["ramIds"] != [23,24,25] or len(rows) != 27:
            raise ValueError("RAM migration parameter coverage incomplete")
        if "RAM migration is unavailable" not in rows[24].get("error", {}).get("desc", ""):
            raise ValueError("RAM migration cache resize was not rejected")
        if rows[23].get("return") != rows[25].get("return") or "return" not in rows[26]:
            raise ValueError("RAM migration rejection partially changed parameters or quit failed")
        if rows[23]["return"].get("max-bandwidth") == 12345678:
            raise ValueError("RAM migration fixture did not attempt an unrelated parameter change")
        ram_evidence = {"ramMigrationContractsSha256": file_sha(args.ram_contracts), "ramMigrationControlsSha256": file_sha(args.ram_control),
            "ramMigrationImplementationsExcluded": sorted(excluded)}
    postcopy_evidence = {}
    if args.postcopy_contracts:
        if "migration/postcopy-ram.c" in inventory["sources"]: raise ValueError("old postcopy implementation remains linked")
        for section, name in (("sources", "migration/lqemu-no-postcopy.c"), ("includes", "include/migration/misc.h"), ("includes", "include/migration/blocker.h")):
            own = inventory[section][name]
            if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"]:
                raise ValueError("unexpected postcopy/migration boundary notice")
        report = json.loads(args.postcopy_contracts.read_text())
        obj = args.dll.parent / "libcommon.a.p/migration_lqemu-no-postcopy.c.obj"
        if (not report["passed"] or report["returncode"] != 0 or report["checks"] != 185 or not report["postcopyExcluded"] or
            report["dllSha256"] != identity["dllSha256"] or report["postcopyObjectSha256"] != file_sha(obj) or
            report["fixtureSha256"] != file_sha(ROOT / "engine/integration/qemu-static/migration-state-test.c")):
            raise ValueError("postcopy contracts are incomplete or belong to other artifacts")
        postcopy_evidence = {"postcopyContractsSha256": file_sha(args.postcopy_contracts), "postcopyImplementationExcluded": True,
            "ownMigrationBoundaryHeaders": ["include/migration/misc.h", "include/migration/blocker.h"]}
    colo_evidence = {}
    if args.colo_contracts:
        if not args.colo_control: raise ValueError("COLO QMP/startup controls required")
        excluded = {"migration/" + n for n in ("colo.c", "colo-failover.c", "colo-stubs.c")}
        if excluded & set(inventory["sources"]): raise ValueError("old COLO implementation remains linked")
        own = inventory["sources"]["migration/lqemu-no-colo.c"]
        if own["spdx"] != ["GPL-3.0-or-later"]: raise ValueError("unexpected COLO boundary notice")
        report = json.loads(args.colo_contracts.read_text())
        obj = args.dll.parent / "libcommon.a.p/migration_lqemu-no-colo.c.obj"
        if (not report["passed"] or report["returncode"] != 0 or report["checks"] != 197 or not report["coloExcluded"] or
            report["dllSha256"] != identity["dllSha256"] or report["coloObjectSha256"] != file_sha(obj) or
            report["fixtureSha256"] != file_sha(ROOT / "engine/integration/qemu-static/migration-state-test.c")):
            raise ValueError("COLO contracts are incomplete or belong to other artifacts")
        report = json.loads(args.colo_control.read_text())
        if not report["passed"] or not report["noColo"] or report["exeSha256"] != identity["exeSha256"]:
            raise ValueError("COLO control evidence belongs to another binary")
        rows = report["replies"]
        if report["coloIds"] != list(range(23,34)) or len(rows) != 35:
            raise ValueError("COLO coverage incomplete")
        for index in (24,29,30,31,32):
            if "COLO is unavailable" not in rows[index].get("error", {}).get("desc", ""):
                raise ValueError("COLO activation/action was not rejected")
        if rows[23].get("return") != rows[25].get("return") or rows[23].get("return") != rows[27].get("return") or "return" not in rows[26]:
            raise ValueError("COLO refusal changed capabilities or disable failed")
        caps = {row["capability"]: row["state"] for row in rows[23]["return"]}
        if caps.get("x-colo") is not False or caps.get("xbzrle") is not False:
            raise ValueError("COLO fixture did not start with disabled capabilities")
        expected = {"mode": "none", "last-mode": "none", "reason": "none"}
        if any(rows[index].get("return") != expected for index in (28,33)):
            raise ValueError("COLO inactive status changed")
        for prop, message in (("x-colo", "COLO is unavailable"), ("x-multifd", "Multifd is unavailable")):
            rejected = report["startupCapabilityRejections"][prop]
            if rejected["returncode"] == 0 or message not in rejected["stderr"]:
                raise ValueError("excluded capability accepted at startup")
        colo_evidence = {"coloContractsSha256": file_sha(args.colo_contracts), "coloControlsSha256": file_sha(args.colo_control),
            "coloImplementationsExcluded": sorted(excluded)}
    replication_evidence = {}
    if args.replication_contracts:
        if not args.file_io: raise ValueError("replication exclusion requires file I/O rejection evidence")
        excluded = {"replication.c", "block/replication.c", "net/colo.c", "net/colo-compare.c", "net/colo-stubs.c", "net/filter-rewriter.c"}
        if excluded & set(inventory["sources"]): raise ValueError("old replication/proxy implementation remains linked")
        own = inventory["includes"]["net/colo-compare.h"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["object_count"] != 2:
            raise ValueError("unexpected comparison cleanup boundary")
        report = json.loads(args.replication_contracts.read_text())
        obj = args.dll.parent / "libcommon.a.p/migration_lqemu-no-colo.c.obj"
        if (not report["passed"] or report["returncode"] != 0 or report["checks"] != 203 or not report["replicationExcluded"] or
            report["dllSha256"] != identity["dllSha256"] or report["coloObjectSha256"] != file_sha(obj) or
            report["fixtureSha256"] != file_sha(ROOT / "engine/integration/qemu-static/migration-state-test.c")):
            raise ValueError("replication exclusion contracts belong to other artifacts or are incomplete")
        report = json.loads(args.file_io.read_text())
        if not report.get("noReplication"): raise ValueError("block replication refusal not exercised")
        for run in report["runs"]:
            if "Unknown driver 'replication'" not in run.get("replicationRejection", {}).get("desc", ""):
                raise ValueError("block replication driver was not rejected")
            before, after = run["nodesBeforeRejection"], run["nodesAfterRejection"]
            if before != after or not {"source", "target"}.issubset(before) or "denied-replication" in after:
                raise ValueError("replication refusal altered live block nodes")
        replication_evidence = {"replicationExclusionContractsSha256": file_sha(args.replication_contracts), "replicationImplementationsExcluded": sorted(excluded)}
    header_evidence = {}
    if args.migration_header:
        if not all((args.header_reference, args.header_reference_dll, args.header_reference_parameters, args.dirty_bitmap)):
            raise ValueError("central header needs reference artifacts and before/after parameter controls")
        own = inventory["includes"]["migration/migration.h"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 11:
            raise ValueError("unexpected central migration header provenance")
        current = json.loads(args.migration_header.read_text())
        previous = json.loads(args.header_reference.read_text())
        for report in (current, previous):
            if not report["passed"] or report["returncode"] != 0 or report["checks"] != 203 or report["fixtureSha256"] != file_sha(ROOT / "engine/integration/qemu-static/migration-state-test.c"):
                raise ValueError("central header layouts were not measured with the same complete fixture")
        if current["dllSha256"] != identity["dllSha256"] or current["migrationHeaderSha256"] != own["sha256"]:
            raise ValueError("central header contracts belong to another build")
        if previous["dllSha256"] != file_sha(args.header_reference_dll):
            raise ValueError("reference central header DLL identity mismatch")
        original = subprocess.run(["git", "-C", str(args.source), "show", "HEAD:migration/migration.h"], check=True, capture_output=True).stdout.replace(b"\r\n", b"\n")
        if previous["migrationHeaderSha256"] not in (sha(original), sha(original.replace(b"\n", b"\r\n"))):
            raise ValueError("reference state header was not upstream")
        before, after = previous["layout"], current["layout"]
        if (not 0 < after["outgoingBytes"] < before["outgoingBytes"] or not 0 < after["incomingBytes"] < before["incomingBytes"] or
            after["parametersOffset"] == before["parametersOffset"] or after["incomingStatusOffset"] == before["incomingStatusOffset"]):
            raise ValueError("independent header layout/reduction not demonstrated")
        previous_params = json.loads(args.header_reference_parameters.read_text())
        current_params = json.loads(args.dirty_bitmap.read_text())
        if (not previous_params["passed"] or not previous_params["noDirtyBitmap"] or
            previous_params["exeSha256"] != file_sha(args.header_reference_dll.parent / "qemu-system-arm.exe") or
            previous_params["replies"][23]["return"] != current_params["replies"][23]["return"]):
            raise ValueError("central header changed default QMP parameters or reference identity differs")
        header_evidence = {"centralMigrationHeaderIndependent": True, "migrationHeaderContractsSha256": file_sha(args.migration_header),
            "migrationHeaderReferenceContractsSha256": file_sha(args.header_reference), "migrationHeaderReferenceParametersSha256": file_sha(args.header_reference_parameters),
            "stateLayoutBefore": before, "stateLayoutAfter": after}
    topology_evidence = {}
    if args.topology_contracts:
        if not args.topology_reference: raise ValueError("upstream physical topology reference required")
        own = inventory["includes"]["system/lqemu-memory-topology.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected physical topology source provenance")
        source = (args.source / "system/memory.c").read_text()
        selected = source
        if args.publication_contracts:
            selected += (args.source / "system/lqemu-memory-publication.inc").read_text()
        if ('static void render_memory_region(' in source or '#include "lqemu-memory-topology.inc"' not in source or
            'lqemu_render_memory_region(view,' not in selected):
            raise ValueError("original physical view renderer remains or own renderer is not selected")
        if not args.runtime_contracts and not inventory["sources"]["system/memory.c"]["historical_contributions_clause"]:
            raise ValueError("remaining legacy memory code notice was unexpectedly removed")
        current = json.loads(args.topology_contracts.read_text())
        reference = json.loads(args.topology_reference.read_text())
        for report in (current, reference):
            if (not report["passed"] or report["returncode"] != 0 or report["checks"] != (175862 if args.runtime_contracts else 175838 if args.support_contracts else 175670 if args.discard_contracts else 174999 if args.iommu_contracts else 174899 if args.ram_services_contracts else 174815 if args.global_dirty_contracts else 174713 if args.dirty_contracts else 174430 if args.dispatch_contracts else 172741 if args.access_policy_contracts else 172398 if args.address_space_contracts else 172347 if args.region_builders_contracts else 172291 if args.region_init_contracts else 172263 if args.region_state_contracts else 172246 if args.graph_contracts else 172206 if args.coalesced_contracts else 172193 if args.eventfd_contracts else 171926 if args.query_contracts else 171899 if args.listener_contracts else 171748 if args.update_contracts else 171609 if args.publication_contracts else 171579 if args.lookup_contracts else 141397) or report["snapshots"] != 76 or
                report["fixtureSha256"] != file_sha(ROOT / "engine/integration/qemu-static/memory-topology-test.c") or
                report["dllSha256"] != identity["dllSha256"]):
                raise ValueError("physical topology contracts belong to another runtime or are incomplete")
        if current["upstreamMemoryReference"] or not reference["upstreamMemoryReference"]:
            raise ValueError("physical topology implementation comparison missing")
        if any(current[key] != reference[key] for key in ("digest", "fixtureObjectSha256", "runtimeObjectsSha256")):
            raise ValueError("physical maps differ or fixture/non-memory runtime objects changed")
        memory = inventory["sources"]["system/memory.c"]
        if (current["memorySourceSha256"] != memory["sha256"] or current["memoryObject"] not in memory["objects"] or
            current["memoryObjectSha256"] != file_sha(args.dll.parent / current["memoryObject"])):
            raise ValueError("physical topology fixture did not use the installed compiled memory object")
        upstream = subprocess.run(["git", "-C", str(args.source), "show", "HEAD:system/memory.c"], check=True, capture_output=True).stdout
        if reference["memorySourceSha256"] != sha(upstream): raise ValueError("physical topology reference is not upstream")
        topology_evidence = {"physicalTopologyContractsSha256": file_sha(args.topology_contracts),
            "physicalTopologyReferenceContractsSha256": file_sha(args.topology_reference), "physicalViewRendererIndependent": True,
            "remainingMemoryCodeNotApproved": True}
    view_evidence = {}
    if args.view_contracts:
        if not args.topology_contracts or not args.topology_reference:
            raise ValueError("view ownership requires the compared physical topology fixture")
        own = inventory["includes"]["system/lqemu-memory-view.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected immutable view source provenance")
        source = (args.source / "system/memory.c").read_text()
        if '#include "lqemu-memory-view.inc"' not in source or any(marker in source for marker in
            ('static FlatView *flatview_new(', 'static bool flatview_ref(', 'static void flatview_simplify(')):
            raise ValueError("legacy view ownership/compaction remains or own code is not selected")
        selected = source
        if args.publication_contracts:
            selected += (args.source / "system/lqemu-memory-publication.inc").read_text()
        if any(name not in selected for name in ('lqemu_view_create(', 'lqemu_view_acquire(', 'lqemu_view_compact(')):
            raise ValueError("owned view operation not selected")
        if 'lqemu_view_append(view, &range)' not in (args.source / "system/lqemu-memory-topology.inc").read_text():
            raise ValueError("physical renderer does not use the owned view storage")
        report = json.loads(args.view_contracts.read_text())
        if report != json.loads(args.topology_contracts.read_text()): raise ValueError("view/topology evidence differs")
        for evidence in (report, json.loads(args.topology_reference.read_text())):
            if evidence["readerThreads"] != 4 or evidence["readerIterations"] < 1024:
                raise ValueError("concurrent view ownership coverage incomplete")
        view_evidence = {"immutableViewContractsSha256": file_sha(args.view_contracts), "physicalViewOwnershipIndependent": True,
            "concurrentReaderThreads": 4, "minimumReaderIterations": 1024}
    lookup_evidence = {}
    if args.lookup_contracts:
        if not args.view_contracts or json.loads(args.lookup_contracts.read_text()) != json.loads(args.view_contracts.read_text()):
            raise ValueError("lookup requires the compared view/topology fixture")
        own = inventory["includes"]["system/lqemu-memory-lookup.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected interval lookup source provenance")
        source = (args.source / "system/memory.c").read_text()
        selected = (args.source / "system/lqemu-memory-query.inc").read_text() if args.query_contracts else source
        call = 'range = lqemu_view_lookup(view, query);' if args.query_contracts else 'fr = lqemu_view_lookup(view, range);'
        if ('#include "lqemu-memory-lookup.inc"' not in source or call not in selected or
            'static int cmp_flatrange_addr(' in source or 'static FlatRange *flatview_lookup(' in source):
            raise ValueError("legacy interval lookup remains or own lookup is not selected")
        lookup_evidence = {"physicalViewLookupIndependent": True, "intervalLookupContractsSha256": file_sha(args.lookup_contracts)}
    publication_evidence = {}
    if args.publication_contracts:
        if not args.lookup_contracts or json.loads(args.publication_contracts.read_text()) != json.loads(args.lookup_contracts.read_text()):
            raise ValueError("publication requires the compared lookup/view/topology fixture")
        own = inventory["includes"]["system/lqemu-memory-publication.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected view publication source provenance")
        source = (args.source / "system/memory.c").read_text()
        selected = source
        if args.update_contracts:
            selected += (args.source / "system/lqemu-memory-updates.inc").read_text()
        if ('#include "lqemu-memory-publication.inc"' not in source or 'lqemu_view_cache_rebuild();' not in selected or
            source.count('lqemu_view_publish(as);') != (0 if args.address_space_contracts else 1 if args.update_contracts else 2) or any(marker in source for marker in
                ('static GHashTable *flat_views;', 'static void flatviews_init(', 'static void flatviews_reset(',
                 'static void address_space_set_flatview(', 'static FlatView *generate_memory_topology(',
                 'static MemoryRegion *memory_region_get_flatview_root('))):
            raise ValueError("legacy view cache/publication remains or own implementation is not selected")
        for path in (args.publication_contracts, args.topology_reference):
            if not json.loads(path.read_text()).get("publicationContracts"):
                raise ValueError("shared cache and listener publication contracts missing")
        publication_evidence = {"physicalViewPublicationIndependent": True,
            "viewPublicationContractsSha256": file_sha(args.publication_contracts)}
    update_evidence = {}
    if args.update_contracts:
        if not args.publication_contracts or json.loads(args.update_contracts.read_text()) != json.loads(args.publication_contracts.read_text()):
            raise ValueError("updates require the compared publication/view/topology fixture")
        own = inventory["includes"]["system/lqemu-memory-updates.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected ordered update source provenance")
        source = (args.source / "system/memory.c").read_text()
        if ('#include "lqemu-memory-updates.inc"' not in source or any(marker in source for marker in
            ('static void address_space_update_topology_pass(', 'static bool flatrange_equal(',
             'static unsigned memory_region_transaction_depth;', 'void memory_region_transaction_begin(',
             'void memory_region_transaction_commit('))):
            raise ValueError("legacy map deltas/transactions remain or own code is not selected")
        publication = (args.source / "system/lqemu-memory-publication.inc").read_text()
        if publication.count('lqemu_view_notify(space, before, next,') != 2:
            raise ValueError("publication does not use both ordered delta passes")
        for path in (args.update_contracts, args.topology_reference):
            if not json.loads(path.read_text()).get("updateContracts"):
                raise ValueError("listener priority/logging/eventfd transaction contracts missing")
        update_evidence = {"physicalViewUpdatesIndependent": True,
            "viewUpdateContractsSha256": file_sha(args.update_contracts)}
    listener_evidence = {}
    if args.listener_contracts:
        if not args.update_contracts or json.loads(args.listener_contracts.read_text()) != json.loads(args.update_contracts.read_text()):
            raise ValueError("listeners require the compared updates/publication/view/topology fixture")
        own = inventory["includes"]["system/lqemu-memory-listeners.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected listener membership source provenance")
        source = (args.source / "system/memory.c").read_text()
        if ('#include "lqemu-memory-listeners.inc"' not in source or any(marker in source for marker in
            ('static void listener_add_address_space(', 'static void listener_del_address_space(',
             'void memory_listener_register(', 'void memory_listener_unregister(', 'void address_space_remove_listeners('))):
            raise ValueError("legacy listener membership remains or own code is not selected")
        for path in (args.listener_contracts, args.topology_reference):
            if 'memory listeners: replay=3 equalPriority=1 reregister=1 idempotent=1 bulk=1' not in json.loads(path.read_text())["output"]:
                raise ValueError("listener replay/priority/teardown coverage missing")
        listener_evidence = {"physicalViewListenerMembershipIndependent": True,
            "viewListenerContractsSha256": file_sha(args.listener_contracts)}
    query_evidence = {}
    if args.query_contracts:
        if not args.listener_contracts or json.loads(args.query_contracts.read_text()) != json.loads(args.listener_contracts.read_text()):
            raise ValueError("queries require the compared listener/update/publication/view/topology fixture")
        own = inventory["includes"]["system/lqemu-memory-query.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected physical view query source provenance")
        source = (args.source / "system/memory.c").read_text()
        if ('#include "lqemu-memory-query.inc"' not in source or any(marker in source for marker in
            ('static AddressSpace *memory_region_to_address_space(', 'FlatView *address_space_get_flatview(',
             'void flatview_for_each_range(', 'static MemoryRegionSection memory_region_find_rcu(',
             'MemoryRegionSection memory_region_find(', 'MemoryRegionSection *memory_region_section_new_copy(',
             'void memory_region_section_free_copy(', 'bool memory_region_present('))):
            raise ValueError("legacy view queries/handles remain or own code is not selected")
        for path in (args.query_contracts, args.topology_reference):
            if 'memory queries: relative=2 copyShapes=4 retained=1 earlyStop=1 empty=1' not in json.loads(path.read_text())["output"]:
                raise ValueError("relative/retained copy/iteration query coverage missing")
        query_evidence = {"physicalViewQueriesIndependent": True, "viewQueryContractsSha256": file_sha(args.query_contracts)}
    eventfd_evidence = {}
    if args.eventfd_contracts:
        if not args.query_contracts or json.loads(args.eventfd_contracts.read_text()) != json.loads(args.query_contracts.read_text()):
            raise ValueError("memory eventfds require the compared query/listener/update/view fixture")
        for name in ("memory-eventfd-key.inc", "memory-eventfds.inc"):
            own = inventory["includes"]["system/lqemu-" + name]
            if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
                raise ValueError("unexpected memory eventfd source provenance")
        source = (args.source / "system/memory.c").read_text()
        initializer = (args.source / "system/lqemu-memory-address-space.inc").read_text() if args.address_space_contracts else source
        refresh = 'lqemu_events_refresh(space);' if args.address_space_contracts else 'lqemu_events_refresh(as);'
        event_dispatch = (args.source / "system/lqemu-memory-dispatch.inc").read_text() if args.dispatch_contracts else source
        match_call = 'lqemu_event_matches(&query, &region->ioeventfds[index])' if args.dispatch_contracts else 'lqemu_event_matches(&ioeventfd, &mr->ioeventfds[i])'
        if (any('#include "lqemu-' + name + '"' not in source for name in ("memory-eventfd-key.inc", "memory-eventfds.inc")) or
            match_call not in event_dispatch or refresh not in initializer or
            any(marker in source for marker in ('static bool memory_region_ioeventfd_before(',
                'static bool memory_region_ioeventfd_equal(', 'static void address_space_add_del_ioeventfds(',
                'static void address_space_update_ioeventfds(', 'void memory_region_add_eventfd(', 'void memory_region_del_eventfd('))):
            raise ValueError("legacy eventfd registration/projection remains or own code is not selected")
        if (args.source / "system/lqemu-memory-updates.inc").read_text().count('lqemu_events_refresh(space);') != 2:
            raise ValueError("topology and event-only transactions do not both refresh own registrations")
        for path in (args.eventfd_contracts, args.topology_reference):
            if 'memory eventfds: alias=2 duplicate=1 wildcard=1 endian=1 signals=4 filter=1 remap=1' not in json.loads(path.read_text())["output"]:
                raise ValueError("memory eventfd alias/signal/filter/endian coverage missing")
        eventfd_evidence = {"memoryEventRegistrationIndependent": True, "memoryEventContractsSha256": file_sha(args.eventfd_contracts)}
    coalesced_evidence = {}
    if args.coalesced_contracts:
        if not args.eventfd_contracts or json.loads(args.coalesced_contracts.read_text()) != json.loads(args.eventfd_contracts.read_text()):
            raise ValueError("coalesced I/O requires the compared full memory fixture")
        own = inventory["includes"]["system/lqemu-memory-coalesced.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected coalesced MMIO source provenance")
        source = (args.source / "system/memory.c").read_text()
        if ('#include "lqemu-memory-coalesced.inc"' not in source or any(marker in source for marker in
            ('static void flat_range_coalesced_io_notify(', 'static void flat_range_coalesced_io_del(',
             'static void flat_range_coalesced_io_add(', 'flat_range_coalesced_io_notify_listener_add_del(',
             'static void memory_region_update_coalesced_range(', 'void memory_region_set_coalescing(',
             'void memory_region_add_coalescing(', 'void memory_region_clear_coalescing(',
             'void memory_region_set_flush_coalesced(', 'void memory_region_clear_flush_coalesced('))):
            raise ValueError("legacy coalesced I/O remains or own code is not selected")
        current = json.loads(args.coalesced_contracts.read_text())
        reference = json.loads(args.topology_reference.read_text())
        if (not current.get('coalescedReplayComplete') or reference.get('coalescedReplayComplete') is not False or
            'memory coalesced: clipping=1 live=1 flush=1 replay=legacy-gap' not in reference['output']):
            raise ValueError("upstream replay omission and its correction were not explicitly demonstrated")
        coalesced_evidence = {"coalescedMemoryRegistrationIndependent": True,
            "coalescedReplayGapCorrected": True, "coalescedContractsSha256": file_sha(args.coalesced_contracts)}
    graph_evidence = {}
    if args.graph_contracts:
        if not args.coalesced_contracts or json.loads(args.graph_contracts.read_text()) != json.loads(args.coalesced_contracts.read_text()):
            raise ValueError("hierarchy mutations require the compared full memory fixture")
        own = inventory["includes"]["system/lqemu-memory-graph.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected mutable hierarchy source provenance")
        source = (args.source / "system/memory.c").read_text()
        if ('#include "lqemu-memory-graph.inc"' not in source or any(marker in source for marker in
            ('static void memory_region_update_container_subregions(', 'static void memory_region_add_subregion_common(',
             'static void memory_region_readd_subregion(', 'void memory_region_add_subregion(',
             'void memory_region_add_subregion_overlap(', 'void memory_region_del_subregion(',
             'void memory_region_set_enabled(', 'void memory_region_set_size(', 'void memory_region_set_address(',
             'void memory_region_set_alias_offset(', 'void memory_region_set_unmergeable('))):
            raise ValueError("legacy hierarchy mutation remains or own code is not selected")
        for path in (args.graph_contracts, args.topology_reference):
            if 'memory graph: priority=1 tieMove=1 aliases=2 counts=1 noop=1 sizes=2 disabled=1' not in json.loads(path.read_text())["output"]:
                raise ValueError("hierarchy priority/alias/move/size coverage missing")
        graph_evidence = {"memoryHierarchyMutationsIndependent": True, "memoryGraphContractsSha256": file_sha(args.graph_contracts)}
    region_state_evidence = {}
    if args.region_state_contracts:
        if not args.graph_contracts or json.loads(args.region_state_contracts.read_text()) != json.loads(args.graph_contracts.read_text()):
            raise ValueError("region state requires the compared full memory fixture")
        own = inventory["includes"]["system/lqemu-memory-region-state.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected region ownership/state source provenance")
        source = (args.source / "system/memory.c").read_text()
        if ('#include "lqemu-memory-region-state.inc"' not in source or not re.search(r'\.instance_finalize\s*=\s*memory_region_finalize\b', source) or
            any(marker in source for marker in ('static void memory_region_finalize(', 'Object *memory_region_owner(',
                'void memory_region_ref(', 'void memory_region_unref(', 'uint64_t memory_region_size(',
                'const char *memory_region_name(', 'bool memory_region_is_ram_device(', 'bool memory_region_is_protected(',
                'bool memory_region_has_guest_memfd(', 'void memory_region_set_readonly(',
                'void memory_region_set_nonvolatile(', 'void memory_region_rom_device_set_romd('))):
            raise ValueError("legacy region state/lifetime remains or own code is not selected")
        for path in (args.region_state_contracts, args.topology_reference):
            if 'memory region state: owned=2 finalized=2 deferred=1 attributes=1 permanent=1' not in json.loads(path.read_text())["output"]:
                raise ValueError("actual owner retention/finalization/attribute coverage missing")
        region_state_evidence = {"memoryRegionOwnershipStateIndependent": True,
            "regionStateContractsSha256": file_sha(args.region_state_contracts)}
    region_init_evidence = {}
    if args.region_init_contracts:
        if not args.region_state_contracts or json.loads(args.region_init_contracts.read_text()) != json.loads(args.region_state_contracts.read_text()):
            raise ValueError("region construction requires the compared full memory fixture")
        own = inventory["includes"]["system/lqemu-memory-region-init.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected region construction source provenance")
        source = (args.source / "system/memory.c").read_text()
        iommu_init = (args.source / "system/lqemu-memory-iommu.inc").read_text() if args.iommu_contracts else source
        if ('#include "lqemu-memory-region-init.inc"' not in source or not re.search(r'\.instance_init\s*=\s*lqemu_region_bootstrap\b', source) or
            'lqemu_region_initialize(' not in iommu_init or any(marker in source for marker in
                ('static void memory_region_destructor_none(', 'static void memory_region_destructor_ram(',
                 'static bool memory_region_need_escape(', 'static char *memory_region_escape_name(',
                 'static void memory_region_do_init(', 'void memory_region_init(',
                 'static void memory_region_get_container(', 'static Object *memory_region_resolve_container(',
                 'static void memory_region_get_priority(', 'static void memory_region_get_size(', 'static void memory_region_initfn('))):
            raise ValueError("legacy region construction remains or own code is not selected")
        if not args.iommu_contracts and 'static void iommu_memory_region_initfn(' not in source:
            raise ValueError("unrelated IOMMU initializer unexpectedly changed")
        for path in (args.region_init_contracts, args.topology_reference):
            if 'memory region init: escape=1 duplicate=1 properties=4 readonly=3 defaults=1 lazy=1' not in json.loads(path.read_text())["output"]:
                raise ValueError("region name/default/property construction coverage missing")
        region_init_evidence = {"memoryRegionConstructionIndependent": True,
            "regionInitContractsSha256": file_sha(args.region_init_contracts)}
    builders_evidence = {}
    if args.region_builders_contracts:
        if not args.region_init_contracts or json.loads(args.region_builders_contracts.read_text()) != json.loads(args.region_init_contracts.read_text()):
            raise ValueError("typed builders require the compared full memory fixture")
        own = inventory["includes"]["system/lqemu-memory-region-builders.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected typed region builder source provenance")
        source = (args.source / "system/memory.c").read_text()
        if ('#include "lqemu-memory-region-builders.inc"' not in source or any(marker in source for marker in
            ('static uint8_t memory_region_ops_plain_sizes(', 'void memory_region_init_io(',
             'bool memory_region_init_ram_nomigrate(', 'bool memory_region_init_ram_flags_nomigrate(',
             'bool memory_region_init_resizeable_ram(', 'bool memory_region_init_ram_from_file(',
             'bool memory_region_init_ram_from_fd(', 'void memory_region_init_ram_ptr(',
             'void memory_region_init_ram_device_ptr(', 'void memory_region_init_alias(',
             'bool memory_region_init_rom_nomigrate(', 'bool memory_region_init_rom_device_nomigrate('))):
            raise ValueError("legacy typed region constructors remain or own code is not selected")
        for path in (args.region_builders_contracts, args.topology_reference):
            if 'memory region builders: ioMasks=10 ram=4 rom=2 alias=1 resize=1 external=2' not in json.loads(path.read_text())["output"]:
                raise ValueError("typed IO/RAM/ROM/alias/pointer/resize coverage missing")
        builders_evidence = {"typedMemoryRegionBuildersIndependent": True,
            "regionBuildersContractsSha256": file_sha(args.region_builders_contracts), "ramBlockBackendStillExisting": True}
    address_space_evidence = {}
    if args.address_space_contracts:
        if not args.region_builders_contracts or json.loads(args.address_space_contracts.read_text()) != json.loads(args.region_builders_contracts.read_text()):
            raise ValueError("address spaces require the compared full memory fixture")
        own = inventory["includes"]["system/lqemu-memory-address-space.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected address-space lifetime source provenance")
        source = (args.source / "system/memory.c").read_text()
        if ('#include "lqemu-memory-address-space.inc"' not in source or any(marker in source for marker in
            ('void address_space_init(', 'static void do_address_space_destroy(', 'void address_space_destroy('))):
            raise ValueError("legacy address-space lifetime remains or own code is not selected")
        implementation = (args.source / "system/lqemu-memory-address-space.inc").read_text()
        if 'lqemu_view_publish(space);' not in implementation or 'lqemu_space_release_cache(key);' not in implementation:
            raise ValueError("address-space publication/cache release not selected")
        current = json.loads(args.address_space_contracts.read_text())
        reference = json.loads(args.topology_reference.read_text())
        if (not current.get('addressSpaceCacheReleased') or reference.get('addressSpaceCacheReleased') is not False or
            'memory address space: cycles=4 shared=1 retained=1 embedded=1 emptyOwner=1 cache=legacy-retention' not in reference['output']):
            raise ValueError("shared/retained space teardown and upstream cache retention were not explicitly demonstrated")
        address_space_evidence = {"addressSpaceLifetimeIndependent": True, "unusedViewCacheRetentionCorrected": True,
            "addressSpaceContractsSha256": file_sha(args.address_space_contracts)}
    tree_evidence = {}
    if args.no_memory_tree:
        if not args.memory_tree_reference_dll or not args.memory_tree_reference:
            raise ValueError("memory-tree exclusion requires the previously accepted DLL reference")
        source = (args.source / "system/memory.c").read_text()
        if ((not args.runtime_contracts and 'HMP memory-tree diagnostics are excluded from the MCU profile.' not in source) or
            any(marker in source for marker in ('static const char *memory_region_type(', 'mtree_info(',
                'mtree_print_mr(', 'mtree_print_flatview(', 'mtree_info_as(', '#include "qemu/qemu-print.h"'))):
            raise ValueError("HMP memory-tree implementation remains in physical memory")
        memory = inventory["sources"]["system/memory.c"]
        if len(memory["objects"]) != 1: raise ValueError("physical memory object is not unique")
        paths = [args.dll.parent / memory["objects"][0], args.dll, args.exe]
        for path in paths:
            run = subprocess.run(['nm', '--defined-only', str(path)], check=True, capture_output=True, text=True)
            symbols = {line.split()[-1].lstrip('_') for line in run.stdout.splitlines() if line.split()}
            if 'memory_region_find' not in symbols: raise ValueError("symbol table lacks retained memory entry: " + str(path))
            if 'mtree_info' in symbols:
                raise ValueError("HMP memory-tree entry symbol still compiled: " + str(path))
        reference = json.loads(args.memory_tree_reference.read_text())
        before = file_sha(args.memory_tree_reference_dll)
        if not reference['passed'] or reference['dllSha256'] != before or before == identity['dllSha256']:
            raise ValueError("memory-tree baseline does not match its previously accepted binary")
        run = subprocess.run(['nm', '--defined-only', str(args.memory_tree_reference_dll)], check=True, capture_output=True, text=True)
        symbols = {line.split()[-1].lstrip('_') for line in run.stdout.splitlines() if line.split()}
        if not {'mtree_info', 'memory_region_find'} <= symbols: raise ValueError("memory-tree baseline entry missing")
        if 'monitor/hmp-cmds.c' in inventory['sources']: raise ValueError("HMP memory-tree consumer still linked")
        tree_evidence = {"hmpMemoryTreeExcluded": True, "memoryTreeSymbolAbsentInObjectDllExe": True,
            "memoryTreeReferenceDllSha256": before, "memoryTreeReferenceAcceptanceSha256": file_sha(args.memory_tree_reference)}
    policy_evidence = {}
    if args.access_policy_contracts:
        if not args.address_space_contracts or json.loads(args.access_policy_contracts.read_text()) != json.loads(args.address_space_contracts.read_text()):
            raise ValueError("access policy requires the compared full memory fixture")
        own = inventory["includes"]["system/lqemu-memory-access-policy.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected access policy source provenance")
        source = (args.source / "system/memory.c").read_text()
        entry = (args.source / "system/lqemu-memory-dispatch.inc").read_text() if args.dispatch_contracts else source
        read_fallback = '*value = lqemu_unassigned_read(region, address, size);' if args.dispatch_contracts else '*pval = lqemu_unassigned_read(mr, addr, size);'
        write_fallback = 'lqemu_unassigned_write(region, address, value, size);' if args.dispatch_contracts else 'lqemu_unassigned_write(mr, addr, data, size);'
        if ('#include "lqemu-memory-access-policy.inc"' not in source or
            read_fallback not in entry or write_fallback not in entry or any(marker in source for marker in
                ('static uint64_t unassigned_mem_read(', 'static void unassigned_mem_write(',
                 'static bool unassigned_mem_accepts(', 'const MemoryRegionOps unassigned_mem_ops =',
                 'static uint64_t memory_region_ram_device_read(', 'static void memory_region_ram_device_write(',
                 'static const MemoryRegionOps ram_device_mem_ops', 'bool memory_region_access_valid('))):
            raise ValueError("legacy access policy/RAM-device callbacks remain or own code is not selected")
        if 'region->ops = &lqemu_ram_device_ops;' not in (args.source / "system/lqemu-memory-region-builders.inc").read_text():
            raise ValueError("RAM-device constructor does not select own callbacks")
        for path in (args.access_policy_contracts, args.topology_reference):
            if 'memory access policy: cases=20 attrs=4 reconfig=1 rejects=2 unassigned=2 ramWidths=4 unaligned=8' not in json.loads(path.read_text())["output"]:
                raise ValueError("MMIO policy/attribute/unassigned/RAM-device coverage missing")
        policy_evidence = {"memoryAccessPolicyIndependent": True, "ramDeviceCallbacksIndependent": True,
            "memoryAccessPolicyContractsSha256": file_sha(args.access_policy_contracts)}
    dispatch_evidence = {}
    if args.dispatch_contracts:
        if not args.access_policy_contracts or json.loads(args.dispatch_contracts.read_text()) != json.loads(args.access_policy_contracts.read_text()):
            raise ValueError("dispatch requires the compared full memory fixture")
        for name in ("memory-access-engine.inc", "memory-dispatch.inc"):
            own = inventory["includes"]["system/lqemu-" + name]
            if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
                raise ValueError("unexpected MMIO engine/dispatch source provenance")
        source = (args.source / "system/memory.c").read_text()
        if (any('#include "lqemu-' + name + '"' not in source for name in ("memory-access-engine.inc", "memory-dispatch.inc")) or
            any(marker in source for marker in ('static bool memory_region_big_endian(', 'static void adjust_endianness(',
                'static inline void memory_region_shift_read_access(', 'static inline uint64_t memory_region_shift_write_access(',
                'static hwaddr memory_region_to_absolute_addr(', 'static int get_cpu_index(',
                'memory_region_read_accessor(', 'memory_region_write_accessor(', 'memory_region_read_with_attrs_accessor(',
                'memory_region_write_with_attrs_accessor(', 'static __thread MemReentrancyGuard *engaged_guards;',
                'void memory_region_accesses_abandoned(', 'static MemTxResult access_with_adjusted_size(',
                'static MemTxResult memory_region_dispatch_read1(', 'static bool memory_region_dispatch_write_eventfds(',
                'MemTxResult memory_region_dispatch_read(', 'MemTxResult memory_region_dispatch_write('))):
            raise ValueError("legacy MMIO access engine remains or own code is not selected")
        for path in (args.dispatch_contracts, args.topology_reference):
            report = json.loads(path.read_text())
            if any(marker not in report['output'] for marker in (
                'memory dispatch values: matrix=128 widen=2 aliases=2 attrs=1 errors=1',
                'memory dispatch guards: self=1 bypass=2 crossDevice=1 abandon=2 recover=1')):
                raise ValueError("MMIO composition/endian/error/guard/abandonment coverage missing")
        dispatch_evidence = {"memoryDispatchEngineIndependent": True, "memoryDispatchContractsSha256": file_sha(args.dispatch_contracts)}
    dirty_evidence = {}
    if args.dirty_contracts:
        if not args.dispatch_contracts or json.loads(args.dirty_contracts.read_text()) != json.loads(args.dispatch_contracts.read_text()):
            raise ValueError("dirty tracking requires the compared full memory fixture")
        own = inventory["includes"]["system/lqemu-memory-dirty.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected region dirty tracking source provenance")
        source = (args.source / "system/memory.c").read_text()
        if ('#include "lqemu-memory-dirty.inc"' not in source or any(marker in source for marker in (
            'uint8_t memory_region_get_dirty_log_mask(', 'bool memory_region_is_logging(',
            'void memory_region_set_log(', 'void memory_region_set_dirty(',
            'static void memory_region_sync_dirty_bitmap(', 'void memory_region_clear_dirty_bitmap(',
            'DirtyBitmapSnapshot *memory_region_snapshot_and_clear_dirty(',
            'bool memory_region_snapshot_get_dirty(', 'void memory_region_reset_dirty('))):
            raise ValueError("legacy region dirty tracking remains or own code is not selected")
        for path in (args.dirty_contracts, args.topology_reference):
            if 'memory dirty: aliases=2 listeners=3 nesting=1 clipping=4 sync=2 snapshot=3 reset=1' not in json.loads(path.read_text())["output"]:
                raise ValueError("region dirty policy/listener/snapshot/reset coverage missing")
        dirty_evidence = {"memoryRegionDirtyTrackingIndependent": True,
            "memoryDirtyContractsSha256": file_sha(args.dirty_contracts)}
    global_dirty_evidence = {}
    if args.global_dirty_contracts:
        if not args.dirty_contracts or json.loads(args.global_dirty_contracts.read_text()) != json.loads(args.dirty_contracts.read_text()):
            raise ValueError("global dirty lifecycle requires the compared full memory fixture")
        own = inventory["includes"]["system/lqemu-memory-dirty-global.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected global dirty lifecycle source provenance")
        source = (args.source / "system/memory.c").read_text()
        if ('#include "lqemu-memory-dirty-global.inc"' not in source or any(marker in source for marker in (
            'void memory_global_dirty_log_sync(', 'void memory_global_after_dirty_log_sync(',
            'static unsigned int postponed_stop_flags;', 'static VMChangeStateEntry *vmstate_change;',
            'static bool memory_global_dirty_log_do_start(', 'bool memory_global_dirty_log_start(',
            'static void memory_global_dirty_log_do_stop(', 'static void memory_global_dirty_log_stop_postponed_run(',
            'static void memory_vm_change_state_handler(', 'void memory_global_dirty_log_stop('))):
            raise ValueError("legacy global dirty lifecycle remains or own code is not selected")
        for path in (args.global_dirty_contracts, args.topology_reference):
            if 'memory global dirty: rollback=2 reasons=3 replay=1 postponed=1 cancel=2 restart=1' not in json.loads(path.read_text())["output"]:
                raise ValueError("global dirty activation/rollback/replay/postponed-stop coverage missing")
        global_dirty_evidence = {"memoryGlobalDirtyLifecycleIndependent": True,
            "memoryGlobalDirtyContractsSha256": file_sha(args.global_dirty_contracts)}
    ram_services_evidence = {}
    if args.ram_services_contracts:
        if not args.global_dirty_contracts or json.loads(args.ram_services_contracts.read_text()) != json.loads(args.global_dirty_contracts.read_text()):
            raise ValueError("RAM services require the compared full memory fixture")
        own = inventory["includes"]["system/lqemu-memory-ram.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected RAM services source provenance")
        source = (args.source / "system/memory.c").read_text()
        if ('#include "lqemu-memory-ram.inc"' not in source or any(marker in source for marker in (
            'int memory_region_get_fd(', 'void *memory_region_get_ram_ptr(',
            'MemoryRegion *memory_region_from_host(', 'ram_addr_t memory_region_get_ram_addr(',
            'void memory_region_ram_resize(', 'void memory_region_msync(', 'void memory_region_writeback(',
            'bool memory_region_init_ram(', 'bool memory_region_init_ram_guest_memfd(',
            'bool memory_region_init_rom(', 'bool memory_region_init_rom_device('))):
            raise ValueError("legacy RAM services remain or own code is not selected")
        for path in (args.ram_services_contracts, args.topology_reference):
            if 'memory RAM services: aliases=2 host=5 miss=1 resize=3 errors=2 registration=6 sync=anonymous' not in json.loads(path.read_text())["output"]:
                raise ValueError("RAM alias/host/resize/registration coverage missing")
        ram_services_evidence = {"memoryRamServicesIndependent": True,
            "memoryRamServicesContractsSha256": file_sha(args.ram_services_contracts)}
    iommu_evidence = {}
    if args.iommu_contracts:
        if not args.ram_services_contracts or json.loads(args.iommu_contracts.read_text()) != json.loads(args.ram_services_contracts.read_text()):
            raise ValueError("IOMMU policy requires the compared full memory fixture")
        own = inventory["includes"]["system/lqemu-memory-iommu.inc"]
        if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
            raise ValueError("unexpected IOMMU policy source provenance")
        source = (args.source / "system/memory.c").read_text()
        if ('#include "lqemu-memory-iommu.inc"' not in source or
            not re.search(r'\.instance_init\s*=\s*lqemu_iommu_bootstrap', source) or
            any(marker in source for marker in ('static void iommu_memory_region_initfn(',
                'void memory_region_init_iommu(', 'static int memory_region_update_iommu_notify_flags(',
                'int memory_region_register_iommu_notifier(', 'uint64_t memory_region_iommu_get_min_page_size(',
                'void memory_region_iommu_replay(', 'void memory_region_unregister_iommu_notifier(',
                'void memory_region_notify_iommu_one(', 'void memory_region_unmap_iommu_notifier_range(',
                'void memory_region_notify_iommu(', 'int memory_region_iommu_get_attr(',
                'int memory_region_iommu_attrs_to_index(', 'int memory_region_iommu_num_indexes('))):
            raise ValueError("legacy IOMMU policy remains or own code is not selected")
        for path in (args.iommu_contracts, args.topology_reference):
            if 'memory IOMMU: aliases=2 flags=7 reject=1 filter=3 order=2 clip=1 replay=4 defaults=4 attrs=1' not in json.loads(path.read_text())["output"]:
                raise ValueError("IOMMU notifier/replay/optional-method coverage missing")
        iommu_evidence = {"memoryIommuPolicyIndependent": True,
            "memoryIommuContractsSha256": file_sha(args.iommu_contracts)}
    discard_evidence = {}
    if args.discard_contracts:
        if not args.iommu_contracts or json.loads(args.discard_contracts.read_text()) != json.loads(args.iommu_contracts.read_text()):
            raise ValueError("discard/translation policy requires the compared full memory fixture")
        for name in ("memory-discard.inc", "memory-iommu-translate.inc"):
            own = inventory["includes"]["system/lqemu-" + name]
            if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
                raise ValueError("unexpected discard/translation source provenance")
        source = (args.source / "system/memory.c").read_text()
        if (any('#include "lqemu-' + name + '"' not in source for name in ("memory-discard.inc", "memory-iommu-translate.inc")) or
            any(marker in source for marker in ('RamDiscardManager *memory_region_get_ram_discard_manager(',
                'void memory_region_set_ram_discard_manager(', 'uint64_t ram_discard_manager_get_min_granularity(',
                'bool ram_discard_manager_is_populated(', 'int ram_discard_manager_replay_populated(',
                'void ram_discard_manager_replay_discarded(', 'void ram_discard_manager_register_listener(',
                'void ram_discard_manager_unregister_listener(', 'bool memory_get_xlat_addr('))):
            raise ValueError("legacy discard/translation policy remains or own code is not selected")
        for path in (args.discard_contracts, args.topology_reference):
            if 'memory discard/translation: replay=3 listener=1 population=2 translations=6 optional=16 failures=5 outputs=atomic' not in json.loads(path.read_text())["output"]:
                raise ValueError("discard/translation replay/listener/population/output/failure coverage missing")
        discard_evidence = {"memoryDiscardBridgeIndependent": True,
            "memoryIommuTranslationPolicyIndependent": True,
            "memoryDiscardContractsSha256": file_sha(args.discard_contracts)}
    support_evidence = {}
    if args.support_contracts:
        if not args.discard_contracts or json.loads(args.support_contracts.read_text()) != json.loads(args.discard_contracts.read_text()):
            raise ValueError("private support requires the compared full memory fixture")
        for name in ("memory-private.inc", "memory-notifications.inc"):
            own = inventory["includes"]["system/lqemu-" + name]
            if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or own["object_count"] != 1:
                raise ValueError("unexpected private support source provenance")
        source = (args.source / "system/memory.c").read_text()
        if (any('#include "lqemu-' + name + '"' not in source for name in ("memory-private.inc", "memory-notifications.inc")) or
            any(marker in source for marker in ('typedef struct AddrRange AddrRange;', 'struct AddrRange {',
                'static AddrRange addrrange_make(', 'static Int128 addrrange_end(', 'static bool addrrange_contains(',
                'static bool addrrange_intersects(', 'enum ListenerDirection', '#define MEMORY_LISTENER_',
                'struct FlatRange {', 'struct CoalescedMemoryRange {', 'struct MemoryRegionIoeventfd {',
                '#define FOR_EACH_FLAT_RANGE', 'section_from_flat_range('))):
            raise ValueError("legacy private structures/helpers/macros remain or own code is not selected")
        for name in inventory["includes"]:
            if not name.startswith('system/lqemu-memory-') or not name.endswith('.inc'):
                continue
            path = args.source / name
            implementation = path.read_text()
            if any(marker in implementation for marker in ('MEMORY_LISTENER_', 'section_from_flat_range(', 'addrrange_', 'AddrRange')):
                raise ValueError("own memory unit still requires legacy support: " + path.name)
        for path in (args.support_contracts, args.topology_reference):
            if 'memory support: spaces=2 sparse=1 mapping=1 logging=2 coalesced=2 eventfd=2 points=4' not in json.loads(path.read_text())["output"]:
                raise ValueError("typed notification/payload/order/point-boundary coverage missing")
        support_evidence = {"memoryPrivateSupportIndependent": True,
            "memoryTypedNotificationsIndependent": True,
            "memorySupportContractsSha256": file_sha(args.support_contracts)}
    runtime_evidence = {}
    if args.runtime_contracts:
        if not args.support_contracts or json.loads(args.runtime_contracts.read_text()) != json.loads(args.support_contracts.read_text()):
            raise ValueError("owned memory root requires the compared full memory fixture")
        own = inventory["sources"]["system/memory.c"]
        project_name = "engine/integration/qemu-static/memory-runtime.c"
        project_source = ROOT / project_name
        expected = file_sha(project_source)
        if (own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or len(own["objects"]) != 1 or
            own["sha256"] != expected or manifest["sources"].get(project_name) != expected):
            raise ValueError("compiled memory root is not the exact project-owned source")
        source = (args.source / "system/memory.c").read_text()
        if (any(marker in source for marker in ('static const TypeInfo memory_region_info',
                'static const TypeInfo iommu_memory_region_info', 'static const TypeInfo ram_discard_manager_info',
                'static void memory_register_types(', 'uint64_t memory_region_get_alignment(', 'bool memory_region_is_mapped(')) or
            'type_init(lqemu_memory_register)' not in source or 'type_register_static(&lqemu_memory_types[index]);' not in source):
            raise ValueError("legacy root/getters/registration remain or own registration is not selected")
        state = (args.source / "system/lqemu-memory-region-state.inc").read_text()
        if 'uint64_t memory_region_get_alignment(' not in state or 'bool memory_region_is_mapped(' not in state:
            raise ValueError("remaining region getters are not in the owned state unit")
        for path in (args.runtime_contracts, args.topology_reference):
            if 'memory runtime: types=3 parents=3 abstract=3 instance=1 aliasDepth=2 disabled=1 direct=1 alignment=default' not in json.loads(path.read_text())["output"]:
                raise ValueError("QOM root registration/graph visibility/getter coverage missing")
        retained_headers = {name: inventory["includes"][name]["sha256"] for name in
                            ("include/exec/memory.h", "include/exec/memory-internal.h")}
        runtime_evidence = {"memoryRuntimeCompositionIndependent": True, "memoryRootSourceSha256": expected,
            "memoryRuntimeContractsSha256": file_sha(args.runtime_contracts),
            "retainedMemoryHeaderDependencies": retained_headers,
            "memoryHeaderAndBackendApprovalPending": True}
    memory_api_evidence = {}
    if args.memory_api_contracts:
        if not args.runtime_contracts or not all((args.memory_api_reference, args.memory_api_reference_acceptance, args.memory_api_reference_dir)):
            raise ValueError("memory API replacement requires full runtime and preserved producer evidence")
        from verify_memory_api import verify as verify_memory_api
        memory_api_evidence = verify_memory_api(args.source, inventory, manifest, identity,
            args.memory_api_contracts, args.memory_api_reference, args.memory_api_reference_acceptance,
            args.memory_api_reference_dir)
    # Runtime acceptance is reused only because every compiled output and all
    # three binaries are unchanged. This pass does not claim new behavior.
    cpu_evidence = {}
    if args.cpu_profile:
        from verify_cpu_profile import verify
        cpu_evidence = verify(args, inventory, identity)
    if args.platform_contracts:
        from verify_mcu_platform import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if args.pci_contracts:
        from verify_no_pci import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if args.vm_services_contracts:
        from verify_vm_services import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if 'audio/lqemu-no-host-audio.c' in inventory['sources']:
        if not all((args.host_audio_contracts, args.host_audio_reference_dir,
                    args.host_audio_reference_acceptance)):
            raise ValueError('host-audio exclusion requires bound runtime evidence and baseline')
        from verify_host_audio import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if args.host_platform_contracts:
        from verify_host_platform import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if args.profile_interface_contracts:
        from verify_profile_interfaces import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if args.tcg_context_lifecycle:
        from verify_tcg_context_exit import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if args.cpu_address_space_contracts:
        from verify_cpu_address_space import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if args.cpu_work_lifecycle:
        from verify_cpu_work import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if args.io_cleanup_lifecycle:
        from verify_simul_cleanup import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if args.stop_protocol_lifecycle:
        from verify_stop_protocol import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if args.vnext_release_objects:
        from verify_vnext_release import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if args.cpu_as_exit_contracts:
        from verify_cpu_address_space_exit import verify
        cpu_evidence.update(verify(args, inventory, identity))
    if args.cpu_debug_contracts:
        from verify_cpu_debug_exit import verify
        evidence = verify(args.source, args.inventory, args.exe, args.core,
            args.cpu_debug_reference_dir, args.cpu_debug_reference_acceptance, args.cpu_debug_contracts)
        cpu_evidence.update({'cpuDebug'+key[0].upper()+key[1:]:value
            for key,value in evidence.items() if key not in ('passed','scope','exeSha256','dllSha256','coreSha256','inventorySha256')})
    if args.arm_mpu_contracts:
        from verify_arm_mpu_exit import verify
        evidence = verify(args.source, args.inventory, args.exe, args.core,
            args.arm_mpu_reference_dir, args.arm_mpu_reference_acceptance, args.arm_mpu_contracts)
        cpu_evidence.update({'armMpu'+key[0].upper()+key[1:]:value
            for key,value in evidence.items() if key not in ('passed','scope','exeSha256','dllSha256','coreSha256','inventorySha256')})
    if args.cpu_unrealize_contracts:
        from verify_cpu_unrealize import verify
        evidence = verify(args.source, args.inventory, args.exe, args.core,
            args.cpu_unrealize_reference_dir, args.cpu_unrealize_reference_acceptance,
            args.cpu_unrealize_contracts)
        cpu_evidence.update({'cpuUnrealize'+key[0].upper()+key[1:]:value
            for key,value in evidence.items() if key not in ('passed','scope','exeSha256','dllSha256','coreSha256','inventorySha256')})
    result = {"passed": True, **cpu_evidence, "scope": "reproducible composition/preflight of the existing experimental MCU profile; not complete LQEMU or distribution acceptance",
        **identity, **bitmap_evidence, **multifd_evidence, **qom_evidence, **display_evidence, **control_evidence, **file_evidence, **state_evidence, **ram_evidence, **postcopy_evidence, **colo_evidence, **replication_evidence, **header_evidence, **topology_evidence, **view_evidence, **lookup_evidence, **publication_evidence, **update_evidence, **listener_evidence, **query_evidence, **eventfd_evidence, **coalesced_evidence, **graph_evidence, **region_state_evidence, **region_init_evidence, **builders_evidence, **address_space_evidence, **tree_evidence, **policy_evidence, **dispatch_evidence, **dirty_evidence, **global_dirty_evidence, **ram_services_evidence, **iommu_evidence, **discard_evidence, **support_evidence, **runtime_evidence, **memory_api_evidence, "outputs": len(manifest["outputs"]), "compiledOutputs": compiled,
        "excludedSourceEntries": len(manifest["removed_sources"]), "profileManifestSha256": file_sha(args.source / MARKER),
        "inventorySha256": file_sha(args.inventory), "runtimeAcceptanceSha256": file_sha(args.acceptance),
        "runtimeEvidenceReusedForIdenticalBinaries": True}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n")
    print(f"MCU profile verified: {compiled} compiled outputs; unchanged runtime-tested binaries")
