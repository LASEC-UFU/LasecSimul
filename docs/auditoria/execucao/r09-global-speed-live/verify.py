"""Verify the live global-speed matrix and write its reproducibility manifest."""
import hashlib
import json
import pathlib
import re
import statistics

ROOT = pathlib.Path(__file__).resolve().parent
LOGS = [f"factor-{rate}.log" for rate in ("1", "1_5", "2", "2_5", "3", "0")]
LOGS += ["dynamic-speed-switch.log", "factor-1.00x-idle-horizon.log",
         "fpga-plc-matrix-ctest.log", "audio-capture-matrix.log",
         "scope-series-real-core.log", "scope-render-speed.json"]
FACTOR_LABELS = (("1", 1.0), ("1_5", 1.5), ("2", 2.0),
                 ("2_5", 2.5), ("3", 3.0), ("0", 0.0))
THROUGHPUT_LOGS = [f"throughput-r{round_index}-factor-{label}.log"
                   for round_index in range(3) for label, _ in FACTOR_LABELS]
THROUGHPUT_LOGS += [f"throughput-r{round_index}-dynamic.log" for round_index in range(3)]
LOGS += THROUGHPUT_LOGS
TIMES = [105_000_001 + index * 100_000_000 for index in range(8)]
ROW = re.compile(
    r"^MCU_MIXED_SAMPLE rate=([0-9.]+) dynamic=(\d) mixed=1 t=(\d+) "
    r"count=(\d+) comb=(\d) scan=(\d+) plc=(\d) ack=(\d) mcu=(\d)$")
AUDIO = re.compile(
    r"audioCapture epoch=(\d+) rate=(\d+) rows=(\d+) "
    r"hash=([0-9a-f]{64}) holds=(\d+) sealed=1 generations=fresh")
REQUEST = re.compile(r"AUDIO_REQUEST factor=([0-9.]+) sampleRateHz=(\d+)")
THROUGHPUT = re.compile(
    r"^MCU_MIXED_THROUGHPUT requested=([0-9.]+) dynamic=(\d) "
    r"virtualNs=(\d+) activeWallNs=(\d+) achievedFactor=([0-9.]+)$")


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def text(path):
    raw = path.read_bytes()
    encoding = "utf-16" if b"\0" in raw[:64] else "utf-8"
    return raw.decode(encoding, errors="replace")


def main():
    bodies = {name: text(ROOT / name) for name in LOGS}
    runs = {}
    throughput = {}
    for name, body in bodies.items():
        rows = [ROW.match(line).groups() for line in body.splitlines() if ROW.match(line)]
        if name.startswith("factor-") and name != "factor-1.00x-idle-horizon.log":
            assert len(rows) == 8, (name, len(rows))
            assert [int(row[2]) for row in rows] == TIMES, name
            assert all(row[4] == "1" and row[6] == row[7] == row[8] for row in rows), name
            assert "MCU_MIXED_DONE" in body, name
            measured = [THROUGHPUT.fullmatch(line) for line in body.splitlines()
                        if line.startswith("MCU_MIXED_THROUGHPUT ")]
            assert len(measured) == 1, (name, "throughput receipt missing")
            requested, dynamic, virtual_ns, wall_ns, achieved = measured[0].groups()
            assert dynamic == "0" and int(virtual_ns) == 600_000_000 and int(wall_ns) > 0
            expected = {"factor-1.log": 1.0, "factor-1_5.log": 1.5, "factor-2.log": 2.0,
                        "factor-2_5.log": 2.5, "factor-3.log": 3.0, "factor-0.log": 0.0}[name]
            assert float(requested) == expected
            assert abs(float(achieved) - 600_000_000 / int(wall_ns)) < 1e-8
            throughput[name] = {"requestedFactor": float(requested),
                                "virtualNs": int(virtual_ns), "activeWallNs": int(wall_ns),
                                "achievedFactor": float(achieved)}
            runs[name] = {"samples": 8, "timestampsNs": TIMES, "mcuPlcFpgaAgreement": True,
                          "throughput": throughput[name]}
        elif name == "dynamic-speed-switch.log":
            assert len(rows) == 8 and [int(row[2]) for row in rows] == TIMES
            assert "MCU_MIXED_DONE" in body
            runs[name] = {"samples": 8, "timestampsNs": TIMES,
                          "rateSequenceAfterSamples": [1.5, 2, 2.5, 3, 0, 1.5, 1]}
            measured = [THROUGHPUT.fullmatch(line) for line in body.splitlines()
                        if line.startswith("MCU_MIXED_THROUGHPUT ")]
            assert len(measured) == 1
            requested, dynamic, virtual_ns, wall_ns, achieved = measured[0].groups()
            assert dynamic == "1" and requested == "1.00" and int(virtual_ns) == 600_000_000 and int(wall_ns) > 0
            assert abs(float(achieved) - 600_000_000 / int(wall_ns)) < 1e-8
            throughput[name] = {"requestedFactor": float(requested), "dynamic": True,
                                "virtualNs": int(virtual_ns), "activeWallNs": int(wall_ns),
                                "achievedFactor": float(achieved)}

    audio = []
    requested = None
    for line in bodies["audio-capture-matrix.log"].splitlines():
        request = REQUEST.fullmatch(line)
        if request:
            requested = {"factor": float(request[1]), "sampleRateHz": int(request[2])}
            continue
        match = AUDIO.fullmatch(line)
        if not line.strip():
            continue
        assert match and requested, line
        epoch, hz, rows, checksum, holds = match.groups()
        audio.append({"epoch": int(epoch), "sampleRateHz": int(hz), "rows": int(rows),
                      "sha256": checksum, "backpressureHolds": int(holds),
                      "requestedFactor": requested["factor"]})
    assert len(audio) == 24 and all(row["backpressureHolds"] > 0 for row in audio)
    hashes = {}
    for hz, rows in ((44_100, 11_026), (48_000, 12_001)):
        matching = [row for row in audio if row["sampleRateHz"] == hz]
        assert len(matching) == 12 and {row["rows"] for row in matching} == {rows}
        assert [(row["requestedFactor"], row["epoch"]) for row in matching] == [
            (factor, epoch) for factor in (1, 1.5, 2, 2.5, 3, 0) for epoch in (0, 1)]
        assert len({row["sha256"] for row in matching}) == 1
        hashes[str(hz)] = matching[0]["sha256"]

    ctest = bodies["fpga-plc-matrix-ctest.log"]
    assert "100% tests passed out of 1" in ctest and "PULADO:" not in ctest
    for factor in ("1.00", "1.50", "2.00", "2.50", "3.00", "0.00"):
        assert f"FPGA_PLC_PACING rate={factor}" in ctest
    scope = bodies["scope-series-real-core.log"]
    assert "Scope real Core: PASS (six rates, native IPC, host flow and panel buffer)" in scope
    for factor in ("1", "1.5", "2", "2.5", "3", "0"):
        assert f"SCOPE_FLOW rate={factor} samples=15 held=1 pause=1 retry=1 restart=1 events=1" in scope

    rendered = json.loads(bodies["scope-render-speed.json"])
    trial = json.loads((ROOT / "scope-chart-path-trial.json").read_text(encoding="utf-8"))
    assert rendered["passed"] and rendered["renderer"] == "Scope webview + XYChart in Chromium"
    assert rendered["sampleCountPerRun"] == 100_000 and rendered["batchCountPerRun"] == 20
    assert len(rendered["rates"]) == 18 and rendered["repetitionsPerFactor"] == 3
    for rate in (1, 1.5, 2, 2.5, 3, 0):
        matching = [row for row in rendered["rates"] if row["requestedFactor"] == rate]
        assert len(matching) == 3
        for row in matching:
            assert row["inputSampleHz"] == 100_000 and row["acknowledged"] == 20
            assert row["lastAck"] == 100_000 and row["pathCommands"] >= 500
            assert 0 <= row["renderLatencyMs"] < 100 and row["achievedFactor"] > 0
    assert trial["passed"] and trial["baselineCommit"] == "7441c3a44"
    for factor, baseline in trial["baselineMedianByFactor"].items():
        candidate = trial["candidateMedianByFactor"][factor]
        assert abs(trial["ratioCandidateOverBaseline"][factor] - candidate / baseline) < 1e-9

    replicated = []
    for name in THROUGHPUT_LOGS:
        body = bodies[name]
        assert "MCU_MIXED_DONE" in body and len([row for row in body.splitlines() if ROW.match(row)]) == 8
        measured = [THROUGHPUT.fullmatch(line) for line in body.splitlines()
                    if line.startswith("MCU_MIXED_THROUGHPUT ")]
        assert len(measured) == 1
        requested, dynamic, virtual_ns, wall_ns, achieved = measured[0].groups()
        assert int(virtual_ns) == 600_000_000 and int(wall_ns) > 0
        assert abs(float(achieved) - 600_000_000 / int(wall_ns)) < 1e-8
        if "-dynamic.log" in name:
            assert requested == "1.00" and dynamic == "1"
            factor = "dynamic"
        else:
            factor = name.rsplit("factor-", 1)[1][:-4]
            expected = dict((label, rate) for label, rate in FACTOR_LABELS)[factor]
            assert float(requested) == expected and dynamic == "0"
        replicated.append({"log": name, "round": int(name.split("-r", 1)[1].split("-", 1)[0]),
                           "factor": factor, "requestedFactor": float(requested),
                           "activeWallNs": int(wall_ns), "achievedFactor": float(achieved)})
    median_by_factor = {}
    range_by_factor = {}
    for label, rate in FACTOR_LABELS:
        values = [row["achievedFactor"] for row in replicated if row["factor"] == label]
        assert len(values) == 3
        median_by_factor[str(rate)] = statistics.median(values)
        range_by_factor[str(rate)] = {"min": min(values), "max": max(values)}
    dynamic_values = [row["achievedFactor"] for row in replicated if row["factor"] == "dynamic"]
    assert len(dynamic_values) == 3
    replicated_fixed = [row for row in replicated if row["factor"] != "dynamic"]
    replicated_dynamic = [row for row in replicated if row["factor"] == "dynamic"]

    paths = [ROOT / "f411.elf", ROOT / "stm32f411ce.lqchip",
             pathlib.Path("core/build/Release/fpga_component_real_ghdl_test.exe"),
             pathlib.Path("core/build/Release/audio_capture_test.exe"),
             pathlib.Path("core/build/Release/core_bootstrap_test.exe"),
             pathlib.Path("build/lqemu-dev/f411-main-v9-1bfd9b845683-3170c07b/lqemu-cpu-arm.dll"),
             pathlib.Path("C:/SourceCode/tools/msys64/ucrt64/bin/ghdl.exe"),
             pathlib.Path("fpga/ghdl-vpi/build/win-x64/lasecsimul_vpi.dll"),
             pathlib.Path("core/build/Release/plc_worker_driver_hello.exe"),
             pathlib.Path("core/test/core/fpga/FpgaComponentRealGhdlTest.cpp"),
             pathlib.Path("core/test/core/session/AudioCaptureTest.cpp"),
             ROOT / "scope-render-speed.json",
             ROOT / "scope-chart-path-trial.json",
             pathlib.Path("extension/test/e2e/scope-render-speed.cjs"),
             pathlib.Path("extension/src/ui/webview/scope/main.ts"),
             pathlib.Path("extension/src/ui/webview/scope/ScopeSeriesBuffer.ts"),
             pathlib.Path("extension/src/ui/webview/lab/ui/chart.ts"),
             pathlib.Path("core/src/simulation/Scheduler.cpp"),
             pathlib.Path("core/src/simulation/Scheduler.hpp"),
             ROOT / "verify.py", ROOT / "run_audio_matrix.py"]
    paths = [path.resolve() for path in paths]
    inputs = {str(path): digest(path) for path in paths}
    inputs.update({str(ROOT / name): digest(ROOT / name) for name in LOGS})
    report = {
        "schema": 1, "passed": True,
        "scope": "Real GHDL FPGA + PLC and checked STM32F411 + FPGA + PLC, audio capture at 44.1/48 kHz, and short mixed achieved-throughput windows. Not GUI-rendering or long-duration throughput acceptance.",
        "clock": "rational ps; configured device clocks and exact virtual event timestamps preserved",
        "factors": [1, 1.5, 2, 2.5, 3, 0], "checkedF411FpgaPlc": runs,
        "fpgaPlcPureMatrix": "CTest passed: 1x reference, 1.5x/2x/2.5x/3x/Livre equality and dynamic switch",
        "audio": {"runs": 24, "sampleRatesHz": [44_100, 48_000], "rowsPerEpoch": {"44100": 11_026, "48000": 12_001},
                  "sha256ByRate": hashes, "sameHashAcrossAllFactors": True, "backpressureObserved": True},
        "achievedRate": {
            "scope": "checked F411 + real FPGA/GHDL + PLC; two active 300 ms virtual windows, excluding the fixture's intentional pause",
            "initialFixedFactorRuns": [throughput[f"factor-{rate}.log"] for rate in ("1", "1_5", "2", "2_5", "3", "0")],
            "medianFixedFactor": statistics.median(row["achievedFactor"] for row in replicated_fixed),
            "dynamicRun": throughput["dynamic-speed-switch.log"],
            "replicatedFixedFactorRuns": replicated_fixed,
            "medianByRequestedFactor": median_by_factor,
            "rangeByRequestedFactor": range_by_factor,
            "dynamicReplicateRuns": replicated_dynamic,
            "dynamicReplicates": dynamic_values,
            "dynamicMedian": statistics.median(dynamic_values),
            "scopeWebviewRenderingMeasured": True,
            "fullVsCodeRenderingMeasured": False,
        },
        "scopeRendering": {"renderer": rendered["renderer"],
                           "sampleCountPerRun": rendered["sampleCountPerRun"],
                           "sampleRateHz": rendered["sampleRateHz"],
                           "repetitionsPerFactor": rendered["repetitionsPerFactor"],
                           "medianByFactor": rendered["medianByFactor"],
                           "maxRenderLatencyMs": max(row["renderLatencyMs"] for row in rendered["rates"]),
                           "allSamplesReceivedAndRendered": True,
                           "fullVsCodeRenderingMeasured": False,
                           "sharedChartPathTrial": trial},
        "logs": LOGS, "inputsSha256": inputs,
        "commands": [
            "cmake --build core/build --config Release --target fpga_component_real_ghdl_test audio_capture_test --parallel 4",
            "ctest --test-dir core/build -C Release -R ^fpga_component_real_ghdl$ -V",
            "fpga_component_real_ghdl_test with checked F411/PLC/GHDL at each factor, LQEMU_CLOCK=rational, LQEMU_IDLE_HORIZON=1, LQEMU_SKIP_EMPTY_PUMP=0",
            "py -3 docs/auditoria/execucao/r09-global-speed-live/run_audio_matrix.py"]}
    (ROOT / "manifest.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Verified {len(runs)} checked F411/FPGA/PLC runs and {len(audio)} audio epochs.")


if __name__ == "__main__":
    main()
