// Real GDB connection and listener retirement while the host process stays up.
// SPDX-License-Identifier: GPL-3.0-or-later
import net from "node:net";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
import { observeSocketClosure } from "../../../scripts/lib/socket-close-observer.mjs";
const sha = p => createHash("sha256").update(readFileSync(p)).digest("hex");
const exe = resolve(option("qemu-arm")), expected = option("expect-closed", "1") === "1";
const rounds = Number(option("rodadas", expected ? "6" : "1"));
if (!Number.isInteger(rounds) || rounds < 1 || (!expected && rounds !== 1)) throw new Error("invalid reload count");
const checks = [], instances = [];
const check = (ok, label) => { checks.push({ passed: !!ok, label }); if (!ok) throw new Error(label); };
const bind = () => new Promise(resolve => {
  const server = net.createServer();
  server.once("error", error => resolve({ ok: false, error: error.code }));
  server.listen({ port, host: "127.0.0.1", exclusive: true }, () => server.close(() => resolve({ ok: true })));
});
const reserve = net.createServer();
await new Promise((resolve, reject) => { reserve.once("error", reject); reserve.listen(0, "127.0.0.1", resolve); });
const port = reserve.address().port;
await new Promise(resolve => reserve.close(resolve));
const s = await startCore(), c = s.client;
let passed = false, socket;
try {
  const board = new Stm32Board(c, "stm32f405", 0); await board.build();
  await c.run();
  for (let i = 0; i < rounds; ++i) {
    board.text = ""; // A prior reload's PRONTO must not satisfy this firmware's readiness.
    await c.loadMcuFirmware(board.mcu, board.firmware(), exe, { gdbPort: port, startPaused: false });
    check(await board.waitFor("[PRONTO]", 15000), `reload ${i} actual firmware executed`);
    socket = net.createConnection({ port, host: "127.0.0.1" });
    const observation = observeSocketClosure(socket);
    await new Promise((resolve, reject) => {
      socket.once("connect", resolve); socket.once("error", reject);
      socket.setTimeout(2000, () => reject(new Error("GDB connection timed out")));
    });
    socket.setTimeout(0);
    // A TCP handshake alone does not prove the GDB backend accepted it.
    // Query stop status and drain its reply (and any final exit packet).
    socket.write("$?#3f");
    for (const deadline = Date.now() + 2000; !observation.receivedBytes && Date.now() < deadline;) await sleep(5);
    check(observation.receivedBytes > 0, `reload ${i} GDB backend replied before stop`);
    const before = await bind();
    check(!before.ok && before.error === "EADDRINUSE", `reload ${i} GDB listener occupied before stop`);
    check(!observation.closed, `reload ${i} GDB connection open before stop`);
    const beforeStopObservation = { ...observation };
    await c.pause();
    await c.stopMcuFirmware(board.mcu);
    if (expected) for (const deadline = Date.now() + 2000; !observation.closed && Date.now() < deadline;) await sleep(10);
    else await sleep(100);
    const after = await bind();
    check(observation.closed === expected, `reload ${i} accepted GDB connection ${expected ? "closed" : "retained"}`);
    check(after.ok === expected && (expected || after.error === "EADDRINUSE"), `reload ${i} GDB listener ${expected ? "released" : "retained"}`);
    const logs = String(await c.getMcuLogs(board.mcu));
    check(logs.includes("I/O services cleaned") === expected, `reload ${i} cleanup marker matches socket behavior`);
    instances.push({ before, after, beforeStopObservation, connectionClosed: observation.closed, observation: { ...observation },
      logSha256: createHash("sha256").update(logs).digest("hex") });
    socket.destroy(); socket = undefined;
    await c.run();
  }
  passed = true;
} catch (error) {
  checks.push({ passed: false, error: String(error?.message ?? error) });
} finally {
  socket?.destroy();
  writeFileSync(option("saida"), JSON.stringify({ passed, rounds, expectedClosed: expected, port,
    ioCleanupRequested: process.env.LASECSIMUL_LQEMU_IO_CLEANUP === "1", checks, instances,
    binary: { exeSha256: sha(exe), dllSha256: sha(join(dirname(exe), "lqemu-arm.dll")) },
    coreSha256: sha(s.executable), fixtureSha256: sha(new URL(import.meta.url)),
    socketObserverSha256: sha(new URL("../../../scripts/lib/socket-close-observer.mjs", import.meta.url)) }, null, 2) + "\n");
  s.stop();
  console.log(`I/O cleanup sockets: ${passed ? "OK" : "FAILED"}, ${checks.length} checks`);
  process.exitCode = passed ? 0 : 1;
}
