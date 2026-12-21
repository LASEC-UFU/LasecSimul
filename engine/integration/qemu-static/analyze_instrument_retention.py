"""Verify native instrument credit, lifecycle and regression evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def load(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def frozen(folder):
    manifest = load(folder / "sources.json")
    with zipfile.ZipFile(folder / "sources.zip") as archive:
        assert set(archive.namelist()) == set(manifest)
        for name, digest in manifest.items():
            assert hashlib.sha256(archive.read(name)).hexdigest() == digest, name
    return manifest


def text(path):
    raw = Path(path).read_bytes()
    return raw.decode("utf-16" if raw.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8", errors="replace")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("first", "final", "negative", "baseline", "fenced", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    inputs = {}

    def bind(path):
        path = Path(path)
        inputs[str(path)] = sha(path)
        return path

    original, final, negative = (frozen(p) for p in (args.first, args.final, args.negative))
    assert set(original) == set(final)
    assert [p for p in original if original[p] != final[p]] == [
        "extension/src/ipc/instrumentRetention.realCore.test.ts"]
    for folder in (args.first, args.final, args.negative):
        bind(folder / "sources.json")
        bind(folder / "sources.zip")
    for name, digest in final.items():
        assert sha(name) == digest, "current tested source changed: " + name

    artifacts = {}
    for path in (args.first / "native-binaries.json", args.first / "frontend-binaries.json",
                 args.final / "corrected-binaries.json"):
        bind(path)
        for name, digest in load(path).items():
            assert sha(name) == digest, name
            artifacts[name] = digest
    native = load(bind(args.first / "native-ctest.json"))
    assert native["exit"] == 0
    log = bind(native["log"])
    assert sha(log) == native["sha256"]
    native_text = text(log)
    assert "100% tests passed out of 12" in native_text
    assert "retention credits: OK" in native_text
    assert "PULADO:" not in native_text and "FALHOU:" not in native_text
    for name in ("build.log", "compile.log", "compile-test.log", "probe-build.log",
                 "probe-second-build.log", "probe-second.log", "retention-desktop.log"):
        bind(args.first / name)
    assert "retention credits: OK" in text(args.first / "probe-second.log")
    # The first real-IPC test drained a moving producer head. Keep its failed
    # assertion; the only final source difference bounds each drain to a fixed head.
    assert "second reader still holds producer" in text(args.first / "retention-desktop.log")
    bind(args.final / "compile-test.log")

    suites = load(bind(args.first / "frontend-tests.json"))
    assert len(suites) == 12
    existing = load(bind(args.first / "existing-ipc-tests.json"))
    assert {(r["test"], r["profile"]) for r in existing} == {
        (test, profile) for test in ("instrumentHistory", "electricalHistoryFlow")
        for profile in ("desktop", "shared-host")
    } | {("scopeSeries", "desktop")}
    retention = load(bind(args.final / "retention-tests.json"))
    assert {r["profile"] for r in retention} == {"desktop", "shared-host"}
    holds = []
    for row in suites + existing + retention:
        assert row["exit"] == 0
        log = bind(row["log"])
        assert sha(log) == row["sha256"]
        if row in retention:
            content = text(log)
            actual = list(map(int, re.findall(r"NATIVE_RETENTION_HOLD .* time=(\d+) loss=0", content)))
            assert actual == [1023000, 2046000, 3069000]
            assert "rows=3070 sameAnalogDigital=1 removedReadable=1 finalTail=1" in content
            assert "horizon=8191000 rows=8192 loss=0" in content
            assert "Native instrument retention real Core: PASS" in content
            holds.extend(actual + [8191000])

    guard = "core/src/session/InstrumentHistoryCaptures.hpp"
    with zipfile.ZipFile(args.first / "sources.zip") as positive_zip, \
            zipfile.ZipFile(args.negative / "sources.zip") as negative_zip:
        for name in negative:
            expected = positive_zip.read(name)
            if name == guard:
                old = b"minimum=std::min(minimum,sub.acknowledged);"
                assert expected.count(old) == 1
                expected = expected.replace(old, b"minimum=minimum==UINT64_MAX?sub.acknowledged:std::max(minimum,sub.acknowledged);")
            assert negative_zip.read(name) == expected
    negative_log = text(bind(args.negative / "run.log"))
    assert "FALHOU: slowest reader determines producer horizon" in negative_log
    assert "FALHOU: minimum acknowledged cursor controls free rows" in negative_log
    bind(args.negative / "build.log")
    bind(args.negative / "negative.exe")
    bind(args.first / "retention-probe-second.exe")
    probes = load(bind(args.final / "probe-recheck.json"))
    assert [row["exit"] for row in probes] == [0, 1]
    for row in probes:
        assert row["exit"] == row["expected"]
        assert sha(bind(row["program"])) == row["binarySha256"]
        assert sha(bind(row["log"])) == row["sha256"]

    baseline, fenced = (load(bind(p)) for p in (args.baseline, args.fenced))
    assert baseline["passed"] and fenced["passed"]
    assert not baseline["consumerFence"] and fenced["consumerFence"]
    assert not baseline["onlyOne"] and not fenced["onlyOne"]
    assert len(baseline["runs"]) == len(fenced["runs"]) == 14
    assert baseline["sourceBindings"] == fenced["sourceBindings"]
    additional = set(baseline["sourceBindings"]) - set(original)
    assert additional == {
        "test/core/components/DynamicPinsTest.cpp", "test/core/components/LogicComponentsTest.cpp",
        "test/core/components/PassiveComponentsTest.cpp", "test/core/plugins/PluginLoaderRealDllTest.cpp",
        "engine/benchmarks/firmware/stm32/mixed_gpio_echo.c", "engine/benchmarks/firmware/stm32/Makefile",
        "vnext_prototype/guest_stm32_selftest/stm32f405rg.ld",
        *["vnext_prototype/guest_stm32_selftest/src/" + name
          for name in ("board.c", "startup.c", "selftest.h", "stm32f405.h")],
    }
    for report in (baseline, fenced):
        for name, digest in report["sourceBindings"].items():
            if name in original:
                assert original[name] == digest, name
            else:
                assert sha(name) == digest, name
        archive_path = bind(report["sourceArchive"])
        assert sha(archive_path) == report["sourceArchiveSha256"]
        with zipfile.ZipFile(archive_path) as archive:
            for name, digest in report["sourceBindings"].items():
                assert hashlib.sha256(archive.read(name)).hexdigest() == digest
        for name, digest in report["binaries"].items():
            assert sha(bind(name)) == digest
    for a, b in zip(baseline["runs"], fenced["runs"]):
        assert a["passed"] and b["passed"]
        assert (a["clock"], a["factor"], a["dynamic"], a["samples"]) == \
               (b["clock"], b["factor"], b["dynamic"], b["samples"])
        assert len(b["consumerFences"]) == 2 and len(b["consumerStops"]) == 1

    q = args.first.parent
    preserved = {
        "engine/integration/qemu-static/results/2026-12-19-host-audio-full.json": "4ec46b3c1bf85cc80193c912c122ebcd429038f72d52824c023b0ee9499dbf9a",
        "engine/build/audit/p5-host-audio-inventory.json": "1e020d03ee3cb1e5eb4e345e1aac33d0b4a329c1e2b1f0723fef6ac0a5bdbe56",
        str(q / "out-module/qemu-system-arm.exe"): "a54fd1f037582827a1270d430f227badc2e613e27af9a8ea89a417f05f9def58",
        str(q / "out-module/lqemu-arm.dll"): "65242389c7bf77b16147864f2421512f52003da7c8fdbb382b383d316b9191c6",
        "core/build/Release/lasecsimul-core.exe": "d6c82feb51659cd42ea49532f7b92b23f4b6befdcce0a7c3c6ec62a885f5f0a0",
    }
    for name, digest in preserved.items():
        assert sha(bind(name)) == digest
    result = dict(passed=True, inputs=inputs, sources=len(final), artifacts=len(artifacts),
                  nativeTests=12, frontendSuites=12, existingIpcRuns=5,
                  retentionProfiles=2, nativeHolds=holds, finalMixedRowsPerProfile=3070,
                  fullAnalogRowsPerProfile=8192, slowestReaderNegativeConfirmed=True,
                  mixedRegressionCases=28, mixedSamplesExactlyPreserved=112,
                  mixedAdditionalSources=sorted(additional),
                  preserved=preserved, analyzerSha256=sha(__file__),
                  initialFailure="Unbounded test drain followed newly produced pages; corrected fixture drains a fixed sequence head. Native production bytes did not change.",
                  scope="Native capture backend and IPC only. Production electrical panel still uses read-only cursors. Mixed regression has no active native retention subscriptions. No old-grant admission, arbitrary subcycle, sustained rate, durable browser storage, public TCG, license or production-promotion acceptance.")
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({k: v for k, v in result.items() if k not in ("inputs", "preserved")}, indent=2))


if __name__ == "__main__":
    main()
