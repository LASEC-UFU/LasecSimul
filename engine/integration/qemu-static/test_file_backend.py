#!/usr/bin/env python3
"""Exercise retained Windows file I/O with the independent backend boundary.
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

sha = lambda data: hashlib.sha256(data).hexdigest()


def test(exe, no_replication=False, no_nbd=False, nbd_reference=False):
    if no_nbd and nbd_reference: raise ValueError("incompatible NBD test modes")
    results = []
    # Multiple aligned clusters; nonuniform data detects missing/reordered I/O.
    payload = bytes((index * 37 + (index >> 8) * 13) & 255 for index in range(262144))
    for mode in ("threads", "native"):
        with tempfile.TemporaryDirectory(prefix="lqemu-file-") as directory:
            root = Path(directory)
            source, target = root / "source.raw", root / "target.raw"
            source.write_bytes(payload)
            target.write_bytes(bytes(len(payload)))
            with socket.socket() as reservation:
                reservation.bind(("127.0.0.1", 0))
                port = reservation.getsockname()[1]
            events, requests = [], []
            with tempfile.TemporaryFile() as log:
                process = subprocess.Popen([str(exe.resolve()), "-M", "stm32f405-simul", "-S", "-nodefaults",
                    "-display", "none", "-serial", "null", "-monitor", "none",
                    "-qmp", f"tcp:127.0.0.1:{port},server=on,wait=off"], stdout=log, stderr=log)
                try:
                    deadline = time.monotonic() + 10
                    while True:
                        try:
                            connection = socket.create_connection(("127.0.0.1", port), timeout=2)
                            break
                        except OSError:
                            if process.poll() is not None or time.monotonic() >= deadline:
                                raise
                            time.sleep(.05)
                    with connection:
                        connection.settimeout(10)
                        reader = connection.makefile("rb")
                        if "QMP" not in json.loads(reader.readline()): raise ValueError("missing greeting")

                        def receive():
                            row = json.loads(reader.readline())
                            if "event" in row: events.append(row)
                            return row

                        def command(name, arguments=None, expected_error=None):
                            request = {"execute": name, "id": len(requests)}
                            if arguments is not None: request["arguments"] = arguments
                            requests.append(request)
                            connection.sendall((json.dumps(request) + "\n").encode())
                            while True:
                                reply = receive()
                                if reply.get("id") == request["id"]:
                                    if expected_error:
                                        if expected_error not in reply.get("error", {}).get("desc", ""):
                                            raise ValueError(f"{mode} {name} did not reject excluded driver: {reply}")
                                        return reply["error"]
                                    if "error" in reply: raise ValueError(f"{mode} {name}: {reply['error']}")
                                    return reply["return"]

                        command("qmp_capabilities")
                        for node, path in (("source", source), ("target", target)):
                            command("blockdev-add", {"driver": "raw", "node-name": node,
                                "file": {"driver": "file", "filename": str(path), "aio": mode,
                                         "cache": {"direct": mode == "native", "no-flush": False}}})
                        replication_rejection, before, after = None, None, None
                        if no_replication:
                            before = sorted(row["node-name"] for row in command("query-named-block-nodes"))
                            replication_rejection = command("blockdev-add", {"driver": "replication", "node-name": "denied-replication",
                                "mode": "primary", "file": "source"}, expected_error="Unknown driver 'replication'")
                            after = sorted(row["node-name"] for row in command("query-named-block-nodes"))
                            if before != after: raise ValueError("replication refusal changed block nodes")
                        nbd_rejections = []
                        nbd_nodes_before = nbd_nodes_after = None
                        reference_exports = None
                        if nbd_reference:
                            command("nbd-server-start", {"addr": {"type": "inet", "data": {"host": "127.0.0.1", "port": "0"}}})
                            command("block-export-add", {"type": "nbd", "id": "baseline-nbd", "node-name": "source", "writable": True})
                            reference_exports = command("query-block-exports")
                            if len(reference_exports) != 1 or reference_exports[0]["id"] != "baseline-nbd":
                                raise ValueError("baseline NBD export missing")
                            command("nbd-server-stop")
                            if command("query-block-exports") != []: raise ValueError("baseline NBD cleanup failed")
                        if no_nbd:
                            nbd_nodes_before = sorted(row["node-name"] for row in command("query-named-block-nodes"))
                            if command("query-block-exports") != []: raise ValueError("unexpected initial exports")
                            with socket.socket() as reservation:
                                reservation.bind(("127.0.0.1", 0))
                                nbd_port = reservation.getsockname()[1]
                            denied = "NBD is unavailable in the LQEMU MCU library profile"
                            for name, arguments, reason in [
                                ("nbd-server-start", {"addr": {"type": "inet", "data": {"host": "127.0.0.1", "port": str(nbd_port)}}}, denied),
                                ("nbd-server-start", {"addr": {"type": "fd", "data": {"str": "missing-nbd-fd"}}, "tls-creds": "missing-tls"}, denied),
                                ("nbd-server-add", {"device": "source", "name": "denied-nbd", "writable": True}, denied),
                                ("nbd-server-remove", {"name": "denied-nbd", "mode": "hard"}, denied),
                                ("nbd-server-stop", None, denied),
                                ("block-export-add", {"type": "nbd", "id": "denied-nbd", "node-name": "source", "writable": True}, "No driver found"),
                                ("blockdev-add", {"driver": "nbd", "node-name": "denied-nbd", "server": {"type": "inet", "host": "127.0.0.1", "port": str(nbd_port)}}, "Unknown driver 'nbd'"),
                                ("nbd-server-start", {"addr": {"type": "inet", "data": {"host": "127.0.0.1", "port": str(nbd_port)}}}, denied),
                                ("nbd-server-stop", None, denied)]:
                                error = command(name, arguments, expected_error=reason)
                                nbd_rejections.append({"command": name, "error": error})
                            with socket.socket() as reservation:
                                reservation.bind(("127.0.0.1", nbd_port))
                            nbd_nodes_after = sorted(row["node-name"] for row in command("query-named-block-nodes"))
                            if nbd_nodes_after != nbd_nodes_before or command("query-block-exports") != []:
                                raise ValueError("NBD refusal changed nodes or exports")
                        command("blockdev-backup", {"device": "source", "target": "target", "sync": "full", "job-id": "copy"})
                        deadline = time.monotonic() + 20
                        while not any(row.get("event") == "BLOCK_JOB_COMPLETED" for row in events):
                            if time.monotonic() >= deadline: raise ValueError("backup did not complete")
                            receive()
                        completed = next(row["data"] for row in events if row.get("event") == "BLOCK_JOB_COMPLETED")
                        if "error" in completed: raise ValueError(str(completed))
                        command("blockdev-del", {"node-name": "target"})
                        command("blockdev-del", {"node-name": "source"})
                        command("quit")
                        reader.close()
                    if process.wait(timeout=10): raise ValueError("file fixture exited unsuccessfully")
                finally:
                    if process.poll() is None: process.terminate(); process.wait(timeout=5)
                log.seek(0)
                output = log.read().decode(errors="replace")
            if source.read_bytes() != payload or target.read_bytes() != payload:
                raise ValueError(mode + " file contents differ")
            results.append({"mode": mode, "bytes": len(payload), "sourceSha256": sha(source.read_bytes()),
                "targetSha256": sha(target.read_bytes()), "completed": completed, "requests": requests,
                "events": events, "output": output, "passed": True})
            results[-1].update({"replicationRejection": replication_rejection, "nodesBeforeRejection": before, "nodesAfterRejection": after})
            results[-1].update({"nbdRejections": nbd_rejections, "nbdNodesBefore": nbd_nodes_before,
                               "nbdNodesAfter": nbd_nodes_after, "nbdPortReusable": no_nbd,
                               "nbdReferenceExports": reference_exports})
    return {"passed": True, "scope": "Windows file backup read/write/close in threads and native IOCP modes; not all block APIs",
        "exeSha256": sha(exe.read_bytes()), "fixtureSha256": sha(Path(__file__).read_bytes()),
        "payloadSha256": sha(payload), "runs": results,
        "noReplication": no_replication, "noNbd": no_nbd, "nbdReference": nbd_reference}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--no-replication", action="store_true")
    parser.add_argument("--no-nbd", action="store_true")
    parser.add_argument("--nbd-reference", action="store_true")
    args = parser.parse_args()
    result = test(args.exe, args.no_replication, args.no_nbd, args.nbd_reference)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n")
    print("Windows file I/O: threads/native passed")
