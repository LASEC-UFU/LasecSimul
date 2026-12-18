#!/usr/bin/env python3
"""Verify explicit HMP rejection and retained QMP control on the real executable.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import socket
import subprocess
import tempfile
import time

def test(exe, no_migration=False, no_snapshot=False, no_dirty_bitmap=False, no_multifd=False, no_qom=False, no_display=False, control_firmware=None, no_ram_migration=False, no_colo=False):
    common = [str(exe.resolve()), "-M", "stm32f405-simul", "-S", "-nodefaults", "-display", "none", "-serial", "null"]
    if control_firmware:
        common += ["-kernel", str(control_firmware.resolve()), "-name", "lqemu-control-fixture"]
    rejected = subprocess.run(common + ["-monitor", "stdio"], capture_output=True, text=True, timeout=15)
    if rejected.returncode == 0 or "HMP is unavailable" not in rejected.stderr:
        raise ValueError("interactive HMP was not explicitly rejected")
    incoming_rejected = None
    snapshot_rejected = None
    startup_rejections = {}
    if no_colo:
        for prop, message in (("x-colo", "COLO is unavailable"), ("x-multifd", "Multifd is unavailable")):
            run = subprocess.run(common + ["-monitor", "none", "-global", f"migration.{prop}=on"], capture_output=True, text=True, timeout=15)
            if run.returncode == 0 or message not in run.stderr:
                raise ValueError("excluded migration capability accepted at startup: " + prop)
            startup_rejections[prop] = {"returncode": run.returncode, "stderr": run.stderr}
    if no_migration:
        incoming_rejected = subprocess.run(common + ["-monitor", "none", "-incoming", "tcp:127.0.0.1:1"], capture_output=True, text=True, timeout=15)
        if incoming_rejected.returncode == 0 or "Migration is unavailable" not in incoming_rejected.stderr:
            raise ValueError("CLI incoming migration was not explicitly rejected")
    if no_snapshot:
        snapshot_rejected = subprocess.run(common + ["-monitor", "none", "-loadvm", "missing"], capture_output=True, text=True, timeout=15)
        if snapshot_rejected.returncode == 0 or "Snapshots are unavailable" not in snapshot_rejected.stderr:
            raise ValueError("CLI snapshot load was not explicitly rejected")
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0)); port = reservation.getsockname()[1]
    replies = []
    with tempfile.TemporaryFile() as log:
        process = subprocess.Popen(common + ["-monitor", "none", "-qmp", f"tcp:127.0.0.1:{port},server=on,wait=off"], stdout=log, stderr=log)
        try:
            deadline = time.monotonic() + 10
            while True:
                try: connection = socket.create_connection(("127.0.0.1", port), timeout=2); break
                except OSError:
                    if process.poll() is not None or time.monotonic() >= deadline: raise
                    time.sleep(.05)
            with connection:
                connection.settimeout(5)
                reader = connection.makefile("rb")
                if "QMP" not in json.loads(reader.readline()): raise ValueError("no QMP greeting")
                commands = [("qmp_capabilities", None), ("human-monitor-command", {"command-line": "info registers"}),
                            ("query-status", None), ("system_reset", None), ("query-status", None), ("quit", None)]
                if no_migration:
                    denied = [(name, {"uri": uri}) for name in ("migrate", "migrate-incoming", "migrate-recover")
                              for uri in ("tcp:127.0.0.1:1", "fd:missing", "exec:invalid-command", "file:invalid-file")]
                    commands[2:2] = denied + [("migrate-start-postcopy", None), ("query-migrate", None)]
                snapshot_ids = []
                if no_snapshot:
                    snapshots = [(name, {"job-id": "rejected-" + name, "tag": "missing", "devices": [],
                        **({"vmstate": "missing"} if name != "snapshot-delete" else {})})
                        for name in ("snapshot-save", "snapshot-load", "snapshot-delete")]
                    snapshot_ids = list(range(len(commands) - 1, len(commands) + 2))
                    commands[-1:-1] = snapshots + [("query-jobs", None)]
                dirty_ids = []
                if no_dirty_bitmap:
                    dirty_ids = list(range(len(commands) - 1, len(commands) + 4))
                    commands[-1:-1] = [
                        ("query-migrate-parameters", None),
                        ("migrate-set-parameters", {"block-bitmap-mapping": []}),
                        ("query-migrate-parameters", None),
                        ("migrate-set-parameters", {"block-bitmap-mapping": [{"node-name": "unused", "alias": "unused", "bitmaps": [{"name": "test", "alias": "test"}]}]}),
                        ("query-migrate-parameters", None)]
                multifd_ids = []
                if no_multifd:
                    multifd_ids = list(range(len(commands) - 1, len(commands) + 4))
                    commands[-1:-1] = [
                        ("query-migrate-capabilities", None),
                        ("migrate-set-capabilities", {"capabilities": [{"capability": "xbzrle", "state": True}, {"capability": "multifd", "state": True}]}),
                        ("query-migrate-capabilities", None),
                        ("migrate-set-capabilities", {"capabilities": [{"capability": "multifd", "state": False}]}),
                        ("query-migrate-capabilities", None)]
                qom_ids = []
                if no_qom:
                    denied_qom = [
                        ("qom-list", {"path": "/machine"}),
                        ("qom-get", {"path": "/machine", "property": "type"}),
                        ("qom-set", {"path": "/machine", "property": "type", "value": "invalid"}),
                        ("qom-list-types", None),
                        ("qom-list-properties", {"typename": "stm32f405-simul-machine"}),
                        ("device-list-properties", {"typename": "stm32f405-soc"}),
                        ("object-add", {"qom-type": "memory-backend-ram", "id": "denied-object", "size": 4096}),
                        ("object-del", {"id": "denied-object"})]
                    qom_ids = list(range(len(commands) - 1, len(commands) - 1 + len(denied_qom)))
                    commands[-1:-1] = denied_qom + [("query-status", None), ("system_reset", None), ("query-status", None)]
                display_ids = []
                if no_display:
                    denied_display = [
                        ("set_password", {"protocol": "vnc", "password": "unused"}),
                        ("expire_password", {"protocol": "vnc", "time": "now"}),
                        ("display-reload", {"type": "vnc"}),
                        ("display-update", {"type": "vnc"}),
                        ("client_migrate_info", {"protocol": "spice", "hostname": "127.0.0.1", "port": 5900})]
                    display_ids = list(range(len(commands) - 1, len(commands) - 1 + len(denied_display)))
                    commands[-1:-1] = denied_display + [("query-status", None), ("system_reset", None), ("query-status", None)]
                control_ids = []
                if control_firmware:
                    controls = [("query-name", None), ("add_client", {"protocol": "spice", "fdname": "unused"})]
                    for turn in range(3):
                        controls += [("stop", None), ("query-status", None), ("cont", None), ("query-status", None), ("stop", None), ("query-status", None)]
                    control_ids = list(range(len(commands) - 1, len(commands) - 1 + len(controls)))
                    commands[-1:-1] = controls
                ram_ids = []
                if no_ram_migration:
                    ram_ids = list(range(len(commands) - 1, len(commands) + 2))
                    commands[-1:-1] = [
                        ("query-migrate-parameters", None),
                        ("migrate-set-parameters", {"max-bandwidth": 12345678, "xbzrle-cache-size": 1048576}),
                        ("query-migrate-parameters", None)]
                colo_ids = []
                if no_colo:
                    colo_commands = [
                        ("query-migrate-capabilities", None),
                        ("migrate-set-capabilities", {"capabilities": [{"capability": "xbzrle", "state": True}, {"capability": "x-colo", "state": True}]}),
                        ("query-migrate-capabilities", None),
                        ("migrate-set-capabilities", {"capabilities": [{"capability": "x-colo", "state": False}]}),
                        ("query-migrate-capabilities", None),
                        ("query-colo-status", None),
                        ("x-colo-lost-heartbeat", None),
                        ("xen-set-replication", {"enable": True, "primary": True}),
                        ("query-xen-replication-status", None),
                        ("xen-colo-do-checkpoint", None),
                        ("query-colo-status", None)]
                    colo_ids = list(range(len(commands) - 1, len(commands) - 1 + len(colo_commands)))
                    commands[-1:-1] = colo_commands
                for index, (name, arguments) in enumerate(commands):
                    request = {"execute": name, "id": index}
                    if arguments is not None: request["arguments"] = arguments
                    connection.sendall((json.dumps(request) + "\n").encode())
                    while True:
                        reply = json.loads(reader.readline())
                        if reply.get("id") == index: replies.append(reply); break
                reader.close()
            status = process.wait(timeout=10)
        finally:
            if process.poll() is None: process.terminate(); process.wait(timeout=5)
        log.seek(0); output = log.read().decode(errors="replace")
    if status or len(replies) != len(commands) or "error" not in replies[1] or "HMP is unavailable" not in replies[1]["error"]["desc"]:
        raise ValueError("QMP HMP rejection/control coverage failed")
    rejected_ids = {1}
    if no_colo:
        start = colo_ids[0]
        for offset in (1,6,7,8,9):
            if "COLO is unavailable" not in replies[start + offset].get("error", {}).get("desc", ""):
                raise ValueError("COLO activation/action was not rejected")
            rejected_ids.add(start + offset)
        if replies[start].get("return") != replies[start + 2].get("return") or replies[start].get("return") != replies[start + 4].get("return"):
            raise ValueError("COLO rejection changed capabilities")
        expected_colo = {"mode": "none", "last-mode": "none", "reason": "none"}
        if any(replies[start + offset].get("return") != expected_colo for offset in (5,10)):
            raise ValueError("COLO rejection changed inactive status")
    if no_ram_migration:
        before, denied, after = ram_ids
        if "RAM migration is unavailable" not in replies[denied].get("error", {}).get("desc", ""):
            raise ValueError("RAM migration cache parameter was not rejected")
        if replies[before].get("return") != replies[after].get("return"):
            raise ValueError("RAM migration refusal partially changed parameters")
        rejected_ids.add(denied)
    if control_firmware:
        first = control_ids[0]
        if replies[first].get("return") != {"name": "lqemu-control-fixture"}:
            raise ValueError("MCU query-name regressed")
        if "External clients are unavailable" not in replies[first + 1].get("error", {}).get("desc", ""):
            raise ValueError("external client request acquired a descriptor or was not rejected")
        rejected_ids.add(first + 1)
        for turn in range(3):
            start = first + 2 + turn * 6
            for offset, running in ((1, False), (3, True), (5, False)):
                if replies[start + offset].get("return", {}).get("running") is not running:
                    raise ValueError("MCU stop/cont state transition failed")
    for index in display_ids:
        if "Display control is unavailable" not in replies[index].get("error", {}).get("desc", ""):
            raise ValueError(f"external display command {index} was not rejected: {replies[index]}")
        rejected_ids.add(index)
    for index in qom_ids:
        if "QOM control is unavailable" not in replies[index].get("error", {}).get("desc", ""):
            raise ValueError(f"external QOM command {index} was not rejected: {replies[index]}")
        rejected_ids.add(index)
    if no_multifd:
        before, denied, after, disabled, after_disabled = multifd_ids
        if "Multifd is unavailable" not in replies[denied].get("error", {}).get("desc", ""):
            raise ValueError("multifd activation was not rejected")
        rejected_ids.add(denied)
        if replies[before].get("return") != replies[after].get("return") or replies[before].get("return") != replies[after_disabled].get("return"):
            raise ValueError("rejected multifd request partially changed capabilities")
        if "return" not in replies[disabled]: raise ValueError("disabling multifd failed")
    if no_dirty_bitmap:
        before, empty, after_empty, denied, after_denied = dirty_ids
        if "Dirty bitmap migration is unavailable" not in replies[denied].get("error", {}).get("desc", ""):
            raise ValueError("dirty bitmap mapping was not rejected")
        rejected_ids.add(denied)
        if replies[after_empty].get("return") != replies[after_denied].get("return"):
            raise ValueError("rejected mapping changed parameters")
        baseline = dict(replies[before]["return"]); resulting = dict(replies[after_empty]["return"])
        baseline.pop("block-bitmap-mapping", None); resulting.pop("block-bitmap-mapping", None)
        if baseline != resulting or replies[after_empty]["return"].get("block-bitmap-mapping") != []:
            raise ValueError("empty bitmap mapping changed unrelated parameters")
    if no_snapshot:
        for index in snapshot_ids:
            if "Snapshots are unavailable" not in replies[index].get("error", {}).get("desc", ""):
                raise ValueError("snapshot request not explicitly rejected")
            rejected_ids.add(index)
        if replies[snapshot_ids[-1] + 1].get("return") != []: raise ValueError("rejected snapshots created jobs")
    if no_migration:
        for i in range(2, 15):
            if "Migration is unavailable" not in replies[i].get("error", {}).get("desc", ""):
                raise ValueError("migration start/transport was not explicitly rejected")
            rejected_ids.add(i)
        if replies[15].get("return") != {}: raise ValueError("rejected migration mutated state")
    if any("return" not in r for i, r in enumerate(replies) if i not in rejected_ids): raise ValueError("retained QMP control failed")
    return {"passed": True, "scope": "HMP unavailable, QMP capabilities/status/reset/quit retained; GDB tested separately",
            "exeSha256": hashlib.sha256(exe.read_bytes()).hexdigest(), "noMigration": no_migration,
            "incomingRejectedStderr": incoming_rejected.stderr if incoming_rejected else None,
            "noSnapshot": no_snapshot, "snapshotIds": snapshot_ids,
            "noDirtyBitmap": no_dirty_bitmap, "dirtyBitmapIds": dirty_ids,
            "noMultifd": no_multifd, "multifdIds": multifd_ids,
            "noQom": no_qom, "qomIds": qom_ids,
            "noDisplay": no_display, "displayIds": display_ids,
            "controlIds": control_ids, "controlFirmwareSha256": hashlib.sha256(control_firmware.read_bytes()).hexdigest() if control_firmware else None,
            "noRamMigration": no_ram_migration, "ramIds": ram_ids,
            "noColo": no_colo, "coloIds": colo_ids,
            "startupCapabilityRejections": startup_rejections,
            "snapshotRejectedStderr": snapshot_rejected.stderr if snapshot_rejected else None,
            "rejectedStderr": rejected.stderr, "replies": replies, "output": output}

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--no-migration", action="store_true")
    parser.add_argument("--no-snapshot", action="store_true")
    parser.add_argument("--no-dirty-bitmap", action="store_true")
    parser.add_argument("--no-multifd", action="store_true")
    parser.add_argument("--no-qom", action="store_true")
    parser.add_argument("--no-display", action="store_true")
    parser.add_argument("--mcu-control-firmware", type=Path)
    parser.add_argument("--no-ram-migration", action="store_true")
    parser.add_argument("--no-colo", action="store_true")
    args = parser.parse_args()
    result = test(args.exe, args.no_migration, args.no_snapshot, args.no_dirty_bitmap, args.no_multifd, args.no_qom, args.no_display, args.mcu_control_firmware, args.no_ram_migration, args.no_colo)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n")
    print("no-HMP control: OK")
