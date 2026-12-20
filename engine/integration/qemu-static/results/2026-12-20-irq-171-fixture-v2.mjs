// Integrated pacing measurement, not cycle-accuracy or full-system acceptance.
// --qemu-arm <experimental exe> --stm32-image <elf> --saida <json>
// Requires in-process fiber and exact timing (explicit, or --timing default).
import { option, sleep, startCore, root } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { hostname, cpus } from "node:os";
import { fileURLToPath } from "node:url";
import { startHostOwnerMonitor } from "./host-owner-monitor.mjs";

const durationMs = Number(option("duration-ms", "3000"));
const warmupMs = Number(option("warmup-ms", "1000"));
if (!Number.isFinite(durationMs) || durationMs < 2000 || !Number.isFinite(warmupMs) || warmupMs < 500)
  throw new Error("measurement >= 2000 ms and warmup >= 500 ms required");
const timing = option("timing", "exact");
const factors = option("factors", "1,1.5,2,2.5,3").split(",").map(Number);
if (!factors.length || factors.some(f => ![0, 1, 1.5, 2, 2.5, 3].includes(f)) || new Set(factors).size !== factors.length)
  throw new Error("--factors must select distinct fixed factors or 0 (Livre)");
if (process.env.LASECSIMUL_QEMU_INPROC !== "fiber" || !["exact", "default"].includes(timing) ||
    (timing === "default" ? !!process.env.LASECSIMUL_ESP32_TIMING : process.env.LASECSIMUL_ESP32_TIMING !== "exact"))
  throw new Error("in-process fiber and exact timing required; --timing default requires an unset timing environment");
const output = option("saida");
if (!output) throw new Error("--saida required to preserve raw evidence");
const sha = path => createHash("sha256").update(readFileSync(path)).digest("hex");
const qemu = resolve(option("qemu-arm"));
const report = {
  passed: false, scope: "one STM32; dynamic pacing and pause/resume; no event/cycle/audio/DMA/multiple-board acceptance",
  startedAt: new Date().toISOString(), fixtureSha256: sha(fileURLToPath(import.meta.url)), instructionTimingRequested: timing,
  host: { name: hostname(), cpu: cpus()[0]?.model, logicalCpus: cpus().length, platform: process.platform, node: process.version },
  requestedFactors: factors, durationMs, warmupMs, rateToleranceFraction: 0.05,
  environment: Object.fromEntries(Object.entries(process.env).filter(([key]) =>
    key.startsWith("LASECSIMUL_LQEMU_") || ["LASECSIMUL_QEMU_INPROC", "LASECSIMUL_ESP32_TIMING"].includes(key))),
  checks: [], runs: [],
};
const check = (condition, label) => {
  report.checks.push({ label, passed: !!condition });
  if (!condition) throw new Error(label);
};
let session;
let hostMonitor;
try {
  session = await startCore();
  const c = session.client, b = new Stm32Board(c, "stm32f405", 0);
  report.hashes = { core: sha(session.executable), qemu: sha(qemu), dll: sha(join(dirname(qemu), "lqemu-arm.dll")),
    firmware: sha(b.firmware()), adapter: sha(join(root, "mcu-adapters/st-stm32f405/build/win-x64/adapter.dll")) };
  report.firmware = b.firmware();
  const ids = Object.keys(JSON.parse(readFileSync(join(root, "mcu-adapters/st-stm32f405/mcu.lsdevice"), "utf8")).pinMap);
  const chip = await b.part("st.stm32f405", ids);
  b.mcu = chip("").instanceId;
  await c.setSimulationConfig({ targetStepUs: 0, realTimeRate: 1 });
  await c.run({ startPaused: true });
  await b.start();
  check((await c.getSimulationTime()).simulatedNs === 0, "firmware loaded at paused time zero");
  await c.run();
  check(await b.waitFor("[BENCH]", 30000), "guest reached benchmark marker");
  if (option("host-telemetry", "0") === "1" || option("owner-cpu") !== undefined) {
    const owner = [...session.log().matchAll(/\[LQEMU_HOST\] fibra criada[^\n]*thread=(\d+)/g)].at(-1)?.[1];
    check(!!owner, "owner thread identified for optional host observer");
    hostMonitor = await startHostOwnerMonitor(session.pid, Number(owner), option("owner-cpu"), option("host-frequency", "0") === "1");
    report.hostObserver = hostMonitor.metadata;
  }
  if (timing === "default") {
    const logs = String(await c.getMcuLogs(b.mcu));
    report.timingDiagnostic = logs.split(/\r?\n/).find(line => line.includes("timing=exact no-instruction-dilation"));
    check(!!report.timingDiagnostic, "Core default explicitly disables instruction dilation");
  }
  const sample = async () => {
    const start = performance.now();
    const clocks = await c.getSimulationTime();
    const end = performance.now();
    check(Number.isFinite(clocks.simulatedNs) && Number.isFinite(clocks.mcuVirtualNs), "both clock sources available");
    const host = hostMonitor ? await hostMonitor.sample() : undefined;
    return { wallMs: (start + end) / 2, requestMs: end - start, ...clocks, ...(host ? { host } : {}) };
  };
  for (const factor of report.requestedFactors) {
    // Every transition occurs in the same running MCU; no reload hides resets.
    await c.setSimulationConfig({ realTimeRate: factor });
    await sleep(warmupMs);
    const samples = [await sample()];
    const until = performance.now() + durationMs;
    do { await sleep(100); await b.poll(); samples.push(await sample()); } while (performance.now() < until);
    const first = samples[0], last = samples.at(-1), wallMs = last.wallMs - first.wallMs;
    check(samples.every((s, i) => !i || (s.simulatedNs >= samples[i - 1].simulatedNs &&
      s.mcuVirtualNs >= samples[i - 1].mcuVirtualNs)), `${factor}: clocks monotonic`);
    const circuitRate = (last.simulatedNs - first.simulatedNs) / 1e6 / wallMs;
    const mcuRate = (last.mcuVirtualNs - first.mcuVirtualNs) / 1e6 / wallMs;
    const run = { factor, unlimited: factor === 0, samples, wallMs, circuitRate, mcuRate,
      circuitWithinTolerance: factor === 0 ? null : Math.abs(circuitRate / factor - 1) <= report.rateToleranceFraction,
      mcuWithinTolerance: factor === 0 ? null : Math.abs(mcuRate / factor - 1) <= report.rateToleranceFraction };
    report.runs.push(run);
    // A performance shortfall is evidence, not permission to weaken timing.
    console.log(`SPEED ${JSON.stringify({ ...run, samples: samples.length })}`);
    await c.pause();
    const paused = await sample(); await sleep(300); const stillPaused = await sample();
    check(paused.simulatedNs === stillPaused.simulatedNs && paused.mcuVirtualNs === stillPaused.mcuVirtualNs,
      `${factor}: pause preserves both clocks`);
    run.pause = { paused, stillPaused };
    await c.run();
  }
  report.firmwareText = b.text;
  report.fiberConfirmed = session.log().includes("[LQEMU_HOST] fibra criada");
  check(report.fiberConfirmed, "actual in-process owner fiber observed");
  report.measuredFiveFactorsWithinTolerance = [1, 1.5, 2, 2.5, 3].every(factor =>
    report.runs.some(r => r.factor === factor && r.circuitWithinTolerance && r.mcuWithinTolerance));
  await c.pause();
  if (hostMonitor) { report.hostObserverCleanup = await hostMonitor.stop(); hostMonitor = undefined; }
  await c.stopMcuFirmware(b.mcu);
  await c.stopSimulation(20000);
  report.passed = true;
} catch (error) {
  report.error = String(error?.stack ?? error);
  process.exitCode = 1;
} finally {
  if (hostMonitor) { try { report.hostObserverCleanup = await hostMonitor.stop(); } catch (e) { report.hostObserverError = String(e); } }
  if (session) { report.coreLog = session.log(); session.stop(); }
  writeFileSync(output, JSON.stringify(report, null, 2) + "\n");
  console.log(`SYSTEM_SPEED passed=${report.passed} measuredFiveFactorsWithinTolerance=${report.measuredFiveFactorsWithinTolerance}`);
}
