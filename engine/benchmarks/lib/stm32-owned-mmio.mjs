// Actual firmware MMIO traffic, stopped-instance ownership and fresh reloads.
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
const sha = (p) => createHash("sha256").update(readFileSync(p)).digest("hex");
const exe = resolve(option("qemu-arm")), rounds = Number(option("rodadas", "6"));
const owned = option("expect-owned", "1") === "1";
if (!Number.isInteger(rounds) || rounds < 2) throw new Error("at least two reloads required");
const s = await startCore(), c = s.client;
const checks = [], runs = [];
let error;
const check = (condition, label) => {
  checks.push({ passed: !!condition, label });
  if (!condition) throw new Error(label);
};
async function stopped(mcu) {
  let logs = "";
  for (const deadline = Date.now() + 2000;;) {
    logs = String(await c.getMcuLogs(mcu));
    if (!owned || /owned MMIO released cpu_reads=\d+ cpu_writes=\d+ last_cycle=\d+(?:\r?\n|$)/.test(logs) || Date.now() >= deadline) return logs;
    await sleep(10);
  }
}
try {
  const b = new Stm32Board(c, "stm32f405", 0); await b.build();
  await c.run({ startPaused: true });
  await b.start(); await c.stopMcuFirmware(b.mcu);
  const unstarted = await stopped(b.mcu);
  if (owned) check(/owned MMIO released cpu_reads=0 cpu_writes=0 last_cycle=0/.test(unstarted), "unstarted owned map released without CPU traffic");
  await c.run();
  for (let round = 0; round < rounds; ++round) {
    await b.start();
    check(await b.waitFor("[PRONTO]", 15000), `reload ${round} firmware completed`);
    const output = b.text;
    const line = String(output).match(/\[MMIO\] word_errors=(\d+) read_lane_errors=(\d+) lane_errors=(\d+) id=([0-9a-f]+)(?:\r?\n|$)/);
    check(!!line, `reload ${round} complete result line`);
    check(Number(line[1]) === 0 && line[4] === "10076413", `reload ${round} word reads/masks and identity correct (${line[0].trim()})`);
    if (owned) check(Number(line[2]) === 0 && Number(line[3]) === 0, `reload ${round} byte/halfword reads and writes preserve lanes`);
    if (option("expect-bitband", "0") === "1")
      check(/\[BITBAND\] errors=0 word=aaaaaaaa smc=1(?:\r?\n|$)/.test(output), `reload ${round} SRAM bitband low bit and translated-code invalidation correct`);
    if (round % 2 === 0) await c.pause();
    await c.stopMcuFirmware(b.mcu);
    const logs = await stopped(b.mcu);
    runs.push({ round, line: line[0].trim(), bitbandLine: String(output).match(/\[BITBAND\][^\r\n]*/)?.[0], stoppedLogs: logs.slice(-4500) });
    if (owned) {
      if (option("expect-bitband", "0") === "1")
        check(logs.includes("bitband=owned SRAM aligned words; peripheral/subword legacy") &&
          /owned SRAM bitband reads=32 writes=35(?:\r?\n|$)/.test(logs), `reload ${round} real SRAM bitband accesses used the owned bus`);
      if (option("expect-owned-tlb", "0") === "1") {
        const fills = logs.match(/owned TLB fills=(\d+) regions=0x([0-9a-f]+)/);
        check(logs.includes("tlb=owned physical backing; RAMBlock metadata retained") && !!fills && Number(fills[1]) > 0,
          `reload ${round} owned physical backing used in TLB fills`);
      }
      if (option("expect-shared-bus", "0") === "1")
        check(logs.includes("owned physical bus shared: storage and DBGMCU"), `reload ${round} RAM and register bank use the same physical bus`);
      if (option("expect-storage", "0") === "1") {
        for (const region of ["flash", "boot", "sram", "ccm", "system", "options"])
          check(logs.includes(`storage=owned region=${region} `), `reload ${round} descriptor backing ${region}`);
        check(logs.includes("storage alias=boot target=flash"), `reload ${round} descriptor boot alias target`);
        check(logs.includes("owned storage retained: RAMBlock/device teardown pending"), `reload ${round} backing lifetime retained explicitly`);
      }
      if (option("expect-descriptor", "0") === "1")
        check(logs.includes("descriptor=stm32f405rg"), `reload ${round} compiled descriptor selected`);
      const count = logs.match(/owned MMIO released cpu_reads=(\d+) cpu_writes=(\d+) last_cycle=(\d+)/);
      check(!!count && Number(count[1]) >= 900 && Number(count[2]) >= 137 && Number(count[3]) > 0,
        `reload ${round} TCG bypass performed real reads/writes before owned map release`);
    } else check(!logs.includes("memory=owned"), `reload ${round} reference path selected`);
    await c.run();
  }
  await c.stopSimulation(20000);
} catch (failure) { error = String(failure?.message ?? failure); }
finally {
  const report = { scope: "first owned MMIO region (STM32F405 DBGMCU); old TLB/address-space and other peripherals remain",
    uartMode: process.env.LASECSIMUL_LQEMU_UART ?? "legacy",
    adapterSha256: sha(resolve("mcu-adapters/st-stm32f405/build/win-x64/adapter.dll")),
    uartTraceSha256: process.env.LASECSIMUL_LQEMU_UART_TRACE ? sha(process.env.LASECSIMUL_LQEMU_UART_TRACE) : undefined,
    passed: !error && runs.length === rounds, error, owned, bitbandRequired: option("expect-bitband", "0") === "1", ownedTlbRequired: option("expect-owned-tlb", "0") === "1", sharedBusRequired: option("expect-shared-bus", "0") === "1", storageRequired: option("expect-storage", "0") === "1", descriptorRequired: option("expect-descriptor", "0") === "1", generic: process.env.LASECSIMUL_LQEMU_MMIO_GENERIC === "1", rounds, checks, runs,
    binary: { exe, exeSha256: sha(exe), dllSha256: sha(join(dirname(exe), "lqemu-arm.dll")) },
    coreSha256: sha(resolve(option("core", "core/build/Release/lasecsimul-core.exe"))),
    firmwareSha256: sha(resolve(option("stm32-image"))) };
  writeFileSync(option("saida"), JSON.stringify(report, null, 2) + "\n");
  s.stop();
  console.log(`owned MMIO: ${report.passed ? "OK" : "FAILED"}; ${checks.length} checks${error ? `: ${error}` : ""}`);
  process.exitCode = report.passed ? 0 : 1;
}
