// O SPI do ESP32 com uma ILI9341 (firmware/esp32-spi): linhas "[V] <centésimos de ciclo a 168 MHz por byte>".
// node esp32-spi-load.mjs --fw <merged.bin> --qemu <exe> [--rate 0] [--seconds 4]  →  "BENCH_RESULT {json}"
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { EspBoard } from "../../../scripts/lib/esp-board.mjs";
import { usage } from "../../../scripts/lib/process-usage.mjs";
import { fileURLToPath } from "node:url";
import { resolve } from "node:path";

const root = fileURLToPath(new URL("../../../", import.meta.url));
const s = await startCore(), c = s.client, b = new EspBoard(c, "esp32", 0);
await c.registerAdhocSubcircuitDefinition(`${root}subcircuits/esp32_devkitc_v4.lssubcircuit`);
const added = await c.addComponent("subcircuits.esp32_devkitc_v4", {}, [], "esp", []);
b.mcu = added.primaryMcuInstanceId ?? await c.getSubcircuitChildInstanceId(added.instanceId, "mcu1");
const pin = (id) => added.exposedPins[id];
const t = await b.part("outputs.ili9341", ["dc", "cs", "sda", "sck", "reset", "miso"]);
for (const [a, p] of [["G16", "dc"], ["G05", "cs"], ["G23", "sda"], ["G18", "sck"], ["G17", "reset"]]) await b.wire(pin(a), t(p));
const rate = Number(option("rate", "0")), seconds = Number(option("seconds", "4"));
await c.setSimulationConfig({ targetStepUs: 0, realTimeRate: rate, maxNonLinearIterations: 0, performanceProfiling: false,
  integrationMethod: "automatic", adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1, maximumStepNs: 100000,
  relativeTolerance: 1e-4, absoluteTolerance: 1e-9 });
await c.run();
b.text = "";
await c.loadMcuFirmware(b.mcu, resolve(option("fw")), resolve(option("qemu")));
if (!await b.waitFor("[BENCH]", 25000)) {
  console.log(`BENCH_RESULT ${JSON.stringify({ error: "sem [BENCH]" })}`);
  process.exit(1);
}
await sleep(1000);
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
