"""Validate protocol elimination against linked inputs and actual QMP/file I/O.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
import subprocess
from pathlib import Path
from stage_mcu_profile import sha


def verify(args, inventory, identity):
    if not all((args.file_io, args.nbd_reference_dir, args.nbd_reference_acceptance)):
        raise ValueError("NBD exclusion requires current and accepted pre-change producers")
    for name in ("nbd/client.c", "nbd/client-connection.c", "nbd/common.c", "nbd/server.c", "block/nbd.c", "blockdev-nbd.c"):
        if name in inventory["sources"]: raise ValueError("NBD source still linked: " + name)
    for name in ("include/block/nbd.h", "nbd/nbd-internal.h"):
        if name in inventory["includes"]: raise ValueError("NBD header still compiled: " + name)
    own = inventory["sources"]["lqemu-no-nbd.c"]
    if own["spdx"] != ["GPL-3.0-or-later"] or own["historical_contributions_clause"] or len(own["objects"]) != 1:
        raise ValueError("unexpected NBD rejection boundary provenance")
    current = json.loads(args.file_io.read_text())
    previous = json.loads(args.nbd_reference.read_text())
    accepted = json.loads(args.nbd_reference_acceptance.read_text())
    fixture = sha(Path(__file__).with_name("test_file_backend.py").read_bytes())
    if current.get("fixtureSha256") != fixture or previous.get("fixtureSha256") != fixture:
        raise ValueError("NBD producers must use the same current file/QMP fixture")
    if not accepted["passed"] or not previous["passed"] or not previous.get("nbdReference"):
        raise ValueError("missing positive pre-change NBD evidence")
    for name, key in (("qemu-system-arm.exe", "exeSha256"), ("lqemu-arm.dll", "dllSha256")):
        if sha((args.nbd_reference_dir / name).read_bytes()) != accepted[key]:
            raise ValueError("NBD baseline differs from accepted producer")
    if previous["exeSha256"] != accepted["exeSha256"]:
        raise ValueError("positive NBD evidence belongs to another producer")
    if not current["passed"] or not current.get("noNbd") or current["exeSha256"] != identity["exeSha256"]:
        raise ValueError("NBD refusal evidence belongs to another producer")
    expected = ["nbd-server-start", "nbd-server-start", "nbd-server-add", "nbd-server-remove", "nbd-server-stop",
                "block-export-add", "blockdev-add", "nbd-server-start", "nbd-server-stop"]
    if len(previous["runs"]) != 2 or {r["mode"] for r in previous["runs"]} != {"threads", "native"}:
        raise ValueError("positive NBD mode coverage incomplete")
    for run in previous["runs"]:
        exports = run["nbdReferenceExports"]
        if not run["passed"] or len(exports) != 1 or exports[0]["type"] != "nbd" or exports[0]["node-name"] != "source":
            raise ValueError("pre-change NBD export missing")
    for run in current["runs"]:
        rows = run["nbdRejections"]
        if ([r["command"] for r in rows] != expected or not run["nbdPortReusable"] or
            run["nbdNodesBefore"] != run["nbdNodesAfter"] or not run["nbdNodesBefore"]):
            raise ValueError("NBD refusals/resource preservation incomplete")
        for index, row in enumerate(rows):
            reason = "No driver found" if index == 5 else "Unknown driver 'nbd'" if index == 6 else "NBD is unavailable"
            if reason not in row["error"]["desc"]: raise ValueError("unexpected NBD refusal")
    def symbols(path):
        output = subprocess.run(["nm", "--defined-only", str(path)], check=True, capture_output=True, text=True).stdout
        return {line.split()[-1] for line in output.splitlines() if line.split()}
    excluded = {"nbd_send_request", "nbd_drop", "nbd_client_new", "blk_exp_nbd", "nbd_co_establish_connection"}
    old = symbols(args.nbd_reference_dir / "lqemu-arm.dll")
    if not excluded <= old: raise ValueError("pre-change protocol symbols missing")
    for path in (args.dll, args.exe):
        found = symbols(path)
        if (found & excluded or any(name.startswith("nbd_") for name in found) or
            not {"qmp_nbd_server_start", "qmp_nbd_server_stop", "blk_exp_add"} <= found):
            raise ValueError("NBD linked symbol exclusion/boundary failed")
    return {"nbdTransportExcluded": True, "nbdHeadersExcluded": True, "nbdRejections": 18,
            "nbdReferenceSha256": sha(args.nbd_reference.read_bytes()), "nbdReferencePositiveExports": 2,
            "nbdReferenceDllSha256": accepted["dllSha256"]}
