// Actual monitor injection, firmware data/order/errors and cycle sum oracle.
import { option, startCore, whenFree, sleep } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
const sha = (p) => createHash("sha256").update(readFileSync(p)).digest("hex");
const exe = resolve(option("qemu-arm")), rounds = Number(option("rodadas", "6"));
const exact = option("exact", "1") === "1";
if (!Number.isInteger(rounds) || rounds < 2) throw new Error("at least two reloads required");
const s = await startCore(), c = s.client, runs = [], checks = [];
let error;
const check = (condition, label) => {
  checks.push({ passed: !!condition, label });
  if (!condition) throw new Error(label);
};
try {
  const b = new Stm32Board(c, "stm32f405", 0);
  await b.build();
  await c.setSimulationConfig({ realTimeRate: Number(option("rate", "0")), targetStepUs: 0 });
  await c.run({ startPaused: true });
  for (let round = 0; round < rounds; ++round) {
    await b.start();
    await c.run();
    check(await b.waitFor("[PACED_READY]", 15000), `reload ${round} firmware ready`);
    const bytes = Buffer.from(Array.from({ length: 1024 }, (_, i) => (i * 29 + 7) & 255));
    await whenFree(() => c.setProperty(b.mcu, "uart0_rx_inject_hex", bytes.toString("hex")));
    check(await b.waitFor("[PRONTO]", 15000), `reload ${round} complete burst received`);
    // Poll complete output, not a partial pipe chunk.
    for (let attempt = 0; attempt < 100 && !/\[PACED\][^\r\n]*\r?\n/.test(b.text); ++attempt) {
      await sleep(10); await b.poll();
    }
    const match = b.text.match(/\[PACED\] n=(\d+) errors=(\d+) sum=(\d+) min=(\d+) max=(\d+) expected=(\d+)\r?\n/);
    check(!!match, `reload ${round} complete firmware measurement`);
    const result = { round, line: match[0].trim(), count: Number(match[1]), errors: Number(match[2]),
      sum: Number(match[3]), min: Number(match[4]), max: Number(match[5]), expected: Number(match[6]) };
    runs.push(result);
    check(result.count === 1024 && result.errors === 0, `reload ${round} data/order and USART flags correct`);
    if (exact) check(Math.abs(result.sum - result.expected) <= 64,
      `reload ${round} accumulated cycles match divider oracle within 64 cycles (${result.sum - result.expected})`);
    await c.pause();
    await c.stopMcuFirmware(b.mcu);
  }
  await c.stopSimulation(20000);
} catch (failure) { error = String(failure?.message ?? failure); }
finally {
  const report = { passed: !error && runs.length === rounds, error, rounds, exact, checks, runs,
    scope: "monitor-paced RX data and cycle sum; no claim for break registers, arbitrary reconfiguration or system-wide speed",
    uartMode: process.env.LASECSIMUL_LQEMU_UART ?? "legacy", requestedRate: Number(option("rate", "0")),
    coreSha256: sha(resolve(option("core", "core/build/Release/lasecsimul-core.exe"))),
    adapterSha256: sha(resolve("mcu-adapters/st-stm32f405/build/win-x64/adapter.dll")),
    dllSha256: sha(join(dirname(exe), "lqemu-arm.dll")),
    firmwareSha256: sha(resolve(option("stm32-image"))) };
  writeFileSync(option("saida"), JSON.stringify(report, null, 2) + "\n");
  s.stop();
  console.log(`paced UART: ${report.passed ? "OK" : "FAILED"}; ${checks.length} checks${error ? `: ${error}` : ""}`);
  process.exitCode = report.passed ? 0 : 1;
}
