// Verify real Windows object lifetime while the Core process remains alive.
// SPDX-License-Identifier: GPL-3.0-or-later
import { spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
const sha = p => createHash("sha256").update(readFileSync(p)).digest("hex");
const exe = resolve(option("qemu-arm")), expected = option("expect-released", "1") === "1";
const expectedSelftest = option("expect-selftest", "1") === "1";
const expectedLog = option("expect-log", "");
const rounds = Number(option("rodadas", "6"));
if (!Number.isInteger(rounds) || rounds < 2) throw new Error("at least two reloads required");
const probePath = resolve("engine/integration/qemu-static/probe_windows_transport.py");
const s = await startCore(), c = s.client, checks = [], instances = [];
const check = (ok, label) => { checks.push({ passed: !!ok, label }); if (!ok) throw new Error(label); };
let passed = false;
const probe = names => {
  const run = spawnSync(option("python", "python"), [probePath, "--mapping", names.mapping,
    "--core-event", names.core, "--artifact-event", names.artifact], { encoding: "utf8", windowsHide: true, timeout: 10000 });
  if (run.status !== 0) throw new Error(`Windows probe failed: ${run.stderr ?? run.error}`);
  return JSON.parse(run.stdout);
};
try {
  const b = new Stm32Board(c, "stm32f405", 0); await b.build(); await c.run({ startPaused: true });
  for (let i = 0; i < rounds + 1; ++i) {
    await b.start();
    if (i) check(await b.waitFor("[PRONTO]", 15000), `instance ${i} actual firmware executed`);
    else check((await c.getSimulationTime()).simulatedNs === 0, "initial instance not executed");
    let logs = String(await c.getMcuLogs(b.mcu));
    const objects = [...logs.matchAll(/\[LQEMU_HOST_OBJECTS\] mapping=(\S+) core=(\S+) artifact=(\S+)/g)];
    check(objects.length === 1, `instance ${i} actual launch object names recorded`);
    const names = { mapping: objects[0][1], core: objects[0][2], artifact: objects[0][3] };
    const before = probe(names);
    check(Object.values(before).every(r => r.exists && r.error === 0), `instance ${i} all three objects existed before stop`);
    if (i % 2 === 0) await c.pause();
    await c.stopMcuFirmware(b.mcu);
    // stop has returned through VnextBAttachment, which closes Core's own view
    // and handles. The probe subprocess closes every handle it opens too.
    const after = probe(names);
    check(Object.values(after).every(r => r.exists === !expected && r.error === (expected ? 2 : 0)),
      `instance ${i} Windows objects ${expected ? "destroyed" : "retained"}`);
    await c.getSimulationTime(); check(true, `instance ${i} Core still responds after object probe`);
    for (const deadline = Date.now() + 1500;;) {
      logs = String(await c.getMcuLogs(b.mcu));
      if ((!expectedLog || logs.includes(expectedLog)) && (!expected || (logs.includes("vNext transport released") &&
          (!expectedSelftest || logs.includes("vNext transport repeated release")))) || Date.now() > deadline) break;
      await sleep(10);
    }
    check(logs.includes("vNext transport released views=1 handles=3 active=0 references=0") === expected,
      `instance ${i} release accounting matches kernel lifetime`);
    if (expectedLog) check(logs.includes(expectedLog), `instance ${i} requested lifecycle observation completed`);
    if (expected) {
      check(logs.includes("vNext transport repeated release views=0 handles=0") === expectedSelftest,
        `instance ${i} repeated release selftest matches requested mode`);
      const released = logs.indexOf("vNext transport released");
      check(logs.indexOf("RCU callbacks drained and thread joined; pending=0") < released &&
        logs.indexOf("I/O cleanup and CPU owner detach synchronized") < released,
        `instance ${i} transport retirement after owner and RCU completion`);
    }
    instances.push({ names, before, after, logs });
    await c.run();
  }
  passed = true;
} catch (error) { checks.push({ passed: false, error: String(error?.message ?? error) }); }
finally {
  writeFileSync(option("saida"), JSON.stringify({ passed, rounds, expectedReleased: expected, expectedSelftest, expectedLog, checks, instances,
    coreSha256: sha(s.executable), fixtureSha256: sha(new URL(import.meta.url)), probeSha256: sha(probePath),
    requested: Object.fromEntries(["TRANSPORT_RELEASE", "TRANSPORT_RELEASE_SELFTEST", "DRAIN_THROUGH_IO", "IO_CLEANUP", "RCU_STOP"].map(n => [n, process.env["LASECSIMUL_LQEMU_"+n] === "1"])),
    binary: { exeSha256: sha(exe), dllSha256: sha(join(dirname(exe), "lqemu-arm.dll")) } }, null, 2) + "\n");
  s.stop(); console.log(`Transport release: ${passed ? "OK" : "FAILED"}, ${checks.length} checks`);
  process.exitCode = passed ? 0 : 1;
}
