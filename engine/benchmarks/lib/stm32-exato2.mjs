// Teste diferencial com duas placas STM32F405 (docs/85): A roda --imagem-a, B roda --imagem-b, com os fios de A para B de
// --fios (padrão PA2-PA3: o TX da USART2 de A no RX da USART2 de B). Devolve as N primeiras linhas "[V] ..." de B, para
// comparar duas versões do simulador (ou dois modos de sincronizar) linha por linha.
// node stm32-exato2.mjs --imagem-a <elf> --imagem-b <elf> --qemu-arm <exe> [--linhas 5] [--rate 0|1] [--fios PA2-PA3]
// Imprime "EXATO {json}": as linhas de B, o ritmo (x) e o processador do Core e dos QEMUs (% de um núcleo).
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
import { usage } from "../../../scripts/lib/process-usage.mjs";
import { readFileSync } from "node:fs";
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
  const rate = Number(option("rate", "0")), wanted = Number(option("linhas", "5"));
  await c.setSimulationConfig({ targetStepUs: 0, realTimeRate: rate, maxNonLinearIterations: 0, performanceProfiling: false,
    integrationMethod: "automatic", adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1, maximumStepNs: 100000,
    relativeTolerance: 1e-4, absoluteTolerance: 1e-9 });
  await c.run();
  await Promise.all([a.start(), b.start()]);
  if (!await b.waitFor("[BENCH]", 30000)) throw new Error(`B sem [BENCH]: ${b.text.slice(-200)}`);
  const t0 = performance.now(), n0 = (await c.getSimulationTime()).simulatedNs, u0 = usage(s.pid, "qemu-system");
  const lines = () => [...b.text.matchAll(/\[V\] [^\r\n]*/g)].map((m) => m[0]);
  for (const deadline = Date.now() + 180000; lines().length < wanted && Date.now() < deadline;) {
    await sleep(100);
    await b.poll();
  }
  const t1 = performance.now(), n1 = (await c.getSimulationTime()).simulatedNs, u1 = usage(s.pid, "qemu-system");
  const wall = t1 - t0, pct = (x, z) => Math.round(100 * (z - x) * 1000 / wall);
  out = { lines: lines().slice(0, wanted), x: (n1 - n0) / 1e6 / wall, core: pct(u0[0], u1[0]), qemu: pct(u0[1], u1[1]) };
  const holdsOf = async (board) => String(await c.getMcuLogs(board.mcu)).split(/\r?\n/).filter((l) => l.includes("[RT] holds")).slice(-1)[0];
  const holds = await holdsOf(b), holdsA = await holdsOf(a);
  if (holds) out.holds = holds.replace(/^.*\[RT\] holds in /, "");
  if (holdsA) out.holdsA = holdsA.replace(/^.*\[RT\] holds in /, "");
} catch (error) {
  out = { error: String(error?.message ?? error) };
} finally {
  console.log(`EXATO ${JSON.stringify(out)}`);
  s.stop();
}
