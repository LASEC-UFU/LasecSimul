"""Verify complete real MCU/FPGA/PLC instrument traces across pacing and retention.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import struct
import zipfile
from analyze_instrument_retention import frozen, load, sha, text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("sources", "baseline", "retained", "prior-baseline", "prior-retained", "prior-stop", "previous-js", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    inputs = {}

    def bind(path):
        path = Path(path)
        inputs[str(path)] = sha(path)
        return path

    current = frozen(args.sources)
    for name, digest in current.items():
        assert sha(name) == digest, name
    histories = {}
    for label in ("first", "second", "third", "fourth", "fifth"):
        folder = args.sources.parent / ("mixed-native-" + label)
        histories[label] = frozen(folder)
        bind(folder / "sources.json")
        bind(folder / "sources.zip")
        assert set(histories[label]) == set(current)
    for a, b in (("first", "second"), ("second", "third"), ("third", "fourth")):
        assert {p for p in current if histories[a][p] != histories[b][p]} == {
            "core/test/core/fpga/NativeInstrumentCapture.hpp"}
    assert {p for p in current if histories["fourth"][p] != current[p]} == {
        "core/src/components/meters/LogicAnalyzer.hpp", "core/src/components/meters/Oscope.hpp",
        "core/src/session/SimulationSession.cpp", "core/src/session/SimulationSession.hpp",
        "core/test/simulide_sources_meters_test.cpp", "extension/src/ipc/instrumentHistory.realCore.test.ts",
    }

    def verify_test_index(path, count):
        rows = load(bind(path))
        assert len(rows) == count
        for row in rows:
            assert row["exit"] == 0 and sha(bind(row["log"])) == row["sha256"]
        return rows

    native = load(bind(args.sources / "native-ctest.json"))
    assert native["exit"] == 0 and sha(bind(native["log"])) == native["sha256"]
    assert "100% tests passed out of 12" in text(native["log"])
    assert "FALHOU:" not in text(native["log"]) and "PULADO:" not in text(native["log"])
    ipc = verify_test_index(args.sources / "ipc-tests.json", 9)
    assert {(r["test"], r["profile"]) for r in ipc} == {
        (t, p) for t in ("instrumentHistory", "electricalPanelRetention", "electricalHistoryFlow", "instrumentRetention")
        for p in ("desktop", "shared-host")
    } | {("scopeSeries", "desktop")}
    native_binaries = load(bind(args.sources / "native-binaries.json"))
    frontend = load(bind(args.sources / "frontend-binaries.json"))
    previous_frontend = load(bind(args.previous_js / "frontend-binaries.json"))
    for manifest in (native_binaries, frontend, previous_frontend):
        for name, digest in manifest.items():
            assert sha(name) == digest
    current_js = {Path(p).relative_to(args.sources).as_posix(): h for p, h in frontend.items()}
    previous_js = {Path(p).relative_to(args.previous_js).as_posix(): h for p, h in previous_frontend.items()}
    assert set(current_js) == set(previous_js)
    assert {p for p in current_js if current_js[p] != previous_js[p]} == {
        "extension/out-test/src/ipc/instrumentHistory.realCore.test.js"}
    verify_test_index(args.previous_js / "frontend-tests.json", 13)
    negative = load(bind(args.sources / "coarse-prior-core-negative.json"))
    assert negative["exit"] == 1 and sha(bind(negative["core"])) == negative["coreSha256"]
    assert sha(bind(negative["log"])) == negative["sha256"]
    assert "-   1000" in text(negative["log"]) and "-   4000" in text(negative["log"])

    def report(path, expected_mode, full):
        value = load(bind(path))
        assert value["passed"] and value["nativeCaptureMode"] == expected_mode
        assert value["onlyOne"] == (not full)
        assert not value["consumerFence"]
        archive = bind(value["sourceArchive"])
        assert sha(archive) == value["sourceArchiveSha256"]
        with zipfile.ZipFile(archive) as z:
            for name, digest in value["sourceBindings"].items():
                assert hashlib.sha256(z.read(name)).hexdigest() == digest
                assert (current if full else histories["fourth"])[name] == digest
        for name, digest in value["binaries"].items():
            assert sha(bind(name)) == digest
        for run in value["runs"]:
            assert run["passed"] and run["returncode"] == 0
            assert run["fiberLifecycleConfirmed"] and run["clockConfirmed"]
            for name, digest in run["captureFiles"].items():
                assert sha(bind(name)) == digest
        return value

    baseline = report(args.baseline, "baseline", True)
    retained = report(args.retained, "retained", True)
    assert baseline["sourceBindings"] == retained["sourceBindings"]
    assert baseline["binaryOrigins"] == retained["binaryOrigins"]
    assert baseline["firmwareSha256"] == retained["firmwareSha256"]
    choices = {(clock, factor, dynamic) for clock in ("legacy", "rational")
               for factor, dynamic in [(1, False), (1.5, False), (2, False), (2.5, False), (3, False), (0, False), (1, True)]}
    reference = None
    holds = []
    for matrix, mode in ((baseline, "baseline"), (retained, "retained")):
        assert len(matrix["runs"]) == 14
        assert {(r["clock"], r["factor"], r["dynamic"]) for r in matrix["runs"]} == choices
        for run in matrix["runs"]:
            traces = run["nativeTraces"]
            assert set(traces) == {"analog", "logic"}
            files = {Path(p).name: Path(p) for p in run["captureFiles"]}
            waves = {kind: files[kind + ".bin"].read_bytes() for kind in traces}
            assert len(waves["analog"]) == 8051 * 40 and len(waves["logic"]) == 8051 * 16
            assert reference is None or waves == reference, "history changed with pacing, clock or retention"
            if reference is None:
                reference = waves
            for kind, stride in (("analog", 40), ("logic", 16)):
                assert traces[kind] == dict(rows=8051, first=0, last=805000000,
                                           sha256=hashlib.sha256(waves[kind]).hexdigest())
                assert files[kind + "-before-stop.state"].read_bytes() == files[kind + "-after-stop.state"].read_bytes()
            if mode == "retained":
                assert waves["logic"] == files["logic-slow.bin"].read_bytes()
                assert [h["t"] for h in run["nativeHolds"]] == [i * 102300000 for i in range(1, 8)]
                for i, hold in enumerate(run["nativeHolds"], 1):
                    assert hold["guest"] <= hold["t"] and hold["grant"] <= hold["t"]
                    assert hold["fast"] == hold["slow"] == i * 1023
                    holds.append(hold)
            else:
                assert not run["nativeHolds"]
    for a, b in zip(baseline["runs"], retained["runs"]):
        assert a["samples"] == b["samples"]

    # Independent fixture oracle: external 10 Hz clock, VHDL counter,
    # native PLC's sixth 100 ms scan, MCU echo and combinational FPGA ACK.
    for i in range(8051):
        analog = struct.unpack_from("<Q4d", reference["analog"], i * 40)
        digital = struct.unpack_from("<Q8B", reference["logic"], i * 16)
        timestamp = i * 100000
        assert analog[0] == digital[0] == timestamp
        bits = digital[1:]
        assert all(bit in (0, 1) for bit in bits)
        assert sum(bits[b] << b for b in range(4)) == ((timestamp + 50000000) // 100000000) % 16
        assert bits[7] == (timestamp // 50000000) % 2
        assert bits[5] == int(timestamp >= 600000000)
        assert bits[4] == bits[6]
        if timestamp < 600000000:
            assert bits[4] == 0
        if timestamp >= 605000000:
            assert bits[4] == 1
        for actual, expected in zip(analog[1:], (bits[4]*3.3, bits[5]*5.0, bits[6]*3.3, bits[0]*3.3)):
            assert math.isfinite(actual) and abs(actual - expected) <= 1e-6

    prior_a = report(args.prior_baseline, "baseline", False)
    prior_b = report(args.prior_retained, "retained", False)
    assert prior_a["sourceBindings"] == prior_b["sourceBindings"]
    old_traces = []
    for value in (prior_a, prior_b):
        files = {Path(p).name: Path(p) for p in value["runs"][0]["captureFiles"]}
        old_traces.append(files["logic.bin"].read_bytes())
        assert files["analog.bin"].read_bytes() == reference["analog"]
    assert [len(p)//16 for p in old_traces] == [7399, 7405] and old_traces[0] != old_traces[1]
    maps = [{struct.unpack_from("<Q", raw, n)[0]: raw[n+8:n+16] for n in range(0, len(raw), 16)} for raw in old_traces]
    assert all(maps[0][t] == maps[1][t] for t in set(maps[0]) & set(maps[1]))

    stop = load(bind(args.prior_stop))
    assert not stop["passed"] and "Stop changed final native sample bytes" in stop["failure"]
    assert all(histories["second"][name] == digest for name, digest in stop["sourceBindings"].items())
    assert sha(bind(stop["sourceArchive"])) == stop["sourceArchiveSha256"]
    for name, digest in stop["runs"][0]["captureFiles"].items():
        assert sha(bind(name)) == digest
    for name, digest in stop["binaries"].items():
        assert sha(bind(name)) == digest
    files = {Path(p).name: bind(p) for p in stop["runs"][0]["captureFiles"]}
    before, after = (files[p].read_bytes() for p in ("analog-before-stop.state", "analog-after-stop.state"))
    na, nb = struct.unpack_from("<I", before, 32)[0], struct.unpack_from("<I", after, 32)[0]
    assert (na, nb) == (8050, 8051)
    assert all(before[36+ch*na*16:36+(ch+1)*na*16] == after[36+ch*nb*16:36+ch*nb*16+na*16] for ch in range(4))

    q = args.sources.parent
    preserved = {
        "engine/integration/qemu-static/results/2026-12-19-host-audio-full.json": "4ec46b3c1bf85cc80193c912c122ebcd429038f72d52824c023b0ee9499dbf9a",
        "engine/build/audit/p5-host-audio-inventory.json": "1e020d03ee3cb1e5eb4e345e1aac33d0b4a329c1e2b1f0723fef6ac0a5bdbe56",
        str(q / "out-module/qemu-system-arm.exe"): "a54fd1f037582827a1270d430f227badc2e613e27af9a8ea89a417f05f9def58",
        str(q / "out-module/lqemu-arm.dll"): "65242389c7bf77b16147864f2421512f52003da7c8fdbb382b383d316b9191c6",
        "core/build/Release/lasecsimul-core.exe": "d6c82feb51659cd42ea49532f7b92b23f4b6befdcce0a7c3c6ec62a885f5f0a0",
    }
    for name, digest in preserved.items():
        assert sha(bind(name)) == digest
    result = dict(passed=True, sources=len(current), cases=28, holds=len(holds), rowsPerInstrument=8051,
                  exactInstrumentRowsCompared=28*2*8051, duplicateReaderRows=14*8051,
                  allClocksRatesAndRetentionByteIdentical=True, independentClockCounterPlcEchoOracle=True,
                  priorLogicRows=[7399,7405], coarsePriorCoreNegativeConfirmed=True,
                  stopReferenceReadBeforeFinalPublicationConfirmed=True, nativeTests=12, ipcRuns=9,
                  unchangedFrontendSuitesReused=13, currentArtifacts=len(native_binaries)+len(frontend),
                  inputs=inputs, preserved=preserved, analyzerSha256=sha(__file__),
                  helperSha256=sha(Path(__file__).with_name("analyze_instrument_retention.py")),
                  scope="Real private ARM MCU/DLL fiber, FPGA/GHDL, PLC and native analog/digital history retention; direct C++ consumers. Panel/Webview IPC checked separately. Initial subscriptions precede execution; 100 us cadence, VNEXT_B transport. No general late MCU-grant admission, future SPI/I2C capture, subcycle/all-device, sustained-rate, durable browser storage, multi-epoch/hot-removal, audio/DMA, public TCG, production promotion or licensing acceptance.")
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({k:v for k,v in result.items() if k not in ("inputs","preserved")}, indent=2))


if __name__ == "__main__":
    main()
