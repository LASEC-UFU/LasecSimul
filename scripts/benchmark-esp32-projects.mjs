// Ritmo da simulação de projetos com ESP32 (segundos simulados por segundo real), sem janela: abre cada
// .lsproj no Core, roda o firmware no QEMU e mede. Serve para achar regressão de velocidade em
// qualquer dispositivo (displays SPI/I2C, conversores, saídas PWM...).
//
// Uso:
//   node scripts/benchmark-esp32-projects.mjs [opções] <projeto.lsproj>=<merged.bin> [...]
// Opções:
//   --seconds=n      duração da medição de cada caso (padrão 10)
//   --rate=n         ritmo pedido ao Core: 1 = tempo real (padrão), 0 = o mais rápido que der
//   --without=tipo   tira do circuito os componentes deste tipo (pode repetir); --without=all deixa só a placa
//   --qemu=exe --core=exe --adapters=mcu-adapters/library.json (de outra versão, para comparar)
//   --board=esp32s3  a placa de um caso "-=<merged.bin>", só a placa, sem projeto (padrão esp32)
// Saída por caso: média, o pior segundo e o processador usado pelo Core e pelo QEMU.
// No Windows, rode com as DLLs do QEMU acessíveis (as da pasta devices/qemu-esp32/bin bastam).
import { spawn, execFileSync } from "node:child_process";
import { createRequire } from "node:module";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const require = createRequire(import.meta.url);
const { CoreClient } = require(path.join(repo, "extension", "out", "ipc", "CoreClient.js"));
const exe = process.platform === "win32" ? ".exe" : "";

const options = { seconds: 10, rate: 1, without: [], qemu: path.join(repo, "devices", "qemu-esp32", "bin", `qemu-system-xtensa${exe}`) };
const releaseCore = path.join(repo, "core", "build", "Release", `lasecsimul-core${exe}`);
options.core = fs.existsSync(releaseCore) ? releaseCore : path.join(repo, "core", "build", `lasecsimul-core${exe}`);
const cases = [];
for (const arg of process.argv.slice(2)) {
  const option = /^--(\w+)=(.*)$/.exec(arg);
  if (option) {
    if (option[1] === "without") options.without.push(option[2]);
    else options[option[1]] = ["seconds", "rate"].includes(option[1]) ? Number(option[2]) : option[2];
  } else {
    const at = arg.lastIndexOf("=");
    cases.push({ project: arg.slice(0, at), firmware: arg.slice(at + 1) });
  }
}

options.qemu = path.resolve(options.qemu);
for (const item of cases) item.firmware = path.resolve(item.firmware);

// As placas com um chip da família ESP32 que o LasecSimul tem, pelo arquivo do subcircuito.
const BOARDS = { esp32: "esp32_devkitc_v4", esp32s3: "esp32_s3_devkitc_1" };
const boardType = (chip) => JSON.parse(fs.readFileSync(path.join(repo, "subcircuits", `${BOARDS[chip]}.lssubcircuit`), "utf8")).typeId;
const boardTypes = new Map(Object.keys(BOARDS).map((chip) => [boardType(chip), BOARDS[chip]]));
const boardOnly = { components: [{ id: "esp", typeId: boardType(options.board ?? "esp32"), properties: {} }], topology: { conductors: [] } };

function cpuSeconds(pid) {
  try {
    if (process.platform === "win32") {
      const out = execFileSync("powershell", ["-NoProfile", "-Command",
        `(Get-Process -Id ${pid}).CPU; (Get-CimInstance Win32_Process -Filter 'ParentProcessId=${pid}' | % { (Get-Process -Id $_.ProcessId).CPU } | Measure-Object -Sum).Sum`], { windowsHide: true, encoding: "utf8" });
      return out.trim().split(/\r?\n/).map((v) => Number(v.replace(",", ".")) || 0);
    }
    const ticks = (p) => { const f = fs.readFileSync(`/proc/${p}/stat`, "utf8").split(") ")[1].split(" "); return (Number(f[11]) + Number(f[12])) / 100; };
    const children = execFileSync("pgrep", ["-P", String(pid)], { encoding: "utf8" }).trim().split(/\s+/);
    return [ticks(pid), children.reduce((sum, p) => sum + ticks(p), 0)];
  } catch { return [NaN, NaN]; }
}

async function measure({ project: projectPath, firmware }) {
  const project = projectPath === "-" ? boardOnly : JSON.parse(fs.readFileSync(projectPath, "utf8"));
  const pipe = `lasecsimul-bench-${process.pid}-${Date.now()}`;
  const core = spawn(options.core, ["--pipe", pipe], {
    cwd: repo, windowsHide: true, stdio: ["ignore", "pipe", "pipe"],
    env: { LASECSIMUL_MCU_TRANSPORT: "VNEXT_B", LASECSIMUL_NETWORK_MODE: "isolated", ...process.env },
  });
  let log = "";
  core.stdout.on("data", (d) => { log += d; });
  core.stderr.on("data", (d) => { log += d; });
  try {
    const client = new CoreClient(pipe, { requestTimeoutMs: 30000 });
    await client.start();
    await client.loadDeviceLibrary(path.join(repo, "devices", "library.json"));
    await client.loadDeviceLibrary(path.resolve(options.adapters ?? path.join(repo, "mcu-adapters", "library.json")));
    for (const file of new Set(project.components.map((c) => boardTypes.get(c.typeId)).filter(Boolean)))
      await client.registerAdhocSubcircuitDefinition(path.join(repo, "subcircuits", `${file}.lssubcircuit`));
    const catalog = await client.getPropertySchemas();
    const instances = new Map();
    let mcu;
    for (const c of project.components) {
      const isBoard = boardTypes.has(c.typeId);
      if (!isBoard && (options.without.includes("all") || options.without.includes(c.typeId))) continue;
      const pins = (catalog.pinIdsByTypeId[c.typeId] ?? []).map((id) => ({ id, x: 0, y: 0 }));
      const props = Object.fromEntries(Object.entries(c.properties ?? {}).filter(([k]) => !k.startsWith("__ui_")));
      const added = await client.addComponent(c.typeId, props, pins, c.id, c.label ? [c.label] : []);
      instances.set(c.id, added);
      if (c.typeId === "connectors.tunnel" && c.properties?.name)
        await client.setTunnelName(added.instanceId, pins[0]?.id ?? "pin", "", String(c.properties.name));
      if (isBoard) mcu = added.primaryMcuInstanceId ?? await client.getSubcircuitChildInstanceId(added.instanceId, "mcu1");
    }
    const endpoint = (ep) => {
      const added = instances.get(ep.componentId);
      return added && (added.exposedPins ? added.exposedPins[ep.pinId] : { instanceId: added.instanceId, pinId: ep.pinId });
    };
    for (const wire of project.topology.conductors) {
      const a = endpoint(wire.from), b = endpoint(wire.to);
      if (a && b) await client.connectWire(a.instanceId, a.pinId, b.instanceId, b.pinId);
    }
    // Os mesmos valores que a extensão envia (extension/src/core/coreLifecycle.ts).
    await client.setSimulationConfig({
      targetStepUs: 0, realTimeRate: options.rate, maxNonLinearIterations: 0, performanceProfiling: Boolean(process.env.COUNTS),
      integrationMethod: "automatic", adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1,
      maximumStepNs: 100000, relativeTolerance: 1e-4, absoluteTolerance: 1e-9,
    });
    await client.run();
    await client.loadMcuFirmware(mcu, firmware, options.qemu);
    const sample = async () => ({ wall: performance.now() / 1000, sim: ((t) => (t.mcuVirtualNs ?? t.simulatedNs) / 1e9)(await client.getSimulationTime()) });
    let last = await sample();
    if (process.env.COUNTS) await client.resetPerformanceMetrics();
    const first = last, cpu0 = cpuSeconds(core.pid), rates = [];
    for (let i = 0; i < options.seconds; ++i) {
      await new Promise((r) => setTimeout(r, 1000));
      const now = await sample();
      rates.push((now.sim - last.sim) / (now.wall - last.wall));
      last = now;
    }
    const cpu1 = cpuSeconds(core.pid), span = last.wall - first.wall;
    if (process.env.COUNTS) {
      // COUNTS=1: o trabalho do Core por segundo simulado (a contagem custa um pouco de velocidade).
      const m = await client.getPerformanceMetrics(), simulated = last.sim - first.sim;
      const perSecond = (v) => `${(v / simulated / 1000).toFixed(1)}k`, ms = (v) => `${(v / simulated / 1e6).toFixed(0)} ms`;
      console.log(`   Core por segundo simulado: eventos ${perSecond(m.eventsProcessed)}, passos ${perSecond(m.timeSteps)}, ` +
        `assentar ${perSecond(m.settleIterations)} (${ms(m.settleNanoseconds)}), estampas ${perSecond(m.componentStamps)} ` +
        `(${ms(m.deviceStampNanoseconds)}), soluções ${perSecond(m.solverCalls)} (${ms(m.solverNanoseconds)}), ` +
        `esperas ${perSecond(m.advanceLimitWaitCount)} (${ms(m.advanceLimitWaitNanoseconds)}), ` +
        `dormindo ${ms(m.pacingSleepNanoseconds + m.lockstepIdleWaitNanoseconds)}`);
    }
    if (process.env.VERBOSE) {
      console.log("   por segundo:", rates.map((r) => r.toFixed(3)).join(" "));
      // Com LASECSIMUL_LOCKSTEP_TRACE=1: quantas esperas entre o QEMU e o Core, e por qual motivo.
      const logs = `${await client.getMcuLogs(mcu)}\n${log}`.split(/\r?\n/);
      // LOG=texto: também as linhas com esse texto (ex.: "[I2C fast-path]" com LASECSIMUL_I2C_FASTPATH_TRACE=1).
      for (const tag of ["[LOCKSTEP]", "[RT]", "[LOCKSTEP_CORE]", ...(process.env.LOG ? [process.env.LOG] : [])])
        for (const line of logs.filter((l) => l.includes(tag)).slice(-Number(process.env.VERBOSE))) console.log("  ", line);
    }
    return { mean: (last.sim - first.sim) / span, worst: Math.min(...rates.slice(1)), core: (cpu1[0] - cpu0[0]) / span, qemu: (cpu1[1] - cpu0[1]) / span };
  } catch (error) {
    return { error: `${error}\n${log.slice(-600)}` };
  } finally {
    core.kill();
  }
}

for (const item of cases) {
  const name = item.project === "-" ? `(só a placa) ${path.basename(path.dirname(path.dirname(item.firmware)))}` : path.relative(path.resolve(item.project, "..", "..", ".."), item.project);
  const r = await measure(item);
  console.log(r.error ? `${name}: ERRO ${r.error}`
    : `${name.padEnd(62)} média ${r.mean.toFixed(3)}x  pior segundo ${r.worst.toFixed(3)}x  Core ${(100 * r.core).toFixed(0)}%  QEMU ${(100 * r.qemu).toFixed(0)}%`);
}
process.exit(0);
