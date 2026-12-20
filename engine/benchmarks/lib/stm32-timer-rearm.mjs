// Busy-CPU timer horizon differential; no wall-clock performance assertion.
import { option, startCore, root } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
import { readFileSync, writeFileSync } from "node:fs";
import { createHash } from "node:crypto";
import { join, dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
const sha = p => createHash("sha256").update(readFileSync(p)).digest("hex");
const output = option("saida");
if (!output) throw new Error("--saida required");
const report = { passed: false, environment: Object.fromEntries(Object.entries(process.env).filter(([k]) => k.startsWith("LASECSIMUL_"))),
  fixtureSha256: sha(fileURLToPath(import.meta.url)), scope: "64 busy-CPU TIM2 rearm cases; differential DWT deltas, not cycle-accurate hardware acceptance" };
let session;
try {
  session = await startCore();
  const c = session.client, b = new Stm32Board(c, "stm32f405", 0);
  const qemu = resolve(option("qemu-arm"));
  report.hashes = { core: sha(session.executable), qemu: sha(qemu), dll: sha(join(dirname(qemu), "lqemu-arm.dll")), firmware: sha(b.firmware()) };
  const ids = Object.keys(JSON.parse(readFileSync(join(root, "mcu-adapters/st-stm32f405/mcu.lsdevice"), "utf8")).pinMap);
  const chip = await b.part("st.stm32f405", ids); b.mcu = chip("").instanceId;
  await c.setSimulationConfig({ targetStepUs: 0, realTimeRate: 0 });
  await c.run({ startPaused: true }); await b.start(); await c.run();
  if (!await b.waitFor("[REARM_DONE]", 30000)) throw new Error("guest did not finish");
  report.firmwareText = b.text;
  report.rows = [...b.text.matchAll(/\[REARM\] (\d+) (\d+) (\d+) (\d+)/g)].map(m => m.slice(1).map(Number));
  if (report.rows.length !== 64 || report.rows.some(r => r[3] !== 1)) throw new Error("all 64 deadlines must fire while busy");
  await c.pause(); await c.stopMcuFirmware(b.mcu); await c.stopSimulation(20000);
  report.passed = true;
} catch (error) { report.error = String(error?.stack ?? error); process.exitCode = 1; }
finally {
  if (session) { report.coreLog = session.log(); session.stop(); }
  writeFileSync(output, JSON.stringify(report, null, 2) + "\n");
  console.log(`TIMER_REARM passed=${report.passed} cases=${report.rows?.length}`);
}
