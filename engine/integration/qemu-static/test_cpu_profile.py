"""Compare MCU FPU/DSP/fault behavior and exclude incompatible CPU models.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import time

ROOT = Path(__file__).resolve().parents[3]
sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()


def probe(exe, model):
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    command = [str(exe), "-M", "none", "-cpu", model, "-S", "-nodefaults", "-display", "none", "-serial", "none", "-monitor", "none", "-qmp", f"tcp:127.0.0.1:{port},server=on,wait=off"]
    process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    rows = []
    try:
        deadline = time.monotonic() + 10
        connection = None
        while process.poll() is None:
            try:
                connection = socket.create_connection(("127.0.0.1", port), timeout=1)
                break
            except OSError:
                if time.monotonic() >= deadline: raise TimeoutError("CPU startup")
                time.sleep(.02)
        if connection:
            with connection:
                connection.settimeout(5)
                with connection.makefile('rb') as reader:
                    greeting = reader.readline()
                    if greeting:
                        rows.append(json.loads(greeting))
                        for index, name in enumerate(("qmp_capabilities", "query-cpus-fast", "quit")):
                            connection.sendall((json.dumps({"execute": name, "id": index})+'\n').encode())
                            while True:
                                row = json.loads(reader.readline()); rows.append(row)
                                if row.get("id") == index: break
        stdout, stderr = process.communicate(timeout=10)
        return process.returncode, rows, stdout, stderr
    finally:
        if process.poll() is None: process.terminate(); process.communicate(timeout=5)


def test(reference, candidate, progress=None):
    producers = {}
    runs = []
    expected = "[V] errors=0 faults=3 fault_errors=0 fpu=3 dsp=2 status=00010000,00010000,00080000"
    env = dict(os.environ, LASECSIMUL_QEMU_INPROC="fiber", LASECSIMUL_LQEMU_TRACE="1",
               LASECSIMUL_UART_MONITOR_TRACE="1")
    for label, exe in (("reference", reference), ("candidate", candidate)):
        producers[label] = {"exeSha256": sha(exe), "dllSha256": sha(exe.with_name("lqemu-arm.dll"))}
        for model in ("cortex-a9", "cortex-a9,neon=off,vfp-d32=off", "arm926"):
            code, rows, stdout, stderr = probe(exe, model)
            if label == "reference":
                if code or not any(row.get("id") == 1 and len(row.get("return", [])) == 1 for row in rows):
                    raise ValueError("reference CPU did not realize: " + model + stderr + str(rows))
            elif code == 0 or "Only Cortex-M CPUs without NEON are available" not in stderr:
                raise ValueError("candidate did not reject incompatible CPU: " + model + stderr)
            runs.append({"producer": label, "cpu": model, "returncode": code, "stdout": stdout, "stderr": stderr, "replies": rows})
    firmware_runs = []
    reference_lines = {}
    for round in range(3):
        for firmware in ("cpu-profile", "fp"):
            for label, exe in (("reference", reference), ("candidate", candidate)):
                command = ["node", "engine/benchmarks/lib/stm32-exato.mjs", "--stm32-image",
                           f"engine/benchmarks/firmware/stm32/build/{firmware}.elf", "--qemu-arm", str(exe), "--linhas", "3", "--rate", "0", "--usage", "0"]
                run = subprocess.run(command, cwd=ROOT, env=env, capture_output=True, text=True, timeout=60)
                match = re.search(r'^EXATO (.+)$', run.stdout, re.M)
                result = json.loads(match[1]) if match else {}
                firmware_runs.append({"producer": label, "firmware": firmware, "round": round,
                                      "result": result, "returncode": run.returncode,
                                      "stdout": run.stdout, "stderr": run.stderr})
                if progress:
                    progress({"passed": False, "completed": False, "producers": producers,
                              "cpuRuns": runs, "firmwareRuns": firmware_runs,
                              "fixtureSha256": sha(Path(__file__)), "referenceLines": reference_lines})
                if run.returncode or result.get("error") or not result.get("fiberConfirmed") or len(result.get("lines", [])) != 3:
                    raise ValueError("firmware execution failed: " + str(result) + run.stderr)
                if result.get('uartMonitor', {}).get('dropped') != 0:
                    raise ValueError("UART capture lost bytes or did not measure drops: " + str(result))
                lines = result["lines"]
                if firmware == "cpu-profile" and lines != [expected]*3: raise ValueError("FPU/DSP/fault contract: " + str(lines))
                if label == "reference": reference_lines.setdefault(firmware, lines)
                if lines != reference_lines[firmware]:
                    raise ValueError(f"firmware differs between producers/rounds: {label}/{firmware}/{round}: "
                                     f"actual={lines!r}, expected={reference_lines[firmware]!r}")
                print(label, firmware, round, "passed", flush=True)
    return {"passed": True, "scope": "Cortex-M4 scalar FPU/DSP and invalid NEON fault status (UNDEFINSTR/NOCP); incompatible CPU startup rejection, not all ARM instruction semantics",
            "producers": producers, "cpuRuns": runs, "firmwareRuns": firmware_runs, "fixtureSha256": sha(Path(__file__)),
            "firmwareSourceSha256": sha(ROOT/'engine/benchmarks/firmware/stm32/cpu_profile.c'),
            "firmwareSha256": sha(ROOT/'engine/benchmarks/firmware/stm32/build/cpu-profile.elf'),
            "fpFirmwareSha256": sha(ROOT/'engine/benchmarks/firmware/stm32/build/fp.elf')}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", type=Path, required=True)
    parser.add_argument("--candidate", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    def save_progress(result):
        args.output.write_text(json.dumps(result, indent=2)+'\n')
    result = test(args.reference.resolve(), args.candidate.resolve(), save_progress)
    args.output.write_text(json.dumps(result, indent=2)+'\n')
