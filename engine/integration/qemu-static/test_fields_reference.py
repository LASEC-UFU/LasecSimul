#!/usr/bin/env python3
"""Compare the field facade with a preserved header, outside the library.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def probe():
    declarations, functions, calls = [], [], []
    for bits in (8, 16, 32, 64):
        declarations.append(f"REG{bits}(T{bits}, {bits // 8})")
        cases = sorted({(start, width) for width in (1, 2, 3, bits // 2, bits - 1, bits)
                        for start in (0, (bits - width) // 2, bits - width)})
        for i, (start, width) in enumerate(cases):
            r, f, shared = f"T{bits}", f"F{i}", f"S{bits}_{i}"
            declarations += [f"FIELD({r}, {f}, {start}, {width})", f"SHARED_FIELD({shared}, {start}, {width})"]
            body = [f"mix(A_{r}); mix(R_{r}); mix(R_{r}_{f}_MASK); mix(R_{r}_{f}_SHIFT); mix(R_{r}_{f}_LENGTH);",
                    f"mix(FIELD_EX{bits}(x, {r}, {f})); mix(FIELD_DP{bits}(x, {r}, {f}, v));",
                    f"mix(FIELD_SDP{bits}(x, {r}, {f}, signed_value(v)));",
                    f"mix(SHARED_FIELD_EX{bits}(x, {shared})); mix(SHARED_FIELD_DP{bits}(x, {shared}, v));"]
            if bits >= 32:
                body += [f"mix(FIELD_SEX{bits}(x, {r}, {f}));",
                         f"uint{bits}_t a[3] = {{0, (uint{bits}_t)x, 0}};",
                         f"mix(ARRAY_FIELD_EX{bits}(a, {r}, {f})); ARRAY_FIELD_DP{bits}(a, {r}, {f}, v)",
                         f"mix(a[1]); mix(SHARED_ARRAY_FIELD_EX{bits}(a, 1, {shared}));",
                         f"SHARED_ARRAY_FIELD_DP{bits}(a, 1, {shared}, v) mix(a[1]);"]
            else:
                body += ["#ifndef FIELD_REFERENCE_OLD", f"if (FIELD_SEX{bits}(x, {r}, {f}) != oracle_signed((uint{bits}_t)x, {start}, {width})) abort();", "#endif"]
            functions.append(f"static void run_{bits}_{i}(uint64_t x, uint64_t v) {{\n" + "\n".join(body) + "\n}")
            calls.append(f"{{ uint64_t storage = next_word(); uint64_t value = next_word(); run_{bits}_{i}(storage, value); }}")
    return """
#ifdef FIELD_REFERENCE_OLD
#include "qemu/osdep.h"
#include FIELD_REFERENCE_HEADER
#else
#include "hw/registerfields.h"
#endif
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
static uint64_t hash = UINT64_C(1469598103934665603), state = UINT64_C(0x92f8b4d2);
static uint64_t next_word(void) { state ^= state << 13; state ^= state >> 7; state ^= state << 17; return state; }
static void mix(uint64_t n) { hash = (hash ^ n) * UINT64_C(1099511628211); }
static int64_t signed_value(uint64_t n) { return n & 1 ? -1 - (int64_t)(n >> 1) : (int64_t)(n >> 1); }
#ifndef FIELD_REFERENCE_OLD
static int64_t oracle_signed(uint64_t n, unsigned shift, unsigned width) {
    int64_t result = 0;
    for (unsigned i = 0; i + 1 < width; ++i) if ((n >> (shift + i)) & 1) result += INT64_C(1) << i;
    if ((n >> (shift + width - 1)) & 1) result -= INT64_C(1) << (width - 1);
    return result;
}
#endif
""" + "\n".join(declarations + functions) + """
static unsigned trace;
static uint32_t get_storage(void) { trace = trace * 10 + 2; return 0xabcdef; }
static uint32_t get_value(void) { trace = trace * 10 + 1; return 1; }
int main(void) {
    for (unsigned turn = 0; turn < 256; ++turn) {
""" + "\n".join(calls) + """
    }
    trace = 0; mix(FIELD_DP32(get_storage(), T32, F0, get_value()));
    if (trace != 12) return 2;
    printf("%016" PRIx64 "\\n", hash);
    return 0;
}
""", len(calls)


def test(source, build, reference, output):
    source, build, reference = source.resolve(), build.resolve(), reference.resolve()
    cflags = shlex.split(subprocess.run(["pkg-config", "--cflags", "glib-2.0"], check=True, capture_output=True, text=True).stdout)
    common = ["gcc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", *cflags,
              "-I" + str(ROOT / "engine/core/include"),
              "-I" + str(build), "-I" + str(source / "include"), "-I" + str(source),
              "-I" + str(ROOT / "engine/integration/qemu-static/include")]
    includes = ['#include "qemu/osdep.h"', f'#include "{reference.as_posix()}"']
    generated, cases = probe()
    with tempfile.TemporaryDirectory(prefix="lqemu-field-contracts-") as tmp:
        tmp = Path(tmp); c = tmp / "probe.c"; c.write_text(generated, encoding="utf-8")
        runs = {}
        for name in ("old", "new"):
            # New facade must be selected before the prepared tree's include path.
            command = common.copy()
            if name == "old":
                command += ["-Wno-unused-parameter", "-DFIELD_REFERENCE_OLD", '-DFIELD_REFERENCE_HEADER="' + reference.as_posix() + '"']
            else:
                command.insert(1, "-I" + str(ROOT / "engine/integration/qemu-static/include"))
            exe = tmp / f"{name}.exe"
            subprocess.run(command + [str(c), "-lglib-2.0", "-lintl", "-liconv", "-o", str(exe)], check=True)
            run = subprocess.run([str(exe)], check=True, capture_output=True, text=True, timeout=30)
            runs[name] = run.stdout.strip()
        diagnostics = {}
        for name in ("old", "new"):
            prefix = "\n".join(includes if name == "old" else ['#include "hw/registerfields.h"'])
            for signed, value in ((False, "7"), (False, "8"), (True, "3"), (True, "4"), (True, "-4")):
                c.write_text(prefix + f"\nREG32(D, 0) FIELD(D, F, 0, 3)\nuint32_t f(void) {{ return FIELD_{'S' if signed else ''}DP32(0, D, F, {value}); }}\n", encoding="utf-8")
                command = common.copy()
                if name == "new": command.insert(1, "-I" + str(ROOT / "engine/integration/qemu-static/include"))
                else: command.append("-Wno-unused-parameter")
                run = subprocess.run(command + ["-Werror=overflow", "-c", str(c), "-o", str(tmp / "diag.obj")], capture_output=True, text=True)
                # This compiler profile diagnoses the unsigned 3-bit value 8;
                # signed bit-field constants use its existing truncation rule.
                expect_ok = signed or value != "8"
                if (run.returncode == 0) != expect_ok:
                    raise ValueError(f"unexpected {name} constant diagnostic for {signed}/{value}: {run.stderr}")
                diagnostics[f"{name}-{'signed' if signed else 'unsigned'}-{value}"] = "accepted" if expect_ok else "overflow rejected"
        missing_legacy_helpers = []
        for bits in (8, 16):
            c.write_text("\n".join(includes) + f"\nREG{bits}(D, 0) FIELD(D, F, 0, 3)\nint f(uint{bits}_t x) {{ return FIELD_SEX{bits}(x, D, F); }}\n", encoding="utf-8")
            run = subprocess.run(common + ["-Wno-unused-parameter", "-c", str(c), "-o", str(tmp / "narrow.obj")], capture_output=True, text=True)
            if run.returncode == 0 or f"sextract{bits}" not in run.stderr:
                raise ValueError("legacy narrow signed helper assumption changed")
            missing_legacy_helpers.append(f"sextract{bits}")
        oracle_exe = tmp / "bitwise-oracle.exe"
        subprocess.run(["gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "engine/core/include"),
                        str(ROOT / "engine/tests/field_test.c"), "-o", str(oracle_exe)], check=True)
        oracle = subprocess.run([str(oracle_exe)], check=True, capture_output=True, text=True, timeout=30)
        inputs = [ROOT / "engine/core/include/lqemu/field.h", ROOT / "engine/integration/qemu-static/include/hw/registerfields.h",
                  ROOT / "engine/tests/field_test.c", Path(__file__).resolve()]
        report = {"passed": runs["old"] == runs["new"], "facade_fields": cases, "rounds": 256, "checksums": runs,
                  "operand_evaluation": "value then storage; each once", "constant_diagnostics": diagnostics,
                  "reference_header_sha256": hashlib.sha256(reference.read_bytes()).hexdigest(),
                  "narrow_signed_extraction": "new facade checked against bitwise oracle; legacy sextract8/16 helpers absent",
                  "legacy_helpers_confirmed_missing": missing_legacy_helpers,
                  "engine_bitwise_oracle": {"passed": oracle.returncode == 0, "ranges": 2080, "samples_per_range": 32, "stdout": oracle.stdout},
                  "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}}
        output.parent.mkdir(parents=True, exist_ok=True); output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        if not report["passed"]: raise ValueError(f"field checksums differ: {runs}")
        print(f"register fields: {cases} declarations x 256 rounds; checksum {runs['new']}; constant diagnostics passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "build", "reference", "output"): parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    test(args.source, args.build, args.reference, args.output)
