// Cooperative fiber lifecycle: created/suspended fibers, paused owner, reload,
// and complete session stop. No module-unload or memory-reclamation claim.
import { option, sleep, startCore } from "../../../scripts/lib/board-session.mjs";
import { Stm32Board, STM32_CHIPS } from "../../../scripts/lib/stm32-board.mjs";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
const rounds = Number(option("rodadas", "6"));
if (!Number.isInteger(rounds) || rounds < 2) throw new Error("at least two reloads required");
const sha = (p) => createHash("sha256").update(readFileSync(p)).digest("hex");
const exe = resolve(option("qemu-arm"));
const s = await startCore(), c = s.client;
const checks = [];
const stoppedLogs = [];
const firmwareTests = [];
const expectFirmwareTests = option("expect-firmware-selftests", "0") === "1";
const expectExitGateProbe = option("expect-exit-gate-probe", "0") === "1";
const rcuStop = process.env.LASECSIMUL_LQEMU_RCU_STOP === "1";
const rcuSelftest = process.env.LASECSIMUL_LQEMU_RCU_SELFTEST === "1";
const tcgReleaseRequested = process.env.LASECSIMUL_LQEMU_TCG_RELEASE === "1";
const tcgRelease = tcgReleaseRequested && rcuStop;
const cpuTcgReleaseRequested = process.env.LASECSIMUL_LQEMU_CPU_TCG_RELEASE === "1";
const cpuTcgRelease = cpuTcgReleaseRequested && tcgRelease;
const cpuTcgSelftest = process.env.LASECSIMUL_LQEMU_CPU_TCG_SELFTEST === "1";
const expectMainJoin = option("expect-main-thread-join", "0") === "1";
const expectContextRelease = option("expect-context-release", "0") === "1";
const contextReleaseRequested = process.env.LASECSIMUL_LQEMU_TCG_CONTEXT_RELEASE === "1";
const contextSelftest = process.env.LASECSIMUL_LQEMU_TCG_CONTEXT_SELFTEST === "1";
const expectCpuWorkDrain = option("expect-cpu-work-drain", "0") === "1";
const cpuWorkSelftest = process.env.LASECSIMUL_LQEMU_CPU_WORK_SELFTEST === "1";
const expectIoCleanup = option("expect-io-cleanup", "0") === "1";
const ioCleanupRequested = process.env.LASECSIMUL_LQEMU_IO_CLEANUP === "1";
const expectOwnerCleanup = option("expect-owner-cleanup", "0") === "1";
const ownerCleanupSelftest = process.env.LASECSIMUL_LQEMU_DRAIN_THROUGH_IO_SELFTEST === "1";
let passed = false;
const assert = (condition, label) => { checks.push({ label, passed: !!condition }); if (!condition) throw new Error(label); };
const verifyFirmware = (board, label) => {
  if (!expectFirmwareTests) return;
  const rows = board.text.split(/\r?\n/).filter((line) => line.startsWith("[T] "));
  firmwareTests.push({ label, rows });
  for (const name of STM32_CHIPS.stm32f405.tests)
    assert(rows.some((line) => line.startsWith(`[T] ${name} OK `)), `${label} firmware ${name}`);
  assert(!rows.some((line) => line.includes(" FALHOU ")), `${label} firmware has no failed tests`);
};
const cpuRetired = (logs, label) => {
  if (expectIoCleanup) {
    assert(ioCleanupRequested && logs.includes("I/O services cleaned transport=vnext timers=0 doorbellWatch=0 vmHandler=0"),
      `${label} I/O cleanup returned before transport retirement`);
    if (expectOwnerCleanup) {
      const parked = logs.indexOf("CPU owner parked for I/O cleanup"), cleaned = logs.indexOf("I/O services cleaned");
      const exited = logs.indexOf("vcpu fiber exited"), detached = logs.indexOf("I/O cleanup and CPU owner detach synchronized");
      assert(parked >= 0 && parked < cleaned && cleaned < exited && exited < detached,
        `${label} negotiated owner parks, services I/O and detaches after cleanup`);
      if (ownerCleanupSelftest) assert(logs.includes("I/O cleanup CPU request phase=1 returned=1")
        && logs.includes("I/O cleanup CPU request phase=2 returned=1"), `${label} both synchronous I/O owner requests returned`);
    } else if (logs.includes("vcpu fiber exited")) assert(logs.indexOf("vcpu fiber exited") < logs.indexOf("I/O services cleaned"),
      `${label} I/O cleanup follows owner fiber exit`);
    if (rcuStop) assert(logs.indexOf("I/O services cleaned") < logs.indexOf("RCU callbacks drained"),
      `${label} I/O cleanup before final RCU join`);
  }
  if (expectCpuWorkDrain) {
    if (logs.includes("vcpu fiber exited")) {
      assert(/CPU work drained initial=\d+ synchronous=\d+ exclusive=\d+ observedPending=0/.test(logs)
        && logs.indexOf("CPU work drained") < logs.indexOf("vcpu fiber exited"), `${label} CPU work serviced before fiber exit`);
      if (cpuWorkSelftest) assert(logs.includes("CPU work drain selftest async=2 exclusive=1 synchronous=1 returned=1 pending=0"),
        `${label} async/exclusive/nested work and synchronous caller completed`);
    } else assert(!logs.includes("CPU work drained"), `${label} never-started fiber not claimed as drained`);
  }
  if (cpuTcgRelease) {
    assert(/CPU TCG resources retired bytes=[1-9]\d* cpus=[1-9]\d*/.test(logs)
      && logs.indexOf("CPU TCG resources retired") < logs.indexOf("RCU callbacks drained and thread joined"), `${label} CPU tables retired before RCU join`);
    if (cpuTcgSelftest) assert(logs.includes("CPU TCG repeated cleanup selftest passed"), `${label} repeated CPU cleanup safe`);
  } else if (cpuTcgReleaseRequested) assert(!logs.includes("CPU TCG resources retired"), `${label} CPU table release requires RCU and code-cache flags`);
  if (expectContextRelease) {
    assert(contextReleaseRequested && cpuTcgRelease, `${label} context release has all prerequisites`);
    assert(/TCG contexts released contexts=\d+ pools=\d+ tables=\d+ knownBytes=[1-9]\d*/.test(logs)
      && logs.indexOf("TCG executable cache released") < logs.indexOf("TCG contexts released"),
      `${label} contexts retired after successful code release`);
    if (contextSelftest) assert(logs.includes("TCG context shared-storage selftest passed")
      && logs.includes("TCG context repeated cleanup selftest passed"), `${label} shared storage and repeated release safe`);
  } else assert(!logs.includes("TCG contexts released"), `${label} no unrequested or unsupported context retirement`);
};
const readStoppedLogs = async (mcu) => {
  // The DLL closes its log pipe before returning, but the Core's independent
  // pipe reader can still be appending its final chunk after stop returns.
  let logs;
  const terminal = (text) => tcgRelease ? /TCG executable cache released bytes=\d+; JIT unregistered(?:\r?\n|$)/.test(text)
    : rcuStop ? text.includes("RCU callbacks drained and thread joined; pending=0")
    : text.includes("vcpu fiber exited; RCU reader detached") || text.includes("principal terminou");
  for (const deadline = Date.now() + 1500;;) {
    logs = String(await c.getMcuLogs(mcu));
    if (terminal(logs) || Date.now() >= deadline) break;
    await sleep(10);
  }
  stoppedLogs.push(logs.slice(-4000));
  return logs;
};
try {
  const b = new Stm32Board(c, "stm32f405", 0); await b.build();
  await c.run({ startPaused: true });
  await b.start();
  assert((await c.getSimulationTime()).simulatedNs === 0, "firmware loaded before first virtual step");
  await c.stopMcuFirmware(b.mcu);
  const neverStartedLogs = await readStoppedLogs(b.mcu);
  if (expectOwnerCleanup) assert(expectIoCleanup && s.log().includes("[LQEMU_HOST] fibra criada"),
    "negotiated cleanup creates an owner to service I/O even without guest execution");
  else assert(!s.log().includes("[LQEMU_HOST] fibra criada"), "unstarted vCPU needs no fiber unwind");
  if (rcuStop) assert(neverStartedLogs.includes("[LQEMU] RCU callbacks drained and thread joined; pending=0"), "never-started vCPU callback thread joined");
  if (tcgRelease) assert(/TCG executable cache released bytes=[1-9]\d*; JIT unregistered/.test(neverStartedLogs), "never-started vCPU executable cache released");
  cpuRetired(neverStartedLogs, "never-started vCPU");
  await c.run();
  for (let i = 0; i < rounds; ++i) {
    await b.start();
    assert(await b.waitFor("[PRONTO]", 15000), `reload ${i} firmware ready`);
    verifyFirmware(b, `reload ${i}`);
    if (i % 2 === 0) await c.pause();
    await c.stopMcuFirmware(b.mcu);
    const logs = await readStoppedLogs(b.mcu);
    assert(logs.includes("[LQEMU] vcpu fiber exited; RCU reader detached"), `reload ${i} RCU reader detached`);
    if (expectContextRelease) assert(logs.includes("TCG owner context detached"), `reload ${i} owner TLS detached`);
    if (rcuStop) assert(logs.includes("[LQEMU] RCU callbacks drained and thread joined; pending=0"), `reload ${i} callback thread joined after drain`);
    if (rcuSelftest) assert(logs.includes("[LQEMU] RCU recursive drain selftest callbacks=128"), `reload ${i} recursive callbacks completed`);
    if (tcgRelease) assert(/TCG executable cache released bytes=[1-9]\d*; JIT unregistered/.test(logs), `reload ${i} executable cache released`);
    if (tcgReleaseRequested && !rcuStop) assert(!logs.includes("TCG executable cache released"), `reload ${i} TCG release requires completed RCU join`);
    cpuRetired(logs, `reload ${i}`);
    await c.run();
  }
  await b.start(); assert(await b.waitFor("[PRONTO]", 15000), "last firmware ready");
  verifyFirmware(b, "last");
  await c.pause(); await c.stopSimulation(20000);
  const finalLogs = await readStoppedLogs(b.mcu);
  if (rcuStop) assert(finalLogs.includes("[LQEMU] RCU callbacks drained and thread joined; pending=0"), "final paused session callback thread joined");
  if (tcgRelease) assert(/TCG executable cache released bytes=[1-9]\d*; JIT unregistered/.test(finalLogs), "final paused session executable cache released");
  cpuRetired(finalLogs, "final paused session");
  if (expectContextRelease) assert(finalLogs.includes("TCG owner context detached"), "final paused owner TLS detached");
  const log = s.log();
  const created = (log.match(/\[LQEMU_HOST\] fibra criada/g) ?? []).length;
  const finished = (log.match(/\[LQEMU_HOST\] fibra finalizada/g) ?? []).length;
  assert(created === rounds + (expectOwnerCleanup ? 2 : 1) && finished === created,
    "every created fiber exited, including paused session shutdown and any negotiated cleanup owner");
  const owners = [...log.matchAll(/\[LQEMU_HOST\] (fibra criada|fibra finalizada)[^\r\n]*thread=(\d+)/g)].map((m) => m[2]);
  assert(new Set(owners).size === 1, "creation and exit executed on the same owner thread");
  if (expectExitGateProbe) {
    const gate = [...log.matchAll(/\[LQEMU_EXIT_GATE_TEST\] (pending|resumed|drained) owner=(\d+)/g)];
    assert(gate.length === (rounds + 1) * 3 && gate.every((m, i) =>
      m[1] === ["pending", "resumed", "drained"][i % 3] && m[2] === owners[0]),
      "every held exit request drained after owner yielded to Core, on the same owner");
  }
  if (expectMainJoin) {
    const returned = (log.match(/\[LQEMU_HOST\] lqemu_main voltou/g) ?? []).length;
    const joined = (log.match(/\[LQEMU_HOST\] main thread joined/g) ?? []).length;
    assert(returned === rounds + 2 && joined === returned,
      "all native main threads joined, including never-started and final paused instances");
  }
  passed = true;
} catch (error) {
  checks.push({ passed: false, error: String(error?.message ?? error) });
} finally {
  const log = s.log();
  const report = { scope: expectContextRelease ? "experimental translator context/pool/map/argument retirement; CPUs, RAM, other metadata and module remain" : cpuTcgRelease ? "experimental CPU TCG/TLB retirement plus code-cache release; CPU/context/RAM/module remain" : tcgRelease ? "experimental fiber/RCU exit and executable TCG cache release; module and other resources remain" : rcuStop ? "experimental cooperative fiber/reader exit and callback thread join; module and TCG allocation remain" : "cooperative owner-thread fiber/RCU-reader exit; module, callback RCU thread and TCG allocation remain", passed, rounds, rcuStop, rcuSelftest, tcgRelease, tcgReleaseRequested, cpuTcgRelease, cpuTcgReleaseRequested, cpuTcgSelftest, checks,
    binary: { exe, exeSha256: sha(exe), dllSha256: sha(join(dirname(exe), "lqemu-arm.dll")) },
    coreSha256: sha(resolve(option("core", "core/build/Release/lasecsimul-core.exe"))),
    stoppedLogs, firmwareTests, expectFirmwareTests, expectExitGateProbe, expectMainJoin, expectContextRelease, contextReleaseRequested, contextSelftest, expectOwnerCleanup, ownerCleanupSelftest,
    expectCpuWorkDrain, cpuWorkSelftest, expectIoCleanup, ioCleanupRequested,
    fixtureSha256: sha(new URL(import.meta.url)),
    logSha256: createHash("sha256").update(log).digest("hex"),
    lifecycle: log.split(/\r?\n/).filter((line) => line.includes("[LQEMU_HOST]")),
    ownedLifecycle: log.split(/\r?\n/).filter((line) => line.includes("[LQEMU_OWNED]")),
    exitGateLifecycle: log.split(/\r?\n/).filter((line) => line.includes("[LQEMU_EXIT_GATE_TEST]")) };
  writeFileSync(option("saida"), JSON.stringify(report, null, 2) + "\n");
  s.stop();
  console.log(`fiber exit: ${passed ? "OK" : "FAILED"}, ${checks.length} checks`);
  process.exitCode = passed ? 0 : 1;
}
