#!/usr/bin/env python3
"""Exercise the actual QMP action interface in both preserved executables.
QMP remains a development compatibility surface, pending profile removal.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import socket
import time
import tempfile


def test(reference, candidate, output):
    requests = [{"execute": "qmp_capabilities", "id": 0}]
    choices = {"reboot": ["reset", "shutdown"], "shutdown": ["poweroff", "pause"],
               "panic": ["pause", "shutdown", "exit-failure", "none"],
               "watchdog": ["reset", "shutdown", "poweroff", "pause", "debug", "none", "inject-nmi"]}
    for mask in range(16):
        for turn in range(7):
            arguments = {key: values[turn % len(values)] for i, (key, values) in enumerate(choices.items()) if mask & (1 << i)}
            requests.append({"execute": "set-action", "arguments": arguments, "id": len(requests)})
    requests += [{"execute": "set-action", "arguments": {"reboot": "reset", "shutdown": "poweroff", "panic": "shutdown", "watchdog": "reset"}, "id": len(requests)},
                 {"execute": "system_reset", "id": len(requests) + 1},
                 {"execute": "query-status", "id": len(requests) + 2},
                 {"execute": "quit", "id": len(requests) + 3}]
    runs = {}
    for name, exe in (("reference", reference.resolve()), ("candidate", candidate.resolve())):
        with socket.socket() as reservation:
            reservation.bind(("127.0.0.1", 0)); port = reservation.getsockname()[1]
        replies = {}
        with tempfile.TemporaryFile() as log:
            process = subprocess.Popen([str(exe), "-M", "stm32f405-simul", "-S", "-display", "none", "-serial", "null", "-monitor", "none",
                                        "-qmp", f"tcp:127.0.0.1:{port},server=on,wait=off"], stdout=log, stderr=log)
            try:
                deadline = time.monotonic() + 5
                while True:
                    try: connection = socket.create_connection(("127.0.0.1", port), timeout=2); break
                    except OSError:
                        if process.poll() is not None or time.monotonic() >= deadline: raise
                        time.sleep(0.05)
                with connection:
                    connection.settimeout(5)
                    reader = connection.makefile("rb")
                    greeting = json.loads(reader.readline()); assert "QMP" in greeting
                    for request in requests:
                        connection.sendall((json.dumps(request) + "\n").encode())
                        while True:
                            message = json.loads(reader.readline())
                            if message.get("id") == request["id"]: replies[request["id"]] = message; break
                    reader.close()
                status = process.wait(timeout=5)
            finally:
                if process.poll() is None: process.terminate(); process.wait(timeout=5)
            log.seek(0); text = log.read().decode(errors="replace")
        passed = status == 0 and set(replies) == {r["id"] for r in requests} and all("return" in r for r in replies.values())
        runs[name] = {"passed": passed, "exe_sha256": hashlib.sha256(exe.read_bytes()).hexdigest(), "commands": len(requests),
                      "status": replies.get(len(requests) - 2, {}), "stderr": text}
        print(name, "QMP actions:", len(replies), "replies", "OK" if passed else "FAILED")
    passed = all(r["passed"] for r in runs.values()) and runs["reference"]["status"] == runs["candidate"]["status"]
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps({"passed": passed, "scope": "actual set-action parsing, system reset/status and quit; not resource cleanup", "runs": runs}, indent=2) + "\n", encoding="utf-8")
    if not passed: raise ValueError("actual QMP action comparison failed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("reference", "candidate", "output"): parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args(); test(args.reference, args.candidate, args.output)
