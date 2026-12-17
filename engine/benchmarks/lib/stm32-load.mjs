// Uma carga do STM32F405 que imprime "[BENCH]" e depois linhas "[V] <centésimos de ciclo por unidade>" (firmware/stm32).
// node stm32-load.mjs --stm32-image <elf> --qemu-arm <exe> [--tela] [--rate 0|1] [--seconds 4]
// Imprime uma linha "BENCH_RESULT {json}": x (tempo do chip por segundo de parede), ciclos por unidade, ns de parede por
// unidade, e o processador do Core e do QEMU (% de um núcleo).
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
import { usage } from "../../../scripts/lib/process-usage.mjs";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";

const root = fileURLToPath(new URL("../../../", import.meta.url));
const s = await startCore(), c = s.client, b = new Stm32Board(c, "stm32f405", 0);
const ids = Object.keys(JSON.parse(readFileSync(`${root}mcu-adapters/st-stm32f405/mcu.lsdevice`, "utf8")).pinMap);
const chip = await b.part("st.stm32f405", ids);
b.mcu = chip("").instanceId;
b.pin = chip;
if (process.argv.includes("--tela")) { // ILI9341 no SPI1 (PA5 SCK, PA7 MOSI, PA3 D/C, PA4 CS, PA1 reset)
  const t = await b.part("outputs.ili9341", ["dc", "cs", "sda", "sck", "reset", "miso"]);
  for (const [a, p] of [["PA3", "dc"], ["PA4", "cs"], ["PA7", "sda"], ["PA5", "sck"], ["PA1", "reset"]]) await b.wire(chip(a), t(p));
}
const rate = Number(option("rate", "0")), seconds = Number(option("seconds", "4"));
await c.setSimulationConfig({ targetStepUs: 0, realTimeRate: rate, maxNonLinearIterations: 0, performanceProfiling: false,
  integrationMethod: "automatic", adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1, maximumStepNs: 100000,
  relativeTolerance: 1e-4, absoluteTolerance: 1e-9 });
await c.run();
await b.start();
if (!await b.waitFor("[BENCH]", 30000)) {
  console.log(`BENCH_RESULT ${JSON.stringify({ error: "sem [BENCH]", tail: b.text.slice(-200) })}`);
  process.exit(1);
}
await sleep(700);
await b.poll();
b.text = "";
const t0 = performance.now(), n0 = (await c.getSimulationTime()).simulatedNs, u0 = usage(s.pid, "qemu-system");
await sleep(seconds * 1000);
const t1 = performance.now(), n1 = (await c.getSimulationTime()).simulatedNs, u1 = usage(s.pid, "qemu-system");
await b.poll();
const v = [...b.text.matchAll(/\[V\] (\d+)/g)].map((m) => Number(m[1]) / 100).sort((x, y) => x - y);
const cycles = v.length ? v[v.length >> 1] : null, sim = (n1 - n0) / 1e6, wall = t1 - t0, x = sim / wall;
const pct = (a, z) => Math.round(100 * (z - a) * 1000 / wall);
console.log(`BENCH_RESULT ${JSON.stringify({ x, cycles, chipNs: cycles ? cycles / 0.168 : null,
  wallNs: cycles ? cycles / 0.168 / x : null, core: pct(u0[0], u1[0]), qemu: pct(u0[1], u1[1]), lines: v.length })}`);
process.exit(0);
