// Teste diferencial com duas placas STM32F405 (docs/85): A roda --imagem-a, B roda --imagem-b, com os fios de A para B de
// --fios (padrão PA2-PA3: o TX da USART2 de A no RX da USART2 de B). Devolve as N primeiras linhas "[V] ..." de B, para
// comparar duas versões do simulador (ou dois modos de sincronizar) linha por linha.
// node stm32-exato2.mjs --imagem-a <elf> --imagem-b <elf> --qemu-arm <exe> [--linhas 5] [--rate 0|1] [--fios PA2-PA3]
// Imprime "EXATO {json}": as linhas de B, o ritmo (x) e o processador do Core e dos QEMUs (% de um núcleo).
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
import { usage } from "../../../scripts/lib/process-usage.mjs";
import { readFileSync } from "node:fs";
import { createHash } from "node:crypto";
import { resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = fileURLToPath(new URL("../../../", import.meta.url));
const s = await startCore(), c = s.client;
let out = { error: "não terminou" };
try {
  const ids = Object.keys(JSON.parse(readFileSync(`${root}mcu-adapters/st-stm32f405/mcu.lsdevice`, "utf8")).pinMap);
  const board = async (index, image) => {
    const b = new Stm32Board(c, "stm32f405", index);
    const chip = await b.part("st.stm32f405", ids);
    b.mcu = chip("").instanceId;
    b.pin = chip;
    b.firmware = () => resolve(image);
    return b;
  };
  const a = await board(0, option("imagem-a")), b = await board(1, option("imagem-b"));
  for (const pair of option("fios", "PA2-PA3").split(",").filter(Boolean)) {
    const [from, to] = pair.split("-");
    await a.wire(a.pin(from), b.pin(to));
  }
  const probed = option("analisador", "");
  if (probed) {
    const analyzer = await a.part("meters.logic_analyzer", ["d0"], { thresholdRising: 1.6, thresholdFalling: 1.6 });
    await a.wire(a.pin(probed), analyzer("d0"));
  }
  const rate = Number(option("rate", "0")), wanted = Number(option("linhas", "5"));
  await c.setSimulationConfig({ targetStepUs: 0, realTimeRate: rate, maxNonLinearIterations: 0, performanceProfiling: false,
    integrationMethod: "automatic", adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1, maximumStepNs: 100000,
    relativeTolerance: 1e-4, absoluteTolerance: 1e-9 });
  // Start paused before the worker's first iteration, not via a later pause IPC.
  await c.run({ startPaused: true });
  const startupNs = (await c.getSimulationTime()).simulatedNs;
  if (startupNs !== 0) throw new Error("deterministic fixture did not start paused at time zero");
  await a.start();
  const afterANs = (await c.getSimulationTime()).simulatedNs;
  await b.start();
  if (afterANs !== startupNs || (await c.getSimulationTime()).simulatedNs !== startupNs)
    throw new Error("clock advanced between the two paused firmware loads");
  await c.run();
  if (!await b.waitFor("[BENCH]", 30000)) throw new Error(`B sem [BENCH]: ${b.text.slice(-200)}`);
  const t0 = performance.now(), n0 = (await c.getSimulationTime()).simulatedNs, u0 = usage(s.pid, "qemu-system");
  const lines = () => [...b.text.matchAll(/\[V\] [^\r\n]*(?=\r?\n)/g)].map((m) => m[0]);
  for (const deadline = Date.now() + 180000; lines().length < wanted && Date.now() < deadline;) {
    await sleep(100);
    await b.poll();
  }
  const t1 = performance.now(), n1 = (await c.getSimulationTime()).simulatedNs, u1 = usage(s.pid, "qemu-system");
  const wall = t1 - t0, pct = (x, z) => Math.round(100 * (z - x) * 1000 / wall);
  out = { lines: lines().slice(0, wanted), startupNs, x: (n1 - n0) / 1e6 / wall, core: pct(u0[0], u1[0]), qemu: pct(u0[1], u1[1]),
    uartMode: process.env.LASECSIMUL_LQEMU_UART ?? "legacy", observer: probed,
    adapterSha256: createHash("sha256").update(readFileSync(`${root}mcu-adapters/st-stm32f405/build/win-x64/adapter.dll`)).digest("hex"),
    fiberConfirmed: process.env.LASECSIMUL_LQEMU_TRACE === "1" ? s.log().includes("[LQEMU_HOST] fibra criada") : null };
  const logsA = String(await c.getMcuLogs(a.mcu)), logsB = String(await c.getMcuLogs(b.mcu));
  out.rationalClockConfirmed = process.env.LASECSIMUL_LQEMU_CLOCK === "rational"
    ? logsA.includes("[LQEMU] clock=rational-ps") && logsB.includes("[LQEMU] clock=rational-ps") : null;
  const holdsOf = (logs) => logs.split(/\r?\n/).filter((l) => l.includes("[RT] holds")).slice(-1)[0];
  const holds = holdsOf(logsB), holdsA = holdsOf(logsA);
  if (holds) out.holds = holds.replace(/^.*\[RT\] holds in /, "");
  if (holdsA) out.holdsA = holdsA.replace(/^.*\[RT\] holds in /, "");
} catch (error) {
  out = { error: String(error?.message ?? error) };
} finally {
  console.log(`EXATO ${JSON.stringify(out)}`);
  s.stop();
}
