#!/usr/bin/env python3
"""Validate the checked-IRQ global-rate measurement receipts."""
from __future__ import annotations

import hashlib
import json
import statistics
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
EVIDENCE = Path(__file__).resolve().parent
EXECUTABLE = ROOT / "core/build/Release/core_checked_irq_bench.exe"
PROVIDER = ROOT / "build/lqemu-dev/f411-main-v9-1bfd9b845683-3170c07b/lqemu-cpu-arm.dll"
DESCRIPTOR = EVIDENCE / "stm32f405-timers-clockprofile.xml"
FIRMWARE = ROOT / "engine/benchmarks/firmware/stm32/checked_irq.S"
FACTORS = (0.0, 1.0, 1.5, 2.0, 2.5, 3.0)


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


rows = []
for round_index in range(3):
    for factor in FACTORS:
        label = (str(int(factor)) if factor.is_integer() else str(factor)).replace(".", "_")
        log = EVIDENCE / f"round-{round_index}-factor-{label}.log"
        raw = log.read_bytes()
        encoding = "utf-16" if raw.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8"
        body = raw.decode(encoding, errors="replace")
        receipts = [line.partition("=")[2] for line in body.splitlines()
                    if line.startswith("checkedIrqBench=")]
        assert len(receipts) == 1, f"{log.name}: expected one receipt"
        row = json.loads(receipts[0])
        assert row["passed"] and row["irqHz"] == 100000
        assert row["requestedFactor"] == factor
        assert row["interrupts"] == 50000 and row["measuredVirtualNs"] == 500000000
        assert row["warmupNs"] == 100000000 and row["profileEnabled"] is False
        assert row["affinityRestored"] and row["shutdownCompleted"]
        assert row["ownerCpu"] == 4 and row["pacingSleepNs"] == 0
        row["round"] = round_index
        row["log"] = log.name
        rows.append(row)

assert len(rows) == 18
summary = []
for factor in FACTORS:
    group = [row for row in rows if row["requestedFactor"] == factor]
    observed = [row["achievedFactor"] for row in group]
    summary.append({
        "requestedFactor": factor,
        "medianAchievedFactor": statistics.median(observed),
        "minAchievedFactor": min(observed),
        "maxAchievedFactor": max(observed),
        "runs": len(group),
    })

manifest = {
    "status": "passed",
    "fixture": "checked-exclusive STM32F405 descriptor, 100 kHz IRQ, 16 MHz clock",
    "runs": len(rows),
    "factors": list(FACTORS),
    "allRunsPassed": True,
    "allRunsDelivered50000Interrupts": True,
    "allRunsRestoredAffinityAndShutdown": True,
    "executableSha256": sha256(EXECUTABLE),
    "inputSha256": {
        "provider": sha256(PROVIDER),
        "descriptor": sha256(DESCRIPTOR),
        "firmware": sha256(FIRMWARE),
    },
    "medianAchievedFactorAcrossRuns": statistics.median(row["achievedFactor"] for row in rows),
    "hostCpuNsPerInterruptMedian": statistics.median(row["hostCpuNs"] / row["interrupts"] for row in rows),
    "summary": summary,
    "receipts": [{key: row[key] for key in (
        "log", "round", "requestedFactor", "achievedFactor", "wallSeconds", "hostCpuNs",
        "interrupts", "affinityRestored", "shutdownCompleted") } for row in rows],
}
(EVIDENCE / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
print(json.dumps({key: manifest[key] for key in (
    "status", "runs", "medianAchievedFactorAcrossRuns", "hostCpuNsPerInterruptMedian", "summary")}, indent=2))
