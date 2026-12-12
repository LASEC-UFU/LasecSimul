// ritmo.cjs <firmware> [qemu] [segundos] : liga so' o ESP32 pelo Core e imprime, por segundo, simulacao e MCU
const path = require("path"), { spawn } = require("child_process");
const repo = process.env.REPO || "C:/SourceCode/LasecSimul", exe = process.platform === "win32" ? ".exe" : "";
const { CoreClient } = require(path.join(repo, "extension/out/ipc/CoreClient.js"));
const [firmware, qemu = path.join(repo, `devices/qemu-esp32/bin/qemu-system-xtensa${exe}`), seconds = "8"] = process.argv.slice(2);
const core = process.env.CORE || path.join(repo, "core/build/Release/lasecsimul-core" + exe);
const pipe = `lasecsimul-ritmo-${process.pid}`;
const child = spawn(core, ["--pipe", pipe], { cwd: repo, windowsHide: true, env: { ...process.env, LASECSIMUL_NETWORK_MODE: process.env.LASECSIMUL_NETWORK_MODE || "isolated" }, stdio: ["ignore", "pipe", "pipe"] });
let log = ""; child.stdout.on("data", (d) => { log += d; }); child.stderr.on("data", (d) => { log += d; });
(async () => {
  const c = new CoreClient(pipe, { requestTimeoutMs: 30000 });
  await c.start();
  await c.loadDeviceLibrary(path.join(repo, "devices/library.json"));
  await c.loadDeviceLibrary(path.join(repo, "mcu-adapters/library.json"));
  await c.registerAdhocSubcircuitDefinition(path.join(repo, "subcircuits/esp32_devkitc_v4.lssubcircuit"));
  const catalog = await c.getPropertySchemas();
  const board = await c.addComponent("subcircuits.esp32_devkitc_v4", {}, (catalog.pinIdsByTypeId["subcircuits.esp32_devkitc_v4"] || []).map((id) => ({ id, x: 0, y: 0 })), "esp", ["ESP32"]);
  const mcu = board.primaryMcuInstanceId ?? await c.getSubcircuitChildInstanceId(board.instanceId, "mcu1");
  if (process.env.RATE) await c.setSimulationConfig({ realTimeRate: Number(process.env.RATE) });
  await c.run();
  await new Promise((r) => setTimeout(r, Number(process.env.ATRASO || 0)));
  await c.loadMcuFirmware(mcu, firmware, qemu);
  let last = { wall: Date.now(), ...(await c.getSimulationTime()) };
  for (let i = 0; i < Number(seconds); ++i) {
    await new Promise((r) => setTimeout(r, 1000));
    const now = { wall: Date.now(), ...(await c.getSimulationTime()) }, ms = (now.wall - last.wall) * 1e6;
    console.log(`simulacao ${((now.simulatedNs - last.simulatedNs) / ms).toFixed(2)}  mcu ${(((now.mcuVirtualNs ?? 0) - (last.mcuVirtualNs ?? 0)) / ms).toFixed(2)}`);
    if (i > 0 && now.simulatedNs === last.simulatedNs) {
      console.log("TRAVOU");
      const { execSync } = require("child_process");
      const qemuPid = execSync(`pgrep -P ${child.pid} qemu || true`).toString().trim();
      for (const pid of [child.pid, qemuPid].filter(Boolean)) {
        try { console.log(execSync(`sudo gdb -p ${pid} -batch -ex "thread apply all bt 14" 2>/dev/null`, { maxBuffer: 1 << 26 }).toString()); } catch (e) { console.log("gdb", String(e).slice(0, 200)); }
      }
      break;
    }
    last = now;
  }
  const logs = await (c.getMcuLogs ? c.getMcuLogs(mcu) : c.getQemuLogs ? c.getQemuLogs(mcu) : "").catch?.(() => "") ?? "";
  if (process.env.LOGS) console.log(typeof logs === "string" ? logs.slice(-1500) : JSON.stringify(logs).slice(-1500));
  await c.stop?.();
  child.kill(); process.exit(0);
})().catch((e) => { console.error(e, log.slice(-800)); child.kill(); process.exit(1); });
