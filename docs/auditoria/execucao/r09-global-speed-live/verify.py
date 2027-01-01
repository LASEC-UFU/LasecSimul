"""Verify the live global-speed matrix and write its reproducibility manifest."""
import hashlib
import json
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parent
LOGS = [f"factor-{rate}.log" for rate in ("1", "1_5", "2", "2_5", "3", "0")]
LOGS += ["dynamic-speed-switch.log", "factor-1.00x-idle-horizon.log",
         "fpga-plc-matrix-ctest.log", "audio-capture-matrix.log",
         "scope-series-real-core.log"]
TIMES = [105_000_001 + index * 100_000_000 for index in range(8)]
ROW = re.compile(
    r"^MCU_MIXED_SAMPLE rate=([0-9.]+) dynamic=(\d) mixed=1 t=(\d+) "
    r"count=(\d+) comb=(\d) scan=(\d+) plc=(\d) ack=(\d) mcu=(\d)$")
AUDIO = re.compile(
    r"audioCapture epoch=(\d+) rate=(\d+) rows=(\d+) "
    r"hash=([0-9a-f]{64}) holds=(\d+) sealed=1 generations=fresh")
REQUEST = re.compile(r"AUDIO_REQUEST factor=([0-9.]+) sampleRateHz=(\d+)")


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def text(path):
    raw = path.read_bytes()
    encoding = "utf-16" if b"\0" in raw[:64] else "utf-8"
    return raw.decode(encoding, errors="replace")


def main():
    bodies = {name: text(ROOT / name) for name in LOGS}
    runs = {}
    for name, body in bodies.items():
        rows = [ROW.match(line).groups() for line in body.splitlines() if ROW.match(line)]
        if name.startswith("factor-") and name != "factor-1.00x-idle-horizon.log":
            assert len(rows) == 8, (name, len(rows))
            assert [int(row[2]) for row in rows] == TIMES, name
            assert all(row[4] == "1" and row[6] == row[7] == row[8] for row in rows), name
            assert "MCU_MIXED_DONE" in body, name
            runs[name] = {"samples": 8, "timestampsNs": TIMES, "mcuPlcFpgaAgreement": True}
        elif name == "dynamic-speed-switch.log":
            assert len(rows) == 8 and [int(row[2]) for row in rows] == TIMES
            assert "MCU_MIXED_DONE" in body
            runs[name] = {"samples": 8, "timestampsNs": TIMES,
                          "rateSequenceAfterSamples": [1.5, 2, 2.5, 3, 0, 1.5, 1]}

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
             pathlib.Path("core/src/simulation/Scheduler.cpp"),
             pathlib.Path("core/src/simulation/Scheduler.hpp"),
             ROOT / "verify.py", ROOT / "run_audio_matrix.py"]
    paths = [path.resolve() for path in paths]
    inputs = {str(path): digest(path) for path in paths}
    inputs.update({str(ROOT / name): digest(ROOT / name) for name in LOGS})
    report = {
        "schema": 1, "passed": True,
        "scope": "Real GHDL FPGA + PLC and checked STM32F411 + FPGA + PLC, plus audio capture at 44.1/48 kHz. Not an achieved-throughput benchmark or GUI-rendering acceptance.",
        "clock": "rational ps; configured device clocks and exact virtual event timestamps preserved",
        "factors": [1, 1.5, 2, 2.5, 3, 0], "checkedF411FpgaPlc": runs,
        "fpgaPlcPureMatrix": "CTest passed: 1x reference, 1.5x/2x/2.5x/3x/Livre equality and dynamic switch",
        "audio": {"runs": 24, "sampleRatesHz": [44_100, 48_000], "rowsPerEpoch": {"44100": 11_026, "48000": 12_001},
                  "sha256ByRate": hashes, "sameHashAcrossAllFactors": True, "backpressureObserved": True},
        "attainedRateMeasured": False, "logs": LOGS, "inputsSha256": inputs,
        "commands": [
            "cmake --build core/build --config Release --target fpga_component_real_ghdl_test audio_capture_test --parallel 4",
            "ctest --test-dir core/build -C Release -R ^fpga_component_real_ghdl$ -V",
            "fpga_component_real_ghdl_test with checked F411/PLC/GHDL at each factor, LQEMU_CLOCK=rational, LQEMU_IDLE_HORIZON=1, LQEMU_SKIP_EMPTY_PUMP=0",
            "py -3 docs/auditoria/execucao/r09-global-speed-live/run_audio_matrix.py"]}
    (ROOT / "manifest.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Verified {len(runs)} checked F411/FPGA/PLC runs and {len(audio)} audio epochs.")


if __name__ == "__main__":
    main()
