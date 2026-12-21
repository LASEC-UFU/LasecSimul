"""Check processed-Webview receipts against real native retention and lifecycle evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile
from analyze_instrument_retention import frozen, load, sha, text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("first", "final", "negative", "mixed", "baseline", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    inputs = {}

    def bind(path):
        path = Path(path)
        inputs[str(path)] = sha(path)
        return path

    first, final = frozen(args.first), frozen(args.final)
    assert set(first) == set(final)
    changed = {name for name in first if first[name] != final[name]}
    assert changed == {
        "extension/src/ipc/CoreClient.test.ts", "extension/src/ipc/CoreClient.ts",
        "extension/src/ipc/electricalPanelRetention.realCore.test.ts",
        "extension/src/ui/panels/ElectricalInstrumentPanel.ts",
        "extension/src/visual/ElectricalHistoryFlow.test.ts", "extension/src/visual/ElectricalHistoryFlow.ts",
        "extension/src/visual/electricalPanels.test.ts",
    }
    for folder in (args.first, args.final):
        bind(folder / "sources.json")
        bind(folder / "sources.zip")
    for name, digest in final.items():
        assert sha(name) == digest, name
    artifacts = {}
    native_artifacts = load(bind(args.first / "native-binaries.json"))
    initial_frontend = load(bind(args.first / "frontend-binaries.json"))
    final_frontend = load(bind(args.final / "frontend-binaries.json"))
    for manifest in (native_artifacts, initial_frontend, final_frontend):
        for name, digest in manifest.items():
            assert sha(name) == digest, name
            artifacts[name] = digest
    for name, digest in final_frontend.items():
        assert sha(Path(name).relative_to(args.final)) == digest
    native = load(bind(args.first / "native-ctest.json"))
    assert native["exit"] == 0 and sha(bind(native["log"])) == native["sha256"]
    native_text = text(native["log"])
    assert "100% tests passed out of 12" in native_text and "retention credits: OK" in native_text
    assert "PULADO:" not in native_text and "FALHOU:" not in native_text
    assert "retention credits: OK" in text(bind(args.first / "probe.log"))
    bind(args.first / "probe-build.log")
    bind(args.first / "retention-probe.exe")
    for folder, names in ((args.first, ("build.log", "compile.log", "compile-test.log")),
                          (args.final, ("compile.log", "compile-second.log", "compile-test-second.log"))):
        for name in names:
            bind(folder / name)

    def test_rows(path, count):
        rows = load(bind(path))
        assert len(rows) == count
        for row in rows:
            assert row["exit"] == 0
            assert sha(bind(row["log"])) == row["sha256"]
        return rows

    test_rows(args.first / "frontend-tests.json", 13)
    test_rows(args.first / "panel-retention-tests.json", 2)
    test_rows(args.first / "existing-ipc-tests.json", 7)
    test_rows(args.final / "frontend-tests.json", 13)
    ipc = test_rows(args.final / "ipc-tests.json", 9)
    assert {(row["test"], row["profile"]) for row in ipc} == {
        (name, profile) for name in ("electricalPanelRetention", "instrumentHistory", "electricalHistoryFlow", "instrumentRetention")
        for profile in ("desktop", "shared-host")
    } | {("scopeSeries", "desktop")}
    holds = []
    for row in ipc:
        if row["test"] != "electricalPanelRetention":
            continue
        content = text(row["log"])
        actual = list(map(int, re.findall(r"PANEL_NATIVE_HOLD .* time=(\d+) processedOnly=1", content)))
        assert actual == [1023000, 2046000, 3069000]
        assert "rows=3070 values=1 loss=0 cachedAfterRemove=1 lostRegistration=1 lostAck=1" in content
        assert "inactiveRebound=1 acquired=1" in content
        assert "Electrical panel retention real Core: PASS" in content
        holds.extend(actual)

    negative_manifest = load(bind(args.negative / "artifacts.json"))
    negative_zip = bind(args.negative / "artifacts.zip")
    assert set(negative_manifest) == {Path(name).relative_to(args.final).as_posix() for name in final_frontend}
    with zipfile.ZipFile(negative_zip) as archive:
        assert set(archive.namelist()) == set(negative_manifest)
        for name, digest in negative_manifest.items():
            data = archive.read(name)
            assert hashlib.sha256(data).hexdigest() == digest
            expected = (args.final / name).read_bytes()
            if name == "extension/out-test/src/visual/ElectricalHistoryFlow.js":
                needle = b"            this.resend();"
                assert expected.count(needle) == 1
                expected = expected.replace(needle, b"            void this.consumer.acknowledge?.(chunk.generation, chunk.toSeq).catch(() => {});\n" + needle)
            assert data == expected, name
    negative = load(bind(args.negative / "run.json"))
    assert negative["exit"] == 1 and sha(bind(negative["log"])) == negative["sha256"]
    assert "neither native read nor successful post releases credits" in text(negative["log"])

    mixed, baseline = load(bind(args.mixed)), load(bind(args.baseline))
    assert mixed["passed"] and baseline["passed"] and not mixed["onlyOne"] and not mixed["consumerFence"]
    assert len(mixed["runs"]) == len(baseline["runs"]) == 14
    cases = {(clock, factor, dynamic) for clock in ("legacy", "rational")
             for factor, dynamic in [(1, False), (1.5, False), (2, False), (2.5, False), (3, False), (0, False), (1, True)]}
    assert {(r["clock"], r["factor"], r["dynamic"]) for r in mixed["runs"]} == cases
    for a, b in zip(mixed["runs"], baseline["runs"]):
        assert a["passed"] and b["passed"] and a["samples"] == b["samples"]
    archive = bind(mixed["sourceArchive"])
    assert sha(archive) == mixed["sourceArchiveSha256"]
    with zipfile.ZipFile(archive) as z:
        for name, digest in mixed["sourceBindings"].items():
            assert hashlib.sha256(z.read(name)).hexdigest() == digest
            assert sha(name) == digest
            if name in first:
                assert first[name] == digest
    for name, digest in mixed["binaries"].items():
        assert sha(bind(name)) == digest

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
    result = dict(passed=True, sources=len(final), frontendOnlyFinalChanges=sorted(changed),
                  currentArtifacts=len(native_artifacts) + len(final_frontend), allInitialAndFinalArtifacts=len(artifacts),
                  nativeTests=12, frontendSuites=13, ipcRuns=9, panelProfiles=2, panelHolds=holds,
                  rowsPerPanel=3070, valuesAndFinalTailConfirmed=True, inactiveFirstRunConfirmed=True,
                  prematureAckNegativeConfirmed=True, stableRegistrationAndAckRetryConfirmed=True,
                  mixedRegressionCases=14, mixedSamplesExactlyPreserved=112, inputs=inputs, preserved=preserved,
                  analyzerSha256=sha(__file__), helperSha256=sha(Path(__file__).with_name("analyze_instrument_retention.py")),
                  scope="Actual emitted panel adapter in VM, production flow/decoder/buffer and real Core IPC. No manual VS Code visual acceptance. Mixed MCU/FPGA/PLC regression has no active native retention subscription. Cadence/schema closure remains explicit; continuous multi-epoch recording, durable browser storage/budget, old MCU grant admission, future SPI/I2C traffic, subcycle/all-transport, sustained-rate, audio/DMA, public TCG, production promotion and licensing acceptance remain open.")
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({k: v for k, v in result.items() if k not in ("inputs", "preserved")}, indent=2))


if __name__ == "__main__":
    main()
