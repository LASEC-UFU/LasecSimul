// Legacy mapped transport cleanup without entering the vCPU fiber.
// SPDX-License-Identifier: GPL-3.0-or-later
import net from "node:net";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { option, startCore } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
const sha = p => createHash("sha256").update(readFileSync(p)).digest("hex");
const exe = resolve(option("qemu-arm")), checks = [], logs = [];
const check = (ok, label) => { checks.push({ passed: !!ok, label }); if (!ok) throw new Error(label); };
const reserve = net.createServer();
await new Promise(resolve => reserve.listen(0, "127.0.0.1", resolve));
const port = reserve.address().port;
await new Promise(resolve => reserve.close(resolve));
const bind = () => new Promise(resolve => {
  const server = net.createServer();
  server.once("error", error => resolve(error.code));
  server.listen({ port, host: "127.0.0.1", exclusive: true }, () => server.close(() => resolve("free")));
});
const s = await startCore(), c = s.client;
let passed = false;
try {
  const board = new Stm32Board(c, "stm32f405", 0); await board.build();
  await c.run({ startPaused: true });
  for (let i = 0; i < 6; ++i) {
    await c.loadMcuFirmware(board.mcu, board.firmware(), exe, { gdbPort: port, startPaused: false });
    check((await c.getSimulationTime()).simulatedNs === 0, `reload ${i} fiber never entered`);
    check(await bind() === "EADDRINUSE", `reload ${i} listener allocated`);
    await c.stopMcuFirmware(board.mcu);
    check(await bind() === "free", `reload ${i} listener released`);
    const log = String(await c.getMcuLogs(board.mcu)); logs.push(log);
    check(log.includes("I/O services cleaned before transport unmap; heartbeat=0 wakeHook=0"), `reload ${i} legacy producer removed before unmap`);
  }
  passed = true;
} catch (error) { checks.push({ passed: false, error: String(error?.message ?? error) }); }
finally {
  writeFileSync(option("saida"), JSON.stringify({ passed, rounds: 6, checks, logs,
    coreSha256: sha(s.executable), fixtureSha256: sha(new URL(import.meta.url)),
    binary: { exeSha256: sha(exe), dllSha256: sha(join(dirname(exe), "lqemu-arm.dll")) } }, null, 2) + "\n");
  s.stop(); console.log(`Legacy cleanup: ${passed ? "OK" : "FAILED"}, ${checks.length} checks`);
  process.exitCode = passed ? 0 : 1;
}
