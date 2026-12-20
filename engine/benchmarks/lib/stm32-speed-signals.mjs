// Virtual pin timing while changing host pacing on the same running MCU.
// SPDX-License-Identifier: GPL-3.0-or-later
import { option, startCore, result, root } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board, STM32_CHIPS } from "../../../scripts/lib/stm32-board.mjs";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

if (process.env.LASECSIMUL_QEMU_INPROC !== "fiber" || process.env.LASECSIMUL_ESP32_TIMING !== "exact")
  throw new Error("in-process fiber and explicit exact timing required");
const output = option("saida");
if (!output) throw new Error("--saida required");
const factors = option("factors", "1,1.5,2,2.5,3").split(",").map(Number);
if (!factors.length || factors.some(f => ![0, 1, 1.5, 2, 2.5, 3].includes(f)) || new Set(factors).size !== factors.length)
  throw new Error("--factors must select distinct fixed factors or 0 (Livre)");
const sha = p => createHash("sha256").update(readFileSync(p)).digest("hex");
const qemu = resolve(option("qemu-arm"));
const report = { passed: false, requestedFactors: factors, runs: [], checks: [],
  scope: "One connected STM32, same firmware and dynamic pacing: virtual SysTick, UART and complementary PWM pin intervals. No audio/DMA/multiple-board or achieved-rate acceptance.",
  fixtureSha256: sha(fileURLToPath(import.meta.url)),
  boardFixtureSha256: sha(join(root, "scripts/lib/stm32-board.mjs")),
  environment: Object.fromEntries(Object.entries(process.env).filter(([k]) => k.startsWith("LASECSIMUL_"))) };
const check = (ok, label) => {
  report.checks.push({ label, passed: !!ok });
  if (!ok) throw new Error(label);
};
let session;
try {
  session = await startCore();
  const c = session.client, b = new Stm32Board(c, "stm32f405", 0);
  report.hashes = { core: sha(session.executable), qemu: sha(qemu),
    dll: sha(join(dirname(qemu), "lqemu-arm.dll")), firmware: sha(b.firmware()) };
  await b.build();
  await c.setSimulationConfig({ targetStepUs: 0, realTimeRate: 1 });
  await c.run({ startPaused: true });await b.start();await c.run();
  check(await b.waitFor("[PRONTO]", 30000), "firmware completed before signal measurements");
  report.firmwareTests = b.text.split(/\r?\n/).filter(line => line.startsWith("[T] "));
  for (const name of STM32_CHIPS.stm32f405.tests)
    check(report.firmwareTests.some(line => line.startsWith(`[T] ${name} OK `)), `firmware ${name}`);
  for (const factor of report.requestedFactors) {
    await c.setSimulationConfig({ realTimeRate: factor });
    const before = await c.getSimulationTime();
    const failures = result.failures;
    const measured = await b.waveTest();
    const after = await c.getSimulationTime();
    report.runs.push({ factor, before, after, measured, newFailures: result.failures - failures });
    check(result.failures === failures, `${factor}: virtual SysTick, UART, PWM and dead time within original tolerances`);
    check(after.simulatedNs >= before.simulatedNs && after.mcuVirtualNs >= before.mcuVirtualNs,
      `${factor}: circuit and MCU clocks monotonic`);
  }
  await c.pause();await c.stopMcuFirmware(b.mcu);await c.stopSimulation(20000);
  check(session.log().includes("[LQEMU_HOST] fibra criada"), "native owner fiber observed");
  report.passed = true;
} catch (error) {
  report.error = String(error?.stack ?? error);process.exitCode = 1;
} finally {
  if (session) { report.coreLog = session.log();session.stop(); }
  writeFileSync(output, JSON.stringify(report, null, 2) + "\n");
  console.log(`SPEED_SIGNALS passed=${report.passed} factors=${report.runs.length}`);
}
