#!/usr/bin/env node
// Desempenho de uma carga de firmware nas placas do teste de placa (docs/79): quanto tempo ate' o regime, quantos segundos
// simulados por segundo real, quanto processador e memoria o Core e os QEMUs gastam, e se o fim da simulacao fecha os QEMUs.
//
// Uso: node scripts/measure-mcu-board.mjs --boards stm32f405[,stm32f405...] --stm32-image bench-pwm.elf [--seconds 10]
//      [--rate 1] [--qemu-arm <exe>] [--core <exe>]
// As cargas do STM32 saem de `make bench` em vnext_prototype/guest_stm32_selftest (src/bench.c); cada uma escreve "[BENCH]"
// quando entra no regime. --rate 1 e' o tempo real (o que um aluno ve); 0, o mais rapido que der.
import { option, sleep, startCore } from "./lib/board-session.mjs";
import { STM32_CHIPS, Stm32Board } from "./lib/stm32-board.mjs";
import { usage } from "./lib/process-usage.mjs";

const boards = option("boards", "stm32f405").split(",").filter(Boolean);
const seconds = Number(option("seconds", "10")), rate = Number(option("rate", "1"));
for (const chip of boards) if (!STM32_CHIPS[chip]) throw new Error(`So' placas STM32 por enquanto: ${chip}`);
const missing = Stm32Board.missing();
if (missing) throw new Error(missing);

const session = await startCore();
const { client } = session;
const placed = boards.map((chip, index) => new Stm32Board(client, chip, index));
let failed = false;
try {
  for (const board of placed) await board.build();
  await client.setSimulationConfig({
    targetStepUs: 0, realTimeRate: rate, maxNonLinearIterations: 0, performanceProfiling: false, integrationMethod: "automatic",
    adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1, maximumStepNs: 100000, relativeTolerance: 1e-4, absoluteTolerance: 1e-9,
  });
  await client.run();
  const loaded = performance.now();
  await Promise.all(placed.map((board) => board.start()));
  const ready = await Promise.all(placed.map((board) => board.waitFor("[BENCH]", 60000)));
  if (!ready.every(Boolean)) throw new Error(`sem [BENCH]: ${placed.map((b) => JSON.stringify(b.text.slice(-200))).join(" ")}`);
  const startup = (performance.now() - loaded) / 1000;

  const sample = async () => ({ wall: performance.now() / 1000, sim: (await client.getSimulationTime()).simulatedNs / 1e9 });
  await sleep(1000); // o regime, sem o transitorio da partida
  const first = await sample(), before = usage(session.pid, "qemu-system"), rates = [];
  let last = first, memory = 0;
  for (let i = 0; i < seconds; i++) {
    await sleep(1000);
    const now = await sample();
    rates.push((now.sim - last.sim) / (now.wall - last.wall));
    last = now;
  }
  const after = usage(session.pid, "qemu-system"), span = last.wall - first.wall;
  memory = after[2];
  const silent = placed.every((board) => !/\[(?!BENCH)/.test(board.text.slice(board.text.indexOf("[BENCH]") + 7)));

  if (process.env.VERBOSE) { // com LASECSIMUL_LOCKSTEP_TRACE=1: as esperas entre o QEMU e o Core, e por que
    for (const board of placed) {
      const lines = String(await client.getMcuLogs(board.mcu)).split(/\r?\n/);
      for (const tag of ["[LOCKSTEP]", "[RT]", ...(process.env.LOG ? [process.env.LOG] : [])]) for (const line of lines.filter((l) => l.includes(tag)).slice(-Number(process.env.VERBOSE))) console.log(`   ${board.name}`, line);
    }
    for (const tag of ["[LOCKSTEP_CORE]", ...(process.env.LOG ? [process.env.LOG] : [])])
      for (const line of session.log().split(/\r?\n/).filter((l) => l.includes(tag)).slice(-Number(process.env.VERBOSE))) console.log("   Core", line);
  }
  const stopping = performance.now();
  await client.stopSimulation(20000);
  let left = usage(session.pid, "qemu-system")[3];
  for (let i = 0; i < 50 && left > 0; i++) { await sleep(100); left = usage(session.pid, "qemu-system")[3]; }
  const cleanup = (performance.now() - stopping) / 1000;

  const image = option("stm32-image", "selftest.elf").replace(/\.elf$/, "");
  console.log(`${image} x${boards.length} (rate ${rate}): partida ${startup.toFixed(2)} s; ${((last.sim - first.sim) / span).toFixed(3)}x em media, ` +
    `pior segundo ${Math.min(...rates).toFixed(3)}x; Core ${(100 * (after[0] - before[0]) / span).toFixed(0)}%, ` +
    `QEMU ${(100 * (after[1] - before[1]) / span).toFixed(0)}% (${(100 * (after[1] - before[1]) / span / boards.length).toFixed(0)}% cada), ` +
    `${memory.toFixed(0)} MB; fim em ${cleanup.toFixed(2)} s, ${left} QEMU(s) sobrando${silent ? "" : "; ESCREVEU NO REGIME"}`);
  failed = left > 0 || !silent;
} catch (error) {
  failed = true;
  console.log("ERRO", error, session.log().slice(-2000));
} finally {
  session.stop();
}
process.exitCode = failed ? 1 : 0;
