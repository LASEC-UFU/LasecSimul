// Same-process stopped-instance retention, with actual Win32 private bytes.
// This measures retained resources; it does not approve module unload.
import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board } from "../../../scripts/lib/stm32-board.mjs";
const rounds = Number(option("rodadas", "5"));
if (!Number.isInteger(rounds) || rounds < 3) throw new Error("at least three instances required");
const exe = resolve(option("qemu-arm"));
const sha = (p) => createHash("sha256").update(readFileSync(p)).digest("hex");
const session = await startCore(), client = session.client;
const memory = () => {
  const value = execFileSync("powershell", ["-NoProfile", "-Command", `$p=Get-Process -Id ${session.pid}; \"$($p.PrivateMemorySize64);$($p.WorkingSet64);$($p.Threads.Count)\"`],
    { encoding: "utf8", windowsHide: true, timeout: 10000 }).trim().split(";").map(Number);
  if (value.length !== 3 || value.some((v) => !Number.isFinite(v))) throw new Error("invalid process memory sample");
  return { privateBytes: value[0], workingSetBytes: value[1], threads: value[2] };
};
const samples = [];
let error;
try {
  const board = new Stm32Board(client, "stm32f405", 0); await board.build();
  await client.run();
  for (let round = 0; round < rounds; ++round) {
    await board.start();
    if (!await board.waitFor("[PRONTO]", 15000)) throw new Error("firmware did not start");
    await client.pause();
    const loaded = memory();
    await client.stopMcuFirmware(board.mcu);
    let logs = String(await client.getMcuLogs(board.mcu));
    if (process.env.LASECSIMUL_LQEMU_TCG_RELEASE === "1") {
      for (const deadline = Date.now() + 1500; !/TCG executable cache released bytes=\d+; JIT unregistered/.test(logs) && Date.now() < deadline;) {
        await sleep(10); logs = String(await client.getMcuLogs(board.mcu));
      }
    }
    const stopped = memory();
    const releasedCodeBytes = Number(logs.match(/TCG executable cache released bytes=(\d+); JIT unregistered/)?.[1] ?? 0);
    const retiredCpuBytes = Number(logs.match(/CPU TCG resources retired bytes=(\d+)/)?.[1] ?? 0);
    samples.push({ round, loaded, stopped, releasedCodeBytes, retiredCpuBytes, rcuJoined: logs.includes("RCU callbacks drained and thread joined; pending=0") });
    console.log(`instance ${round}: loaded=${loaded.privateBytes}, stopped=${stopped.privateBytes}, codeReleased=${releasedCodeBytes}, cpuRetired=${retiredCpuBytes}, threads=${stopped.threads}`);
    await client.run();
  }
  await client.stopSimulation(20000);
} catch (failure) { error = String(failure?.message ?? failure); }
finally {
  const log = session.log();
  const report = { scope: "Windows Core private bytes of loaded/stopped instances; module retained; no unload approval", passed: !error && samples.length === rounds,
    rounds, samples, error, binary: { exe, exeSha256: sha(exe), dllSha256: sha(join(dirname(exe), "lqemu-arm.dll")) },
    coreSha256: sha(resolve(option("core", "core/build/Release/lasecsimul-core.exe"))),
    flags: { rcuStop: process.env.LASECSIMUL_LQEMU_RCU_STOP, tcgRelease: process.env.LASECSIMUL_LQEMU_TCG_RELEASE, cpuTcgRelease: process.env.LASECSIMUL_LQEMU_CPU_TCG_RELEASE },
    fiberCreations: (log.match(/\[LQEMU_HOST\] fibra criada/g) ?? []).length,
    fiberExits: (log.match(/\[LQEMU_HOST\] fibra finalizada/g) ?? []).length };
  writeFileSync(option("saida"), JSON.stringify(report, null, 2) + "\n");
  session.stop();
  process.exitCode = report.passed ? 0 : 1;
}
