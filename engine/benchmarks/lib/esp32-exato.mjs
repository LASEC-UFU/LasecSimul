// Teste diferencial do ESP32 (docs/85): roda um firmware que imprime "[V] ..." com o que o chip fez (firmware/esp32-uart) numa
// DevKitC sem mais nada e devolve as N primeiras linhas, para comparar duas versões do simulador linha por linha.
// node esp32-exato.mjs --fw <merged.bin> --qemu <exe> [--linhas 5] [--rate 0|1]
// Imprime "EXATO {json}": as linhas, o ritmo (x), o processador do Core e do QEMU (% de um núcleo) e, com
// LASECSIMUL_LOCKSTEP_TRACE=1, as paradas do QEMU por segundo.
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { EspBoard } from "../../../scripts/lib/esp-board.mjs";
import { usage } from "../../../scripts/lib/process-usage.mjs";
import { fileURLToPath } from "node:url";
import { resolve } from "node:path";

const root = fileURLToPath(new URL("../../../", import.meta.url));
const s = await startCore(), c = s.client, b = new EspBoard(c, "esp32", 0);
let out = { error: "não terminou" };
try {
  await c.registerAdhocSubcircuitDefinition(`${root}subcircuits/esp32_devkitc_v4.lssubcircuit`);
  const added = await c.addComponent("subcircuits.esp32_devkitc_v4", {}, [], "esp", []);
  b.mcu = added.primaryMcuInstanceId ?? await c.getSubcircuitChildInstanceId(added.instanceId, "mcu1");
  const rate = Number(option("rate", "0")), wanted = Number(option("linhas", "5"));
  await c.setSimulationConfig({ targetStepUs: 0, realTimeRate: rate, maxNonLinearIterations: 0, performanceProfiling: false,
    integrationMethod: "automatic", adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1, maximumStepNs: 100000,
    relativeTolerance: 1e-4, absoluteTolerance: 1e-9 });
  await c.run();
  b.text = "";
  await c.loadMcuFirmware(b.mcu, resolve(option("fw")), resolve(option("qemu")));
  if (!await b.waitFor("[BENCH]", 30000)) throw new Error(`sem [BENCH]: ${b.text.slice(-200)}`);
  const t0 = performance.now(), n0 = (await c.getSimulationTime()).simulatedNs, u0 = usage(s.pid, "qemu-system");
  const lines = () => [...b.text.matchAll(/\[V\] [^\r\n]*/g)].map((m) => m[0]);
  for (const deadline = Date.now() + 180000; lines().length < wanted && Date.now() < deadline;) {
    await sleep(200);
    await b.poll();
  }
  const t1 = performance.now(), n1 = (await c.getSimulationTime()).simulatedNs, u1 = usage(s.pid, "qemu-system");
  const wall = t1 - t0, pct = (a, z) => Math.round(100 * (z - a) * 1000 / wall);
  out = { lines: lines().slice(0, wanted), x: (n1 - n0) / 1e6 / wall, core: pct(u0[0], u1[0]), qemu: pct(u0[1], u1[1]) };
  const holds = String(await c.getMcuLogs(b.mcu)).split(/\r?\n/).filter((l) => l.includes("[RT] holds")).slice(-1)[0];
  if (holds) out.holds = holds.replace(/^.*\[RT\] holds in /, "");
} catch (error) {
  out = { error: String(error?.message ?? error) };
} finally {
  console.log(`EXATO ${JSON.stringify(out)}`);
  s.stop();
}
