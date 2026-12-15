#!/usr/bin/env node
// softAP de ponta a ponta (docs/74, "Ponto de acesso"): duas ESP32 na mesma simulacao, uma em WiFi.softAP("AulaAP") com um
// servidor HTTP, a outra entra no AP com a senha e faz GET em 192.168.4.1. Roda cada arranjo: os dois classicos, o S3 como AP,
// o S3 como estacao e o AP com a estacao no laboratorio (WIFI_AP_STA).
//
//   node scripts/test-softap.mjs [--qemu <exe>] [--core <exe>] [--gateway <exe>] [--port 9112] [--firmware-dir <pasta>]
//
// O gateway de teste roda sem TAP, numa porta so' dele: o da maquina (porta 9011, dono da TAP) nao e' tocado. Sem --gateway, ele
// e' compilado de packaging/windows-network-gateway numa pasta temporaria (Windows). Os firmwares:
//   pio run -d vnext_prototype/guest_softap
import { execFileSync, spawn } from "node:child_process";
import { existsSync, mkdtempSync } from "node:fs";
import { createRequire } from "node:module";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const { CoreClient } = createRequire(import.meta.url)(path.join(root, "extension/out/ipc/CoreClient.js"));
const argv = process.argv.slice(2);
const option = (name, fallback) => (argv.includes(`--${name}`) ? argv[argv.indexOf(`--${name}`) + 1] : fallback);
const exe = process.platform === "win32" ? ".exe" : "";
const qemu = path.resolve(root, option("qemu", `devices/qemu-esp32/bin/qemu-system-xtensa${exe}`));
const coreExe = path.resolve(root, option("core", `core/build/Release/lasecsimul-core${exe}`));
const firmwareDir = path.resolve(root, option("firmware-dir", "vnext_prototype/guest_softap/.pio/build"));
const port = Number(option("port", "9112"));
const seconds = Number(option("seconds", "90"));
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const SUBCIRCUIT = { esp32: "esp32_devkitc_v4", esp32s3: "esp32_s3_devkitc_1" };
const CASES = [
  { name: "esp32 AP, esp32 estacao", ap: ["esp32", "ap"], sta: ["esp32", "sta"] },
  { name: "esp32s3 AP, esp32 estacao", ap: ["esp32s3", "ap_s3"], sta: ["esp32", "sta"] },
  { name: "esp32 AP, esp32s3 estacao", ap: ["esp32", "ap"], sta: ["esp32s3", "sta_s3"] },
  { name: "AP e estacao no laboratorio (WIFI_AP_STA)", ap: ["esp32", "apsta"], sta: ["esp32", "sta"], labStation: true },
];
for (const image of new Set(CASES.flatMap((c) => [c.ap[1], c.sta[1]])))
  if (!existsSync(path.join(firmwareDir, image, "merged.bin")))
    throw new Error(`Falta ${image}/merged.bin. Compile com: pio run -d vnext_prototype/guest_softap`);

let gateway = option("gateway");
if (!gateway) {
  if (process.platform !== "win32") throw new Error("--gateway: no Linux o gateway e' o Core (o teste da logica e' o softap_networks)");
  const out = mkdtempSync(path.join(os.tmpdir(), "lasecsimul-gateway-"));
  execFileSync("dotnet", ["build", "-c", "Release", "-o", out, path.join(root, "packaging/windows-network-gateway")], { stdio: "ignore" });
  gateway = path.join(out, "LasecSimul.NetworkGateway.exe");
}

async function whenFree(request) {
  for (let attempt = 0; ; attempt++) {
    try { return await request(); } catch (error) {
      if ((error?.code !== "busy" && !/ocupada/.test(String(error?.message))) || attempt >= 200) throw error;
      await sleep(10);
    }
  }
}

async function runCase(testCase) {
  let gatewayLog = "", coreLog = "";
  const gw = spawn(gateway, ["--port", String(port), "--no-tap"], { windowsHide: true });
  gw.stdout.on("data", (d) => { gatewayLog += d; });
  gw.stderr.on("data", (d) => { gatewayLog += d; });
  await sleep(1500);
  const pipe = `lasecsimul-softap-${process.pid}-${Date.now()}`;
  const core = spawn(coreExe, ["--pipe", pipe], {
    cwd: root, windowsHide: true, stdio: ["ignore", "pipe", "pipe"],
    env: { ...process.env, LASECSIMUL_MCU_TRANSPORT: "VNEXT_B", LASECSIMUL_NETWORK_MODE: "enabled", LASECSIMUL_GATEWAY_PORT: String(port) },
  });
  core.stdout.on("data", (d) => { coreLog += d; });
  core.stderr.on("data", (d) => { coreLog += d; });
  const boards = [];
  let ok = false;
  try {
    const client = new CoreClient(pipe, { requestTimeoutMs: 60000 });
    await client.start();
    await client.loadDeviceLibrary(path.join(root, "devices/library.json"));
    await client.loadDeviceLibrary(path.join(root, "mcu-adapters/library.json"));
    for (const chip of new Set([testCase.ap[0], testCase.sta[0]]))
      await client.registerAdhocSubcircuitDefinition(path.join(root, "subcircuits", `${SUBCIRCUIT[chip]}.lssubcircuit`));
    for (const [role, [chip, image]] of [["ap", testCase.ap], ["sta", testCase.sta]]) {
      const added = await client.addComponent(`subcircuits.${SUBCIRCUIT[chip]}`, {}, [], `placa-${role}`, []);
      const mcu = added.primaryMcuInstanceId ?? await client.getSubcircuitChildInstanceId(added.instanceId, "mcu1");
      boards.push({ role, mcu, image, text: "" });
    }
    await client.setSimulationConfig({
      targetStepUs: 0, realTimeRate: 1, maxNonLinearIterations: 0, performanceProfiling: false, integrationMethod: "automatic",
      adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1, maximumStepNs: 100000, relativeTolerance: 1e-4, absoluteTolerance: 1e-9,
    });
    await client.run();
    for (const board of boards) await client.loadMcuFirmware(board.mcu, path.join(firmwareDir, board.image, "merged.bin"), qemu);
    const [ap, sta] = boards;
    const started = Date.now();
    while (Date.now() - started < seconds * 1000) {
      for (const board of boards) {
        const hex = await whenFree(() => client.getProperty(board.mcu, "uart0_tx_monitor_hex"));
        if (hex) board.text += Buffer.from(String(hex), "hex").toString("latin1");
      }
      ok = /\[STA\] GET 200 ola do AP/.test(sta.text) && /\[AP\] GET \/ de 192\.168\.4\./.test(ap.text) &&
        (!testCase.labStation || /\[APSTA\] estacao no laboratorio ip 10\.42\./.test(ap.text));
      if (ok) break;
      await sleep(200);
    }
    const logs = String(await client.getMcuLogs(ap.mcu));
    const lab = /softAP '[^']*': from the computer, (http:\/\/\S+)/.exec(logs)?.[1];
    console.log(`  ${ok ? "ok    " : "FALHOU"} ${testCase.name}${lab ? ` (o computador chega em ${lab})` : ""}`);
    if (!ok) {
      for (const board of boards) console.log(`---- ${board.role}\n${board.text.slice(-600)}`);
      console.log(`---- log do AP\n${logs.slice(-1500)}\n---- gateway\n${gatewayLog.slice(-1500)}`);
    }
    await client.stopSimulation(20000);
  } catch (error) {
    console.log(`  FALHOU ${testCase.name}: ${error}\n${coreLog.slice(-1500)}`);
  } finally {
    core.kill();
    await sleep(500);
    gw.kill();
  }
  return ok;
}

let failures = 0;
for (const testCase of CASES) if (!await runCase(testCase)) failures++;
console.log(failures ? `${failures} arranjo(s) falharam` : "tudo certo");
process.exitCode = failures ? 1 : 0;
