#!/usr/bin/env python3
"""Compare diagnostic contracts against original and independent implementations.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import shlex
import subprocess
ROOT = Path(__file__).resolve().parents[3]
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args(); build = args.build.resolve()
    entry = next(e for e in json.loads((build / "compile_commands.json").read_text()) if e["file"].replace("\\", "/").endswith("/util/hexdump.c"))
    installed = (Path(entry["directory"]) / entry["file"]).resolve()
    original = build / "lq-hexdump-original.c"
    original.write_bytes(subprocess.run(["git", "-C", str(installed.parents[1]), "show", "HEAD:util/hexdump.c"], check=True, capture_output=True).stdout)
    fixture = Path(__file__).with_name("hexdump-test.c")
    original_command = entry.get("arguments") or shlex.split(entry["command"])
    fixture_obj = build / "lq-hexdump-test.obj"
    def compile(source, obj):
        command = original_command.copy()
        for flag, value in (("-c", str(source)), ("-o", str(obj)), ("-MF", str(obj) + ".d"), ("-MQ", str(obj))):
            if flag in command: command[command.index(flag) + 1] = value
        subprocess.run(command, cwd=entry["directory"], check=True)
    compile(fixture, fixture_obj)
    flags = shlex.split(subprocess.run(["pkg-config", "--libs", "glib-2.0"], check=True, capture_output=True, text=True).stdout)
    runs = {}
    stderr = build / "lq-hexdump-stderr.c"
    stderr.write_text('#include <stdio.h>\nFILE *lqemu_stderr(void) { return stderr; }\n')
    for name, source in (("reference", original), ("candidate", installed)):
        obj = build / f"lq-hexdump-{name}.obj"
        compile(source, obj)
        exe = build / f"lq-hexdump-{name}.exe"
        # Dynamic GLib has its normal DLL TLS initialization. Production QEMU
        # remains static; only this isolated formatter fixture uses that DLL.
        subprocess.run(["cc", str(fixture_obj), str(obj), str(stderr), *flags, "-o", str(exe)], cwd=build, check=True)
        run = subprocess.run([str(exe)], cwd=build, capture_output=True, text=True, timeout=120)
        runs[name] = {"passed": run.returncode == 0 and "checks passed" in run.stdout,
            "sourceSha256": sha(source), "exeSha256": sha(exe), "output": run.stdout + run.stderr}
        print(name, runs[name]["output"].strip())
    result = {"passed": all(r["passed"] for r in runs.values()), "fixtureSha256": sha(fixture), "runs": runs}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n")
    raise SystemExit(0 if result["passed"] else 1)
