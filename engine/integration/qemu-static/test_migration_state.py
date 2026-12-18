#!/usr/bin/env python3
"""Link inactive-state contracts with the complete current MCU object set.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shlex
import subprocess

sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--ram", action="store_true", help="also exercise excluded RAM migration/cache/throttle boundaries")
    parser.add_argument("--postcopy", action="store_true", help="also exercise excluded postcopy boundaries (includes RAM contracts)")
    parser.add_argument("--colo", action="store_true", help="also exercise excluded COLO/failover (includes postcopy contracts)")
    parser.add_argument("--replication", action="store_true", help="also verify absent replication/proxy classes and retained general filters")
    args = parser.parse_args()
    build = args.build.resolve()
    if args.replication: args.colo = True
    if args.colo: args.postcopy = True
    if args.postcopy: args.ram = True
    fixture = Path(__file__).with_name("migration-state-test.c")
    entry = next(e for e in json.loads((build / "compile_commands.json").read_text()) if e["file"].replace("\\", "/").endswith("/system/main.c"))
    command = entry.get("arguments") or shlex.split(entry["command"])
    suffix = "replication" if args.replication else "colo" if args.colo else "postcopy" if args.postcopy else "ram" if args.ram else "state"
    obj = build / f"lqemu-migration-{suffix}-test.obj"
    if args.ram: command.append("-DLQEMU_RAM_EXCLUDED")
    if args.postcopy: command.append("-DLQEMU_POSTCOPY_EXCLUDED")
    if args.colo: command.append("-DLQEMU_COLO_EXCLUDED")
    if args.replication: command.append("-DLQEMU_REPLICATION_EXCLUDED")
    for flag, value in (("-c", str(fixture)), ("-o", str(obj)), ("-MF", str(obj) + ".d"), ("-MQ", str(obj))):
        if flag in command: command[command.index(flag) + 1] = value
    subprocess.run(command, cwd=entry["directory"], check=True)
    objects = shlex.split((build / "lqemu.rsp").read_text())
    main = [name for name in objects if name.endswith("system_main.c.obj")]
    if len(main) != 1: raise ValueError("main object not unique")
    objects[objects.index(main[0])] = str(obj)
    rsp = build / f"lqemu-migration-{suffix}-test.rsp"
    rsp.write_text(" ".join(shlex.quote(name) for name in objects))
    ninja = (build / "build.ninja").read_text()
    target = re.search(r"^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)", ninja, re.M)
    flags = re.search(r"^ LINK_ARGS = (.+)$", target[1], re.M)[1]
    exe = build / f"lqemu-migration-{suffix}-test.exe"
    subprocess.run(["cc", "-m64", "@" + str(rsp), *shlex.split(flags), "-o", str(exe)], cwd=build, check=True)
    run = subprocess.run([str(exe), "-M", "stm32f405-simul", "-S", "-nodefaults", "-display", "none", "-monitor", "none", "-serial", "null"], cwd=build, capture_output=True, text=True, timeout=30)
    output = run.stdout + run.stderr
    match = re.search(r"inactive migration contracts: (\d+) checks passed", output)
    layout = re.search(r"migration layout: outgoing=(\d+) incoming=(\d+) parameters=(\d+) status=(\d+)", output)
    result = {"passed": run.returncode == 0 and bool(match), "checks": int(match[1]) if match else 0, "ramExcluded": args.ram, "postcopyExcluded": args.postcopy, "coloExcluded": args.colo, "replicationExcluded": args.replication,
        "returncode": run.returncode, "output": output, "scope": "inactive migration ownership/query/rejection contracts in full MCU runtime; not active migration",
        "fixtureSha256": sha(fixture), "executableSha256": sha(exe),
        "stateObjectSha256": sha(build / "libcommon.a.p/migration_lqemu-no-migration-state.c.obj"),
        "dllSha256": sha(build / "lqemu-arm.dll")}
    result["migrationHeaderSha256"] = sha((Path(entry["directory"]) / entry["file"]).resolve().parents[1] / "migration/migration.h")
    result["layout"] = dict(zip(("outgoingBytes", "incomingBytes", "parametersOffset", "incomingStatusOffset"), map(int, layout.groups()))) if layout else None
    if args.ram: result["ramObjectSha256"] = sha(build / "libcommon.a.p/migration_lqemu-no-migration-ram.c.obj")
    if args.postcopy: result["postcopyObjectSha256"] = sha(build / "libcommon.a.p/migration_lqemu-no-postcopy.c.obj")
    if args.colo: result["coloObjectSha256"] = sha(build / "libcommon.a.p/migration_lqemu-no-colo.c.obj")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n")
    print(output)
    raise SystemExit(0 if result["passed"] else 1)
