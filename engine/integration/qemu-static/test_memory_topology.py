#!/usr/bin/env python3
"""Run topology/dispatch contracts linked with the complete current MCU runtime.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--reference", action="store_true", help="substitute an upstream memory.c object into the same runtime fixture")
    args = parser.parse_args(); build = args.build.resolve()
    fixture = Path(__file__).with_name("memory-topology-test.c")
    # The fixture uses target-specific private memory/RCU interfaces, so use
    # the actual memory TU's target includes rather than the generic main TU.
    entry = next(e for e in json.loads((build / "compile_commands.json").read_text()) if e["file"].replace("\\", "/").endswith("/system/memory.c"))
    command = entry.get("arguments") or shlex.split(entry["command"])
    obj = build / "lqemu-memory-topology-test.obj"
    for flag, value in (("-c", str(fixture)), ("-o", str(obj)), ("-MF", str(obj) + ".d"), ("-MQ", str(obj))):
        if flag in command: command[command.index(flag) + 1] = value
    subprocess.run(command, cwd=entry["directory"], check=True)
    objects = shlex.split((build / "lqemu.rsp").read_text())
    memory_objects = [name for name in objects if name.endswith("system_memory.c.obj")]
    if len(memory_objects) != 1: raise ValueError("linked physical memory object not unique")
    main = [name for name in objects if name.endswith("system_main.c.obj")]
    if len(main) != 1: raise ValueError("main object not unique")
    fingerprint = [(name, sha(build / name)) for name in objects if name not in (main[0], memory_objects[0])]
    tested = (Path(entry["directory"]) / entry["file"]).resolve().parents[1] / "system/memory.c"
    tested_object = build / memory_objects[0]
    if args.reference:
        source_root = tested.parents[1]
        tested = build / "lqemu-memory-topology-upstream.c"
        tested.write_bytes(subprocess.run(["git", "-C", str(source_root), "show", "HEAD:system/memory.c"], check=True, capture_output=True).stdout)
        memory_entry = next(e for e in json.loads((build / "compile_commands.json").read_text()) if e["file"].replace("\\", "/").endswith("/system/memory.c"))
        compile_memory = memory_entry.get("arguments") or shlex.split(memory_entry["command"])
        tested_object = build / "lqemu-memory-topology-upstream.obj"
        for flag, value in (("-c", str(tested)), ("-o", str(tested_object)), ("-MF", str(tested_object) + ".d"), ("-MQ", str(tested_object))):
            if flag in compile_memory: compile_memory[compile_memory.index(flag) + 1] = value
        compile_memory += ["-iquote", str(source_root / "system")]
        subprocess.run(compile_memory, cwd=memory_entry["directory"], check=True)
        objects[objects.index(memory_objects[0])] = str(tested_object)
    objects[objects.index(main[0])] = str(obj)
    rsp = build / "lqemu-memory-topology-test.rsp"
    rsp.write_text(" ".join(shlex.quote(name) for name in objects))
    ninja = (build / "build.ninja").read_text()
    target = re.search(r"^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)", ninja, re.M)
    flags = re.search(r"^ LINK_ARGS = (.+)$", target[1], re.M)[1]
    exe = build / ("lqemu-memory-topology-reference.exe" if args.reference else "lqemu-memory-topology-test.exe")
    subprocess.run(["cc", "-m64", "@" + str(rsp), *shlex.split(flags), "-o", str(exe)], cwd=build, check=True)
    run = subprocess.run([str(exe), "-M", "stm32f405-simul", "-S", "-nodefaults", "-display", "none", "-monitor", "none", "-serial", "null"], cwd=build, capture_output=True, text=True, timeout=60,
        env={**os.environ, "LQEMU_TEST_UPSTREAM_MEMORY": "1" if args.reference else "0"})
    output = run.stdout + run.stderr
    print(output)
    match = re.search(r"memory topology contracts: (\d+) checks (\d+) snapshots digest=([0-9a-f]{16})", output)
    readers = re.search(r"memory view readers: threads=(\d+) iterations=(\d+)", output)
    result = {"passed": run.returncode == 0 and bool(match), "checks": int(match[1]) if match else 0,
        "snapshots": int(match[2]) if match else 0, "digest": match[3] if match else None,
        "returncode": run.returncode, "output": output, "scope": "physical topology/dispatch aliases, overlap, clipping, attributes and updates; not whole memory subsystem",
        "fixtureSha256": sha(fixture), "fixtureObjectSha256": sha(obj), "executableSha256": sha(exe), "memorySourceSha256": sha(tested),
        "memoryObjectSha256": sha(tested_object), "memoryObject": tested_object.relative_to(build).as_posix(),
        "runtimeObjectsSha256": hashlib.sha256(json.dumps(fingerprint, sort_keys=True).encode()).hexdigest(),
        "upstreamMemoryReference": args.reference, "dllSha256": sha(build / "lqemu-arm.dll")}
    result["readerThreads"] = int(readers[1]) if readers else 0
    result["readerIterations"] = int(readers[2]) if readers else 0
    result["publicationContracts"] = "memory publication: spaces=2 listeners=2 nested=1 noop=1 retained=1" in output
    result["updateContracts"] = "memory updates: priorities=2 mapping=5 logging=2 eventfd=2 noop=1" in output
    result["coalescedReplayComplete"] = "memory coalesced: clipping=1 live=1 flush=1 replay=complete" in output
    result["addressSpaceCacheReleased"] = "memory address space: cycles=4 shared=1 retained=1 embedded=1 emptyOwner=1 cache=released" in output
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n")
    raise SystemExit(0 if result["passed"] else 1)
