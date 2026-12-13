// Abre o VSIX FINAL num VS Code limpo no Linux, como um usuário: instala, abre um projeto com resistor e ESP32,
// inicia, confere que o ESP32 roda, para e fecha sem deixar processo. Precisa de tela (no CI: xvfb-run).
// Uso: node test/e2e/run-packaged-linux-e2e.cjs <arquivo.vsix> [merged.bin do ESP32]
// Fotos da tela em test/e2e/artifacts/packaged-linux.
const { spawn, execFileSync, spawnSync } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { chromium } = require("@playwright/test");
const { downloadAndUnzipVSCode, resolveCliPathFromVSCodeExecutablePath } = require("@vscode/test-electron");

const repoRoot = path.resolve(__dirname, "../../..");
const vsix = path.resolve(process.argv[2] || "");
const firmware = path.resolve(process.argv[3] || path.join(repoRoot, "vnext_prototype", "runtime_inputs", "mwdt_behavior", "merged.bin"));
const artifacts = path.join(__dirname, "artifacts", "packaged-linux");
const work = fs.mkdtempSync(path.join(os.tmpdir(), "LasecSimul VS Code "));
const userData = path.join(work, "user-data");
const extensionsDir = path.join(work, "extensions");

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
async function until(what, seconds, probe) {
  for (const end = Date.now() + seconds * 1000; Date.now() < end; await sleep(250)) {
    const value = await probe();
    if (value) return value;
  }
  throw new Error(`não aconteceu em ${seconds} s: ${what}`);
}
const step = (text) => console.log(`ok   ${text}`);

/** Processos desta instalação: o caminho da pasta temporária aparece na linha de comando de todos. */
function processes(name) {
  const listed = spawnSync("ps", ["-eo", "pid=,args="], { encoding: "utf8" }).stdout.split("\n");
  return listed.filter((line) => line.includes(extensionsDir) && line.includes(name));
}

/** Canal de saída do LasecSimul e erros do host de extensões, que o VS Code grava no perfil. */
function extensionLogs() {
  const root = path.join(userData, "logs");
  const files = fs.existsSync(root) ? fs.readdirSync(root, { recursive: true }).map((name) => path.join(root, String(name))) : [];
  return files.filter((file) => /LasecSimul|exthost\.log$/i.test(path.basename(file)) && fs.statSync(file).isFile())
    .map((file) => `--- ${path.basename(file)}\n${fs.readFileSync(file, "utf8").split("\n").slice(-40).join("\n")}`).join("\n");
}

function writeProject() {
  const file = path.join(work, "placa.lsproj");
  const visual = (x, y) => ({ x, y, rotation: 0 });
  const port = (componentId, pinId) => ({ kind: "port", componentId, pinId });
  fs.writeFileSync(file, JSON.stringify({
    schemaVersion: 2,
    components: [
      { id: "v1", typeId: "sources.dc_voltage", label: "V1", properties: { voltage: 5 }, visual: visual(120, 160) },
      { id: "r1", typeId: "passive.resistor", label: "R1", properties: { resistance: 1000 }, visual: visual(280, 160) },
      { id: "gnd1", typeId: "other.ground", label: "GND", properties: {}, visual: visual(120, 280) },
      { id: "esp", typeId: "subcircuits.esp32_devkitc_v4", label: "ESP32", properties: { __ui_exposedMcu_mcu1_firmwarePath: firmware }, visual: visual(480, 120) },
    ],
    topology: {
      revision: 0,
      nodes: [],
      conductors: [
        { id: "w1", from: port("v1", "pin-1"), to: port("r1", "pin-1"), vertices: [] },
        { id: "w2", from: port("r1", "pin-2"), to: port("gnd1", "pin"), vertices: [] },
        { id: "w3", from: port("v1", "pin-2"), to: port("gnd1", "pin"), vertices: [] },
      ],
    },
    visual: { viewport: { x: 0, y: 0, zoom: 1 } },
    simulationSettings: {},
  }));
  return file;
}

(async () => {
  if (!fs.existsSync(vsix)) throw new Error(`VSIX não encontrado: ${vsix}`);
  if (!fs.existsSync(firmware)) throw new Error(`firmware não encontrado: ${firmware}`);
  fs.mkdirSync(artifacts, { recursive: true });
  const executable = process.env.VSCODE_EXECUTABLE_PATH || await downloadAndUnzipVSCode("stable");
  const cli = resolveCliPathFromVSCodeExecutablePath(executable);
  const installed = execFileSync(cli, ["--no-sandbox", "--user-data-dir", userData, "--extensions-dir", extensionsDir,
    "--install-extension", vsix, "--force"], { encoding: "utf8" });
  step(`VSIX instalado no VS Code: ${installed.trim().split("\n").pop()}`);

  const port = 9800 + Math.floor(Math.random() * 100);
  const env = { ...process.env, LASECSIMUL_E2E: "1", LASECSIMUL_E2E_FIXTURE: writeProject() };
  delete env.ELECTRON_RUN_AS_NODE;
  let output = "";
  const code = spawn(executable, [`--remote-debugging-port=${port}`, `--user-data-dir=${userData}`, `--extensions-dir=${extensionsDir}`,
    "--no-sandbox", "--disable-gpu", "--disable-workspace-trust", "--disable-updates", "--skip-welcome", "--skip-release-notes", "--new-window"],
  { env, stdio: ["ignore", "pipe", "pipe"] });
  for (const stream of [code.stdout, code.stderr]) stream.on("data", (chunk) => { output += chunk; });

  let browser, workbench;
  try {
    browser = await until("VS Code aceitar conexão", 60, () => chromium.connectOverCDP(`http://127.0.0.1:${port}`).catch(() => undefined));
    const pages = () => browser.contexts().flatMap((context) => context.pages());
    workbench = await until("janela do VS Code", 60, () => pages().find((page) => page.url().includes("workbench")));
    await workbench.setViewportSize({ width: 1440, height: 900 });
    const activity = workbench.locator('.activitybar [aria-label*="LasecSimul"]').first();
    await activity.waitFor({ state: "visible", timeout: 60_000 });
    await activity.click();
    step("extensão ativada");

    const componentsIn = (frame) => frame.locator(".component").count().catch(() => 0);
    const schematic = await until("esquemático com os 4 componentes", 120, async () => {
      for (const frame of workbench.frames()) if (frame !== workbench.mainFrame() && await componentsIn(frame) >= 4) return frame;
      return undefined;
    });
    await until("os 3 fios do circuito", 30, async () => await schematic.locator("polyline[data-wire-id]").count() >= 3);
    step("esquemático aberto com os componentes e os fios");
    await until("lista de componentes na barra lateral", 60, async () => {
      for (const frame of workbench.frames()) {
        if (frame === schematic || frame === workbench.mainFrame()) continue;
        if (/Resistor/i.test(await frame.locator("body").innerText().catch(() => ""))) return true;
      }
      return (await workbench.locator(".sidebar").innerText().catch(() => "")).match(/Passiv|Resistor|Fontes|Sources/i);
    });
    step("paleta carregada");
    await until("Core empacotado em execução", 60, () => processes("lasecsimul-core").length > 0);
    step("Core em execução");
    await workbench.screenshot({ path: path.join(artifacts, "1-parado.png") });

    await schematic.evaluate(() => {
      window.__ratios = [];
      window.addEventListener("message", ({ data }) => { if (data?.type === "mcuRealTimeRatio" && data.rate) window.__ratios.push(data.rate); });
    });
    await schematic.locator(".appbar__button--start").click();
    await until("QEMU do ESP32 em execução", 90, () => processes("qemu-system-xtensa").length > 0);
    await sleep(8000);
    const ratios = await schematic.evaluate(() => window.__ratios);
    await workbench.screenshot({ path: path.join(artifacts, "2-rodando.png") });
    if (processes("qemu-system-xtensa").length !== 1) throw new Error("o QEMU do ESP32 não ficou em execução");
    if (!ratios.length) throw new Error("a tela não recebeu o ritmo do ESP32");
    const mean = ratios.reduce((sum, rate) => sum + rate, 0) / ratios.length;
    // O firmware padrão mexe num registrador sem parar e anda a uns 5% do tempo real, no Windows também.
    if (mean < 0.01) throw new Error(`a tela mostra o ESP32 parado: ${ratios.map((rate) => rate.toFixed(2)).join(", ")}`);
    step(`ESP32 em execução; ritmo em relação ao tempo real: ${ratios.slice(-3).map((rate) => rate.toFixed(2)).join(", ")}`);

    await schematic.locator(".appbar__button--stop").click();
    await until("QEMU encerrado ao parar", 30, () => processes("qemu-system-xtensa").length === 0);
    await workbench.screenshot({ path: path.join(artifacts, "3-parado-de-novo.png") });
    step("parou sem deixar QEMU");
  } catch (error) {
    await workbench?.screenshot({ path: path.join(artifacts, "falha.png") }).catch(() => undefined);
    console.error(output.slice(-1500));
    console.error(extensionLogs());
    console.error(processes("").join("\n"));
    throw error;
  } finally {
    await browser?.close().catch(() => undefined);
    code.kill();
  }
  await until("Core encerrado ao fechar o VS Code", 30, () => processes("lasecsimul-core").length === 0);
  step("fechou sem deixar processo");
  fs.rmSync(work, { recursive: true, force: true });
})().catch((error) => {
  console.error(`FALHOU: ${error.message}`);
  process.exitCode = 1;
});
