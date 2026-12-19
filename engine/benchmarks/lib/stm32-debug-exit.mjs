// Leave real GDB break/watchpoints installed across coordinated Core shutdown.
// SPDX-License-Identifier: GPL-3.0-or-later
import net from "node:net";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";

const sha = p => createHash("sha256").update(readFileSync(p)).digest("hex");
const exe = resolve(option("qemu-arm")), rounds = Number(option("rodadas", "6"));
const expected = option("expect-retired", "1") === "1", trace = option("expect-trace", "1") === "1";
const selftest = expected && process.env.LASECSIMUL_LQEMU_CPU_DEBUG_SELFTEST === "1";
if (!Number.isInteger(rounds) || rounds < 1) throw new Error("invalid reload count");
async function reservePort() {
  const reserve = net.createServer();
  await new Promise((resolve, reject) => { reserve.once("error", reject); reserve.listen(0, "127.0.0.1", resolve); });
  const port = reserve.address().port;
  await new Promise(resolve => reserve.close(resolve));
  return port;
}
const s = await startCore(), c = s.client, checks = [], instances = [];
const check = (condition, label) => { checks.push({ label, passed: !!condition }); if (!condition) throw new Error(label); };
let socket, passed = false;
try {
  const b = new Stm32Board(c, "stm32f405", 0); await b.build(); await c.run();
  for (let i = 0; i < rounds; ++i) {
    // The no-I/O-cleanup control intentionally retains its old listener.
    const port = await reservePort();
    await c.loadMcuFirmware(b.mcu, b.firmware(), exe, { gdbPort: port, startPaused: false });
    b.text = "";
    check(await b.waitFor("[PRONTO]", 15000), `reload ${i} actual firmware executed`);
    socket = net.createConnection({ port, host: "127.0.0.1" });
    let pending, buffer = "", closed = false;
    const packets = [];
    const fail = error => { if (pending) { pending.reject(error); pending = undefined; } };
    socket.on("error", fail);
    socket.on("close", () => { closed = true; fail(new Error("GDB closed during a command")); });
    socket.on("data", bytes => {
      buffer += bytes.toString("latin1");
      for (;;) {
        const start = buffer.indexOf("$");
        if (start < 0) { buffer = ""; return; }
        const end = buffer.indexOf("#", start);
        if (end < 0 || buffer.length < end + 3) return;
        const payload = buffer.slice(start + 1, end), sum = [...payload].reduce((n, ch) => n + ch.charCodeAt(0), 0) & 255;
        if (sum !== Number.parseInt(buffer.slice(end + 1, end + 3), 16)) { fail(new Error("GDB checksum mismatch")); return; }
        buffer = buffer.slice(end + 3); socket.write("+");
        if (pending) { const waiter = pending; pending = undefined; waiter.resolve(payload); }
        else packets.push(payload);
      }
    });
    await new Promise((resolve, reject) => { socket.once("connect", resolve); socket.once("error", reject); });
    const command = async payload => {
      const checksum = ([...payload].reduce((n, ch) => n + ch.charCodeAt(0), 0) & 255).toString(16).padStart(2, "0");
      let timer;
      const response = new Promise((resolve, reject) => {
        timer = setTimeout(() => { pending = undefined; reject(new Error(`GDB command timed out: ${payload}`)); }, 5000);
        if (packets.length) resolve(packets.shift()); else pending = { resolve, reject };
      });
      socket.write(`$${payload}#${checksum}`);
      try { return await response; } finally { clearTimeout(timer); }
    };
    check(/^[TS]/.test(await command("?")), `reload ${i} debugger attached to stopped guest`);
    const responses = [await command("Z0,80f0000,2"), await command("Z2,20008000,4")];
    check(responses.every(r => r === "OK"), `reload ${i} real GDB breakpoint and watchpoint installed`);
    let resumed;
    if (i % 2) {
      // Continue has no immediate reply. These unused addresses avoid trapping
      // the idle firmware, so the clock proves actual execution before stop.
      const before = await c.getSimulationTime(); socket.write("$c#63");
      await sleep(100); const after = await c.getSimulationTime();
      check(after.mcuVirtualNs > before.mcuVirtualNs, `reload ${i} guest clock advanced after GDB continue`);
      resumed = { before, after };
    } else await c.pause();
    await c.stopMcuFirmware(b.mcu);
    let logs;
    for (const deadline = Date.now() + 2000;;) {
      logs = String(await c.getMcuLogs(b.mcu));
      if (logs.includes("owned MMIO released") || Date.now() > deadline) break;
      await sleep(10);
    }
    if (trace) {
      const freed = selftest ? 4 : 1;
      const clearedAliases = selftest ? 2 : 0;
      const marker = (expected
        ? `CPU debug storage observed cpus=1 retired=1 freedBreakpoints=${freed} freedWatchpoints=${freed} remainingBreakpoints=0 remainingWatchpoints=0 hits=0`
        : "CPU debug storage observed cpus=1 retired=0 freedBreakpoints=0 freedWatchpoints=0 remainingBreakpoints=1 remainingWatchpoints=1 hits=0") +
        ` clearedAliases=${clearedAliases} remainingAliases=0 unsupported=0`;
      check(logs.includes(marker), `reload ${i} actual debug list ownership observed after stop`);
      if (expected) {
        const order = ["I/O services cleaned", "CPU work drained", "CPU debug storage retired", "vcpu fiber exited", "CPU debug storage observed", "CPU TCG resources retired"];
        const positions = order.map(m => logs.indexOf(m));
        check(positions.every((p, j) => p >= 0 && (!j || p > positions[j - 1])), `reload ${i} debug cleanup before owner detach/TLB retirement`);
        check(logs.includes("CPU debug repeated cleanup selftest passed") === selftest, `reload ${i} selftest mode respected`);
      } else check(!logs.includes("CPU debug storage retired"), `reload ${i} no cleanup without prerequisites`);
    } else check(!logs.includes("CPU debug storage retired"), `reload ${i} historical producer has no new cleanup`);
    check((await c.getSimulationTime()).simulatedNs >= 0, `reload ${i} Core still responds`);
    instances.push({ port, responses, closed, resumed, logs });
    socket.destroy(); socket = undefined; await c.run();
  }
  await c.pause(); await c.stopSimulation(20000); passed = true;
} catch (error) { checks.push({ passed: false, error: String(error?.stack ?? error) }); }
finally {
  socket?.destroy();
  writeFileSync(option("saida"), JSON.stringify({ passed, rounds, expected, trace, selftest, checks, instances,
    binary: { exeSha256: sha(exe), dllSha256: sha(join(dirname(exe), "lqemu-arm.dll")) },
    coreSha256: sha(s.executable), fixtureSha256: sha(new URL(import.meta.url)) }, null, 2) + "\n");
  s.stop(); console.log(`CPU debug storage: ${passed ? "OK" : "FAILED"}, ${checks.length} checks`);
  process.exitCode = passed ? 0 : 1;
}
