#!/usr/bin/env python3
"""Verify the diagnostic counters and source hashes archived for R60."""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent
REPO = ROOT.parents[3]
record_line = next(line for line in (ROOT / "diagnostic.stdout.log").read_text(encoding="utf-8-sig").splitlines()
                   if line.startswith("checkedIrqBench="))
record = json.loads(record_line.split("=", 1)[1])
profile = record["nativeProfile"]
report = json.loads((ROOT / "report.json").read_text(encoding="utf-8-sig"))
inputs = json.loads((ROOT / "inputs.json").read_text(encoding="utf-8-sig"))
assert record["passed"] and record["interrupts"] == 50_000
assert profile["windowAttempts"] == profile["windowedBatches"] == 100_000
assert profile["windowedCycles"] == 550_000 and profile["windowRefusals"] == 0
assert profile["windowEventCaps"] == 100_000
assert profile["windowQuietEventCaps"] == 0
assert profile["windowEventTimers"] == 49_999
assert profile["windowEventCallbacks"] == 50_001
assert profile["windowSoftEvents"] == 100_000 and profile["windowHardEvents"] == 0
assert profile["scheduledCommits"] == profile["stagedWriteCommits"] == 50_000
assert profile["mmioReadCommits"] == profile["mmioWriteCommits"] == profile["afterAdvanceCommits"] == 0
assert profile["windowRunUntilCaps"] == 49_990
for name in ("windowStepCaps", "windowPacingCaps", "windowExactCaps", "windowConsumerCaps", "windowProducerCaps"):
    assert profile[name] == 0, name
for item in inputs["files"]:
    path = REPO / item["path"]
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    assert digest == item["sha256"], str(path)
for item in inputs["externalFiles"]:
    path = Path(item["path"])
    if path.is_file():
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        assert digest == item["sha256"], str(path)
assert report["windowAttempts"] == profile["windowAttempts"]
assert report["meanCyclesPerBatch"] == 5.5
assert report["stagedWriteCommits"] == report["interrupts"]
print("R60 verified: event caps=100000, quiet=0, runUntil=49990, mean batch=5.5 cycles")
