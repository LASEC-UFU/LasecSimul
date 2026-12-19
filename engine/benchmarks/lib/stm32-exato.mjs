// Teste diferencial do STM32F405 (docs/85): roda um firmware que imprime "[V] ..." com o que o chip viu (os instantes em ciclos)
// e devolve as N primeiras linhas, para comparar duas versões do simulador linha por linha.
// node stm32-exato.mjs --stm32-image <elf> --qemu-arm <exe> [--linhas 6] [--rate 0|1] [--usage 0|1] [--fios PA2-PA3,...] [--analisador PA2]
// Imprime "EXATO {json}": as linhas, o ritmo (x) e o processador do Core e do QEMU (% de um núcleo).
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
import { usage } from "../../../scripts/lib/process-usage.mjs";
import { readFileSync } from "node:fs";
import { createHash } from "node:crypto";
import { fileURLToPath } from "node:url";

const root = fileURLToPath(new URL("../../../", import.meta.url));
const s = await startCore(), c = s.client, b = new Stm32Board(c, "stm32f405", 0);
let out = { error: "não terminou" };
try {
  const ids = Object.keys(JSON.parse(readFileSync(`${root}mcu-adapters/st-stm32f405/mcu.lsdevice`, "utf8")).pinMap);
  const chip = await b.part("st.stm32f405", ids);
  b.mcu = chip("").instanceId;
  b.pin = chip;
  for (const pair of option("fios", "PA2-PA3").split(",").filter(Boolean)) {
    const [from, to] = pair.split("-");
    await b.wire(chip(from), chip(to));
  }
  const probed = option("analisador", "");
  if (probed) {
    const analyzer = await b.part("meters.logic_analyzer", ["d0"], { thresholdRising: 1.6, thresholdFalling: 1.6 });
    await b.wire(chip(probed), analyzer("d0"));
  }
  const rate = Number(option("rate", "0")), wanted = Number(option("linhas", "6"));
  await c.setSimulationConfig({ targetStepUs: 0, realTimeRate: rate, maxNonLinearIterations: 0, performanceProfiling: false,
    integrationMethod: "automatic", adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1, maximumStepNs: 100000,
    relativeTolerance: 1e-4, absoluteTolerance: 1e-9 });
  await c.run({ startPaused: true });
  const startupNs = (await c.getSimulationTime()).simulatedNs;
  if (startupNs !== 0) throw new Error("deterministic fixture did not start paused at time zero");
  await b.start();
  if ((await c.getSimulationTime()).simulatedNs !== startupNs) throw new Error("clock advanced during paused firmware load");
  await c.run();
  if (!await b.waitFor("[BENCH]", 30000)) throw new Error(`sem [BENCH]: ${b.text.slice(-200)}`);
  // CPU sampling starts a synchronous process on Windows. Functional capture
  // can disable it so this metadata collection cannot stall UART draining.
  const measureUsage = option("usage", "1") !== "0";
  const sampleUsage = () => measureUsage ? usage(s.pid, "qemu-system") : [NaN, NaN];
  const t0 = performance.now(), n0 = (await c.getSimulationTime()).simulatedNs, u0 = sampleUsage();
  const lines = () => [...b.text.matchAll(/\[V\] [^\r\n]*(?=\r?\n)/g)].map((m) => m[0]);
  for (const deadline = Date.now() + 120000; lines().length < wanted && Date.now() < deadline;) {
    await sleep(100);
    await b.poll();
  }
  const t1 = performance.now(), n1 = (await c.getSimulationTime()).simulatedNs, u1 = sampleUsage();
  const wall = t1 - t0, pct = (a, z) => Math.round(100 * (z - a) * 1000 / wall);
  out = { lines: lines().slice(0, wanted), startupNs, x: (n1 - n0) / 1e6 / wall, core: pct(u0[0], u1[0]), qemu: pct(u0[1], u1[1]),
    coreSha256: createHash("sha256").update(readFileSync(s.executable)).digest("hex"),
    cpuUsageMeasured: measureUsage, uartMode: process.env.LASECSIMUL_LQEMU_UART ?? "legacy", observer: probed,
    adapterSha256: createHash("sha256").update(readFileSync(`${root}mcu-adapters/st-stm32f405/build/win-x64/adapter.dll`)).digest("hex"),
    fiberConfirmed: process.env.LASECSIMUL_LQEMU_TRACE === "1" ? s.log().includes("[LQEMU_HOST] fibra criada") : null };
  // com LASECSIMUL_LOCKSTEP_TRACE=1: as paradas por segundo e o motivo, do QEMU
  const mcuLogs = String(await c.getMcuLogs(b.mcu));
  out.rationalClockConfirmed = process.env.LASECSIMUL_LQEMU_CLOCK === "rational" ? mcuLogs.includes("[LQEMU] clock=rational-ps") : null;
  const holds = mcuLogs.split(/\r?\n/).filter((l) => l.includes("[RT] holds")).slice(-1)[0];
  if (holds) out.holds = holds.replace(/^.*\[RT\] holds in /, "");
  if (process.env.LASECSIMUL_UART_MONITOR_TRACE === "1") {
    const readSamples = () => [...s.log().matchAll(/\[UART_MONITOR\] region=(\d+) tx=1 dropped=(\d+) bytes=(\d+)/g)]
      .map((m) => ({ region: Number(m[1]), dropped: Number(m[2]), bytes: Number(m[3]) }));
    let samples = readSamples();
    // IPC and stderr are independent streams. Wait for the trace of the bytes
    // already consumed rather than accepting an earlier zero-drop sample.
    const capturedBytes = Buffer.byteLength(b.text, "latin1");
    for (const deadline = Date.now() + 1000;
      samples.reduce((sum, s) => sum + s.bytes, 0) < capturedBytes && Date.now() < deadline;) {
      await sleep(1); samples = readSamples();
    }
    out.uartMonitor = { samples, dropped: samples.length ? Math.max(...samples.map((s) => s.dropped)) : null };
    if (samples.reduce((sum, s) => sum + s.bytes, 0) < capturedBytes) throw new Error("UART monitor trace incomplete");
  }
} catch (error) {
  out = { ...out, error: String(error?.message ?? error) };
} finally {
  console.log(`EXATO ${JSON.stringify(out)}`);
  s.stop();
}
