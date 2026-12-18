#!/usr/bin/env python3
"""Verify actual UART TX traces and compiled provenance, not end-to-end UART acceptance.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from fractions import Fraction
import hashlib
import json
import re
from pathlib import Path
from verify_registry import verify_differential

ROOT = Path(__file__).resolve().parents[3]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def ceil(value):
    return -(-value.numerator // value.denominator)


def trace_check(rows, rounds):
    frames = []
    for row in rows:
        if "data" in row:
            frames.append((row, []))
        elif "edge_ps" in row and frames:
            frames[-1][1].append((row["edge_ps"], row["level"]))
        else:
            raise ValueError("unknown or orphan trace record")
    payloads = []
    previous = None
    fractional = 0
    continued = 0
    edge_count = 0
    for frame, actual_edges in frames:
        den, num = frame["half_period_den"], frame["half_period_num"]
        phase = frame["phase"]
        if not 0 <= phase < den or num < den: raise ValueError("invalid UART rational clock")
        start = Fraction(frame["start_ps"] - bool(phase)) + Fraction(phase, den)
        period = Fraction(num, den)
        width, parity, stops = frame["data_bits"], frame["parity"], frame["stop_half_bits"]
        if not 5 <= width <= 9 or parity not in (0, 1, 2) or stops not in (1, 2, 3, 4):
            raise ValueError("invalid UART format")
        slots = 1 + width + bool(parity)
        end = start + (slots * 2 + stops) * period
        if ceil(end) != frame["end_ps"] or ceil(end / 1000) != frame["deadline_ns"]:
            raise ValueError("actual UART timer deadline does not match exact rational frame")
        bits = [0] + [(frame["data"] >> i) & 1 for i in range(width)]
        if parity: bits.append((sum(bits) + (parity == 2)) % 2)
        bits.append(1)
        expected = []
        previous_level = 1
        for slot, bit in enumerate(bits):
            if bit != previous_level:
                expected.append((ceil(start + slot * 2 * period), bit))
                previous_level = bit
        if frame["idle"]:
            if actual_edges: raise ValueError("idle UART frame emitted data edges")
            payloads.append(bytearray())
            previous = None
        else:
            if actual_edges != expected: raise ValueError("materialized UART edges differ from data/parity and rational clock")
            if not payloads: raise ValueError("missing initial idle frame")
            payloads[-1].append(frame["data"])
        if previous and frame["start_ps"] == previous["end_ps"]:
            old_end = previous["exact_end"]
            if start != old_end: raise ValueError("fractional phase lost between contiguous UART frames")
            continued += 1
        if phase: fractional += 1
        edge_count += len(actual_edges)
        previous = {**frame, "exact_end": end}
    expected_payload = (b"[MMIO] word_errors=0 read_lane_errors=0 lane_errors=0 id=10076413\r\n"
                        b"[BITBAND] errors=0 word=aaaaaaaa smc=1\r\n[PRONTO]\r\n")
    if len(payloads) != rounds or any(p != expected_payload for p in payloads):
        raise ValueError("UART trace does not reproduce every complete firmware output/reload")
    if fractional == 0 or continued < rounds * 100: raise ValueError("insufficient actual rational/contiguous transmission coverage")
    return {"frames": len(frames), "edges": edge_count, "fractional_origins": fractional,
            "contiguous_phase_checks": continued, "reloads": len(payloads)}


def verify(args):
    manifest = json.loads((args.source / ".lqemu-uart-signal.json").read_text())
    inventory = json.loads(args.inventory.read_text())
    if inventory["inputs_newer_than_object"] or inventory["extra_objects_without_depfiles"]:
        raise ValueError("stale or incomplete compiled input evidence")
    for name, digest in manifest["sources"].items():
        if sha(ROOT / name) != digest: raise ValueError(f"staging input changed: {name}")
    for name, digest in manifest["outputs"].items():
        section = "includes" if name.startswith("include/") or name.endswith(".inc") else "sources"
        if sha(args.source / name) != digest or inventory[section][name]["sha256"] != digest:
            raise ValueError(f"compiled UART input mismatch: {name}")
    differential = json.loads(args.differential.read_text())
    dll = verify_differential(differential, args.dll)
    if differential.get("uartModes") != {"a": "legacy", "b": "legacy"}:
        raise ValueError("default-mode compatibility campaign required")
    campaign = json.loads(args.campaign.read_text())
    if not campaign["passed"] or campaign["rounds"] < 6 or len(campaign["runs"]) != campaign["rounds"]:
        raise ValueError("incomplete actual UART firmware campaign")
    if campaign["binary"]["dllSha256"] != dll or campaign["coreSha256"] != sha(args.core) or campaign["firmwareSha256"] != sha(args.firmware):
        raise ValueError("UART campaign artifact mismatch")
    if any(not c["passed"] for c in campaign["checks"]): raise ValueError("firmware condition failed")
    if campaign.get("uartMode") != "rational" or campaign.get("uartTraceSha256") != sha(args.trace):
        raise ValueError("UART mode/trace not bound to the actual firmware campaign")
    rows = [json.loads(line) for line in args.trace.read_text().splitlines()]
    wire = {}
    if args.adapter or args.observer:
        if not args.adapter or not args.observer: raise ValueError("wire verification requires both adapter and observer campaign")
        adapter_hash = sha(args.adapter)
        observers = json.loads(args.observer.read_text())
        verify_differential(observers, args.dll)
        if observers["binaries"]["a"]["dllSha256"] != dll or observers.get("uartModes") != {"a": "rational", "b": "rational"}:
            raise ValueError("observer comparison must use the same owned DLL in rational mode")
        if observers.get("observers") != {"a": "", "b": "PA2"}:
            raise ValueError("observer coverage missing")
        if campaign.get("adapterSha256") != adapter_hash: raise ValueError("reload campaign used a different adapter")
        for report in (differential, observers):
            for run in report["runs"]:
                if run.get("adapterSha256") != adapter_hash or run.get("uartMode") != report["uartModes"][run["version"]]:
                    raise ValueError("adapter artifact or actual UART mode differs between runs")
                if any(not re.search(r"\berros=0(?: |$)", line) for line in run["lines"]):
                    raise ValueError("firmware reported UART data/framing errors")
                if report is observers and run.get("observer") != report["observers"][run["version"]]:
                    raise ValueError("actual observer configuration differs from requested comparison")
        names = ("core/include/lasecsimul/adapter/UartWire.hpp", "mcu-adapters/st-common/src/Stm32Adapter.cpp",
                 "mcu-adapters/common/adapter.cmake", "engine/core/src/time.c", "engine/core/include/lqemu/time.h",
                 "engine/signal/src/uart.c", "engine/signal/include/lqemu/uart.h")
        if any((ROOT / name).stat().st_mtime_ns > args.adapter.stat().st_mtime_ns for name in names):
            raise ValueError("adapter source newer than its binary")
        wire = {"adapterSha256": adapter_hash, "wireSources": {name: sha(ROOT / name) for name in names},
                "observerSha256": sha(args.observer), "observer_runs": len(observers["runs"])}
    paced = {}
    if args.paced:
        if not wire or not args.paced_firmware or not args.paced_legacy:
            raise ValueError("paced verification requires wire evidence, paced firmware and legacy comparison")
        rates = set()
        differences = []
        reports = []
        expected = 1023 * ((84_000_000 + 115200 // 2) // 115200) * 20
        for path in [*args.paced, args.paced_legacy]:
            report = json.loads(path.read_text())
            legacy = path == args.paced_legacy
            if not report["passed"] or report["rounds"] < 6 or len(report["runs"]) != report["rounds"] or any(not c["passed"] for c in report["checks"]):
                raise ValueError("paced UART campaign incomplete")
            if (report["dllSha256"], report["adapterSha256"], report["coreSha256"], report["firmwareSha256"]) != (
                dll, wire["adapterSha256"], sha(args.core), sha(args.paced_firmware)):
                raise ValueError("paced UART artifacts differ")
            if report["uartMode"] != ("legacy" if legacy else "rational") or report["exact"] == legacy:
                raise ValueError("paced UART mode mismatch")
            if not legacy:
                rate = report["requestedRate"]
                if rate in rates: raise ValueError("duplicate paced speed coverage")
                rates.add(rate)
            delta = []
            for run in report["runs"]:
                match = re.fullmatch(r"\[PACED\] n=(\d+) errors=(\d+) sum=(\d+) min=(\d+) max=(\d+) expected=(\d+)", run["line"])
                if not match: raise ValueError("incomplete paced firmware measurement")
                n, errors, total, minimum, maximum, oracle = map(int, match.groups())
                if n != 1024 or errors or oracle != expected or minimum <= 0 or not minimum * 1023 <= total <= maximum * 1023:
                    raise ValueError("invalid paced firmware data or divider oracle")
                if not legacy and abs(total - expected) > 64: raise ValueError("paced UART accumulated clock error")
                delta.append(total - expected)
            if not legacy: differences.extend(delta)
            reports.append({"file": str(path), "sha256": sha(path), "requestedRate": report["requestedRate"], "legacy": legacy, "cycleErrors": delta})
        if rates != {0, 1, 1.5, 2, 2.5, 3}: raise ValueError("missing requested UART speed factors")
        paced = {"paced": {"firmwareSha256": sha(args.paced_firmware), "expectedCycles": expected,
            "rates": sorted(rates), "minCycleError": min(differences), "maxCycleError": max(differences),
            "campaigns": reports, "limit": "requested rate coverage for UART RX precision only; achieved wall-clock speed not verified"}}
    return {"passed": True, **wire, **paced,
        "scope": "owned USART TX rational deadlines/waveforms, rational wire RX sampling and observer equality" if wire else
                 "actual USART TX rational deadlines/owned waveforms and legacy-mode compatibility; no end-to-end timing acceptance",
        "dllSha256": dll, "coreSha256": sha(args.core), "firmwareSha256": sha(args.firmware),
        "trace": {"file": str(args.trace), "sha256": sha(args.trace), **trace_check(rows, campaign["rounds"])},
        "campaignSha256": sha(args.campaign), "differentialSha256": sha(args.differential),
        "inventorySha256": sha(args.inventory), "manifestSha256": sha(args.source / ".lqemu-uart-signal.json")}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "inventory", "dll", "core", "firmware", "campaign", "trace", "differential", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--adapter", type=Path)
    parser.add_argument("--observer", type=Path)
    parser.add_argument("--paced", type=Path, action="append")
    parser.add_argument("--paced-firmware", type=Path)
    parser.add_argument("--paced-legacy", type=Path)
    args = parser.parse_args()
    result = verify(args)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result["trace"]))
