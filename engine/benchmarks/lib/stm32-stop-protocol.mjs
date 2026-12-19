// The owner services real I/O-thread requests before and after qemu_cleanup.
// SPDX-License-Identifier: GPL-3.0-or-later
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
const sha = p => createHash("sha256").update(readFileSync(p)).digest("hex");
const exe = resolve(option("qemu-arm")), rounds = Number(option("rodadas", "6"));
const probes = option("expect-probes", "1") === "1";
if (!Number.isInteger(rounds) || rounds < 2) throw new Error("at least two reloads required");
const checks = [], stoppedLogs = [], initialTimesNs = [];
const check = (ok, label) => { checks.push({ passed: !!ok, label }); if (!ok) throw new Error(label); };
const s = await startCore(), c = s.client;
let passed = false;
const stopped = async (mcu, label) => {
  let logs;
  for (const deadline = Date.now() + 2000;;) {
    logs = String(await c.getMcuLogs(mcu));
    if (logs.includes("owned MMIO released") || Date.now() > deadline) break;
    await sleep(10);
  }
  stoppedLogs.push(logs);
  const markers = ["CPU owner parked for I/O cleanup; guest execution stopped",
    ...(probes ? ["I/O cleanup CPU request phase=1 returned=1"] : []),
    "I/O services cleaned transport=vnext timers=0 doorbellWatch=0 vmHandler=0",
    ...(probes ? ["I/O cleanup CPU request phase=2 returned=1"] : []),
    "CPU work drained", "vcpu fiber exited; RCU reader detached",
    "I/O cleanup and CPU owner detach synchronized", "RCU callbacks drained and thread joined; pending=0",
    "TCG executable cache released", "TCG contexts released"];
  let previous = -1;
  for (const marker of markers) {
    const at = logs.indexOf(marker);
    check(at > previous, `${label} ordered ${marker}`); previous = at;
  }
  check(/CPU work drained initial=\d+ synchronous=\d+ exclusive=\d+ observedPending=0/.test(logs), `${label} final observed queue empty`);
  check(logs.includes("CPU work drain selftest async=2 exclusive=1 synchronous=1 returned=1 pending=0"), `${label} final owner selftest completed`);
  if (!probes) check(!logs.includes("I/O cleanup CPU request"), `${label} optional I/O probes disabled`);
};
try {
  const b = new Stm32Board(c, "stm32f405", 0); await b.build();
  await c.run({ startPaused: true }); await b.start();
  initialTimesNs.push((await c.getSimulationTime()).simulatedNs);
  check(initialTimesNs[0] === 0, "initial firmware not executed");
  await c.stopMcuFirmware(b.mcu); await stopped(b.mcu, "initial shutdown");
  initialTimesNs.push((await c.getSimulationTime()).simulatedNs);
  check(initialTimesNs[1] === 0, "servicing initial CPU work did not advance virtual time");
  await c.run();
  for (let i = 0; i < rounds; ++i) {
    await b.start(); check(await b.waitFor("[PRONTO]", 15000), `reload ${i} firmware executed`);
    if (i % 2 === 0) await c.pause();
    await c.stopMcuFirmware(b.mcu); await stopped(b.mcu, `reload ${i}`); await c.run();
  }
  await b.start(); check(await b.waitFor("[PRONTO]", 15000), "final firmware executed");
  await c.pause(); await c.stopSimulation(20000); await stopped(b.mcu, "paused session stop");
  const log = s.log();
  const owners = [...log.matchAll(/\[LQEMU_HOST\] fibra criada[^\r\n]*thread=(\d+)/g)].map(m => m[1]);
  const exits = [...log.matchAll(/\[LQEMU_HOST\] fibra finalizada[^\r\n]*thread=(\d+)/g)].map(m => m[1]);
  check(owners.length === rounds + 2 && JSON.stringify(owners) === JSON.stringify(exits), "every fiber including initial shutdown returned on its own native owner");
  check((log.match(/\[LQEMU_HOST\] main thread joined/g) ?? []).length === rounds + 2, "all native main threads joined");
  passed = true;
} catch (error) { checks.push({ passed: false, error: String(error?.message ?? error) }); }
finally {
  writeFileSync(option("saida"), JSON.stringify({ passed, rounds, probes, checks, stoppedLogs, initialTimesNs,
    coreSha256: sha(s.executable), fixtureSha256: sha(new URL(import.meta.url)),
    requested: Object.fromEntries(["DRAIN_THROUGH_IO", "DRAIN_THROUGH_IO_SELFTEST", "IO_CLEANUP"].map(n => [n, process.env["LASECSIMUL_LQEMU_"+n] === "1"])),
    binary: { exeSha256: sha(exe), dllSha256: sha(join(dirname(exe), "lqemu-arm.dll")) },
    lifecycle: s.log().split(/\r?\n/).filter(line => line.includes("[LQEMU_HOST]")) }, null, 2) + "\n");
  s.stop(); console.log(`CPU through I/O cleanup: ${passed ? "OK" : "FAILED"}, ${checks.length} checks`);
  process.exitCode = passed ? 0 : 1;
}
