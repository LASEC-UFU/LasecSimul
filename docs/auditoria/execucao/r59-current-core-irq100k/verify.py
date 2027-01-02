#!/usr/bin/env python3
"""Verify the R59 paired IRQ100k campaign from its archived snapshots/logs."""
import hashlib
import json
import random
import statistics
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def read(name):
    return json.loads((ROOT / name).read_text(encoding="utf-8-sig"))


def sha(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def main():
    paired = read("paired7-results.json")
    assert len(paired) == 14
    ratios = []
    baseline, current = [], []
    for round_number in range(1, 8):
        rows = [row for row in paired if row["round"] == round_number]
        assert len(rows) == 2
        old = next(row for row in rows if row["variant"] == "old")
        new = next(row for row in rows if row["variant"] == "current")
        assert old["interrupts"] == new["interrupts"] == 50_000
        assert old["wallSeconds"] > 0 and new["wallSeconds"] > 0
        baseline.append(old["factor"])
        current.append(new["factor"])
        ratios.append(new["factor"] / old["factor"])

    rng = random.Random(59)
    bootstrap = [statistics.median(rng.choices(ratios, k=len(ratios))) for _ in range(50_000)]
    bootstrap.sort()

    snapshot_summary = read("paired-snapshots-summary.json")
    assert len(snapshot_summary) == 6
    for round_number in range(1, 4):
        old = next(row for row in snapshot_summary
                   if row["round"] == round_number and row["variant"] == "old")
        new = next(row for row in snapshot_summary
                   if row["round"] == round_number and row["variant"] == "current")
        old_state = read(Path(old["snapshot"]).name)
        new_state = read(Path(new["snapshot"]).name)
        assert old_state["warmRamHex"] == new_state["warmRamHex"]
        assert old_state["endRamHex"] == new_state["endRamHex"]
        assert old_state["ramBytes"] == new_state["ramBytes"] == 131_072

    factor_rows = read("matrix-results.json")
    assert len(factor_rows) == 18
    assert {str(row["factor"]) for row in factor_rows} == {"0", "1", "1.5", "2", "2.5", "3"}
    assert all(row["interrupts"] == 50_000 for row in factor_rows)
    factor_stats = {}
    for factor in {str(row["factor"]) for row in factor_rows}:
        values = [row["achievedFactor"] for row in factor_rows if str(row["factor"]) == factor]
        assert len(values) == 3
        factor_stats[factor] = {
            "median": statistics.median(values),
            "min": min(values),
            "max": max(values),
        }

    diagnostic_text = (ROOT / "diagnostic-current4.stdout.log").read_text(encoding="utf-8-sig")
    record = json.loads(next(line.split("=", 1)[1] for line in diagnostic_text.splitlines()
                             if line.startswith("checkedIrqBench=")))
    profile = record["nativeProfile"]
    assert profile["windowAttempts"] == profile["windowedBatches"] == 100_000
    assert profile["windowRefusals"] == 0 and profile["windowedCycles"] > 0
    assert record["interrupts"] == 50_000

    inputs = read("inputs.json")
    repo = ROOT.parents[3]
    for item in inputs["files"]:
        path = repo / item["path"]
        assert sha(path) == item["sha256"], str(path)
    external_checked = 0
    for item in inputs["externalFiles"]:
        path = Path(item["path"])
        if path.is_file():
            assert sha(path) == item["sha256"], str(path)
            external_checked += 1

    result = {
        "passed": True,
        "pairs": 7,
        "baselineMedianFactor": statistics.median(baseline),
        "currentMedianFactor": statistics.median(current),
        "medianPairedRatio": statistics.median(ratios),
        "medianRelativeGainPercent": (statistics.median(ratios) - 1) * 100,
        "medianPairedRatioBootstrap95": [bootstrap[1_249], bootstrap[48_749]],
        "pairedRatios": ratios,
        "snapshotPairsExactlyEqual": 3,
        "windowAttempts": profile["windowAttempts"],
        "windowedBatches": profile["windowedBatches"],
        "windowedCycles": profile["windowedCycles"],
        "windowRefusals": profile["windowRefusals"],
        "factorMatrixRows": len(factor_rows),
        "factorMatrix": factor_stats,
        "externalArtifactsRehashed": external_checked,
    }
    (ROOT / "report.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
