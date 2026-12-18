#!/usr/bin/env python3
"""Compile shared real socket contracts against the current static QEMU build.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import shlex
import subprocess
import time

ROOT = Path(__file__).resolve().parents[3]
sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--strict", action="store_true")
    parser.add_argument("--reference", action="store_true", help="link the same fixture against the preserved upstream socket source")
    args = parser.parse_args()
    build = args.build.resolve()
    source = Path(__file__).with_name("sockets-test.c")
    entry = next(e for e in json.loads((build / "compile_commands.json").read_text()) if e["file"].replace("\\", "/").endswith("/util/qemu-sockets.c"))
    command = entry.get("arguments") or shlex.split(entry["command"])
    original_command = command.copy()
    obj = build / "lqemu-sockets-test.obj"
    command[command.index("-o") + 1] = str(obj)
    command[command.index("-c") + 1] = str(source)
    for flag, value in (("-MF", str(obj) + ".d"), ("-MQ", str(obj))):
        if flag in command: command[command.index(flag) + 1] = value
    subprocess.run(command, cwd=entry["directory"], check=True)
    response = (build / "tests/unit/test-thread-pool.exe.rsp").read_text().replace(
        "tests/unit/test-thread-pool.exe.p/test-thread-pool.c.obj", obj.name)
    rsp = build / "lqemu-sockets-test.rsp"
    rsp.write_text(response)
    fixture = build / "lqemu-sockets-stderr.c"
    fixture.write_text('#include <stdio.h>\nFILE *lqemu_stderr(void) { return stderr; }\n')
    exe = build / "lqemu-sockets-test.exe"
    installed = (Path(entry["directory"]) / entry["file"]).resolve()
    tested = installed
    reference_objects = []
    if args.reference:
        tested = build / "lqemu-sockets-reference.c"
        tested.write_bytes(subprocess.run(["git", "-C", str(installed.parents[1]), "show", "HEAD:util/qemu-sockets.c"], check=True, capture_output=True).stdout)
        reference_obj = build / "lqemu-sockets-reference.obj"
        original_command[original_command.index("-o") + 1] = str(reference_obj)
        original_command[original_command.index("-c") + 1] = str(tested)
        original_command.extend(["-iquote", str(installed.parent)])
        for flag, value in (("-MF", str(reference_obj) + ".d"), ("-MQ", str(reference_obj))):
            if flag in original_command: original_command[original_command.index(flag) + 1] = value
        subprocess.run(original_command, cwd=entry["directory"], check=True)
        reference_objects = [str(reference_obj)]
    subprocess.run(["cc", "-m64", *reference_objects, "@" + str(rsp), str(fixture), "-liconv", "-o", str(exe)], cwd=build, check=True)
    started = time.monotonic()
    run = subprocess.run([str(exe)] + (["--strict"] if args.strict else []), cwd=build, capture_output=True, text=True, timeout=60)
    output = run.stdout + run.stderr
    markers = ("ok parse/family", "ok TCP4/", "ok TCP6/", "ok UDP/", "ok Unix/", "ok occupied-port/range", "ok dual-stack/deep-clone", "ok handles:")
    result = {"passed": run.returncode == 0 and all(m in output for m in markers), "returncode": run.returncode, "strict": args.strict, "reference": args.reference,
        "scope": "real Windows socket/address contracts; not whole-library license or lifecycle acceptance",
        "seconds": time.monotonic() - started, "output": output, "fixtureSha256": sha(source), "executableSha256": sha(exe),
        "installedSourceSha256": sha(tested), "objectSha256": sha(reference_obj if args.reference else build / "libqemuutil.a.p/util_qemu-sockets.c.obj")}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n")
    print(output)
    raise SystemExit(0 if result["passed"] else 1)
