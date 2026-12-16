// Depura o firmware de um ESP32 ou de um STM32 num VS Code de verdade, pelo caminho do usuário: menu do componente,
// breakpoint, passo, continuar, reiniciar, parar -- e confere que o circuito mostra cada linha executada.
//   node test/e2e/run-gdb-debug-e2e.cjs [esp32|stm32f405]
// LASECSIMUL_GDB_PROJECT=<pasta do firmware compilado: o projeto PlatformIO guest_blink_gpio13, ou o guest_stm32_blink>
// LASECSIMUL_GDB_QEMU=<outro QEMU>  LASECSIMUL_GDB_PATH=<o GDB, em vez do que a extensão acha>
// LASECSIMUL_GDB_CPPTOOLS=<pasta da extensão C/C++> (padrão: a mais nova instalada neste computador)
// VSCODE_EXECUTABLE_PATH=<Code>. Fotos em test/e2e/artifacts/gdb-debug.
const { chromium } = require("@playwright/test");
const { spawn } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");

const extensionPath = path.resolve(__dirname, "../..");
// O mesmo programa em cada chip: prepara o pino, acende, espera 500 ms, apaga, espera.
const CHIPS = {
  esp32: {
    project: "guest_blink_gpio13", source: "main.cpp", firmware: [".pio", "build", "esp32dev", "merged.bin"],
    component: { typeId: "subcircuits.esp32_devkitc_v4", label: "ESP32" }, firmwareProperty: "__ui_exposedMcu_mcu1_firmwarePath",
    qemuProperty: "__ui_exposedMcu_mcu1_qemuBinaryOverride", port: "G13", pin: "GPIO13", entry: "setup()", delayFile: /esp32-hal/,
  },
  stm32f405: {
    project: "guest_stm32_blink", source: "main.c", firmware: ["build", "blink.elf"],
    component: { typeId: "st.stm32f405", label: "STM32F405" }, firmwareProperty: "firmwarePath",
    qemuProperty: "qemuBinaryOverride", port: "PB0", pin: "PB0", entry: "main()", delayFile: /blink\.c/,
  },
};
const chip = CHIPS[process.argv[2] || "esp32"];
if (!chip) throw new Error(`chip desconhecido: ${process.argv[2]} (${Object.keys(CHIPS).join(", ")})`);
const firmwareProject = path.resolve(process.env.LASECSIMUL_GDB_PROJECT || path.join(extensionPath, "../vnext_prototype", chip.project));
const source = path.join(firmwareProject, "src", chip.source);
const firmware = path.join(firmwareProject, ...chip.firmware);
const executable = process.env.VSCODE_EXECUTABLE_PATH
  || path.join(extensionPath, ".vscode-test", "vscode-win32-x64-archive-1.128.0", "Code.exe");
const artifacts = path.join(__dirname, "artifacts", `gdb-debug-${process.argv[2] || "esp32"}`);

const sourceLines = fs.readFileSync(source, "utf8").split(/\r?\n/);
const lineOf = (text) => sourceLines.findIndex((line) => line.includes(text)) + 1;
const LINE_HIGH = lineOf("HIGH"), LINE_LOW = lineOf("LOW"), LINE_SETUP = lineOf("pinMode(");

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
async function until(what, seconds, probe) {
  for (const end = Date.now() + seconds * 1000; Date.now() < end; await sleep(50)) {
    const value = await probe();
    if (value) return value;
  }
  throw new Error(`não aconteceu em ${seconds} s: ${what}`);
}
const started = Date.now();
const step = (text) => console.log(`ok   ${((Date.now() - started) / 1000).toFixed(1)} s  ${text}`);

function cppTools() {
  if (process.env.LASECSIMUL_GDB_CPPTOOLS) return process.env.LASECSIMUL_GDB_CPPTOOLS;
  const root = path.join(os.homedir(), ".vscode", "extensions");
  const found = fs.readdirSync(root).filter((name) => /^ms-vscode\.cpptools-\d/.test(name))
    .sort((a, b) => b.localeCompare(a, undefined, { numeric: true }))[0];
  if (!found) throw new Error("extensão C/C++ não instalada neste computador");
  return path.join(root, found);
}

function writeProject(directory) {
  const visual = (x, y) => ({ x, y, rotation: 0 });
  const port = (componentId, pinId) => ({ kind: "port", componentId, pinId });
  const file = path.join(directory, "depurar.lsproj");
  const properties = { [chip.firmwareProperty]: firmware };
  if (process.env.LASECSIMUL_GDB_QEMU) properties[chip.qemuProperty] = path.resolve(process.env.LASECSIMUL_GDB_QEMU);
  fs.writeFileSync(file, JSON.stringify({
    schemaVersion: 2,
    components: [
      { id: "placa", ...chip.component, properties, visual: visual(160, 120) },
      { id: "ponta", typeId: "meters.probe", label: chip.pin, properties: {}, visual: visual(480, 200) },
    ],
    topology: { revision: 0, nodes: [], conductors: [{ id: "w1", from: port("placa", chip.port), to: port("ponta", "pin-1"), vertices: [] }] },
    visual: { viewport: { x: 0, y: 0, zoom: 1 } },
    simulationSettings: {},
  }));
  return file;
}

(async () => {
  for (const file of [executable, source, firmware]) if (!fs.existsSync(file)) throw new Error(`não encontrado: ${file}`);
  fs.mkdirSync(artifacts, { recursive: true });
  const work = fs.mkdtempSync(path.join(os.tmpdir(), "LasecSimul GDB "));
  const userData = path.join(work, "user"), extensionsDir = path.join(work, "extensions");
  const tools = cppTools();
  fs.cpSync(tools, path.join(extensionsDir, path.basename(tools)), { recursive: true });
  fs.mkdirSync(path.join(userData, "User"), { recursive: true });
  fs.writeFileSync(path.join(userData, "User", "settings.json"), JSON.stringify({
    "C_Cpp.intelliSenseEngine": "disabled", "telemetry.telemetryLevel": "off", "debug.toolBarLocation": "floating",
    "window.dialogStyle": "custom", "lasecsimul.network.mode": "isolated",
    ...(process.env.LASECSIMUL_GDB_PATH ? { "lasecsimul.debug.gdbPath": path.resolve(process.env.LASECSIMUL_GDB_PATH) } : {}),
  }));

  const port = 9800 + Math.floor(Math.random() * 100);
  const env = { ...process.env, LASECSIMUL_E2E: "1", LASECSIMUL_E2E_FIXTURE: writeProject(work) };
  delete env.ELECTRON_RUN_AS_NODE;
  const code = spawn(executable, [`--remote-debugging-port=${port}`, `--user-data-dir=${userData}`, `--extensions-dir=${extensionsDir}`,
    `--extensionDevelopmentPath=${extensionPath}`, "--disable-workspace-trust", "--disable-updates", "--skip-welcome",
    "--skip-release-notes", "--disable-gpu", "--new-window"], { env, stdio: "ignore" });

  let browser, page;
  try {
    browser = await until("VS Code aceitar conexão", 60, () => chromium.connectOverCDP(`http://127.0.0.1:${port}`).catch(() => undefined));
    page = await until("janela do VS Code", 60, () => browser.contexts().flatMap((context) => context.pages()).find((item) => item.url().includes("workbench")));
    await page.setViewportSize({ width: 1600, height: 950 });
    const activity = page.locator('.activitybar [aria-label*="LasecSimul"]').first();
    await activity.waitFor({ state: "visible", timeout: 60_000 });
    await activity.click();
    const schematic = await until("esquemático com a placa", 120, async () => {
      for (const frame of page.frames())
        if (frame !== page.mainFrame() && await frame.locator('.component[data-component-id="ponta"], .component').count().catch(() => 0) >= 2) return frame;
      return undefined;
    });
    await schematic.evaluate(() => {
      window.__seen = { status: "stopped", statusCount: 0 };
      window.addEventListener("message", ({ data }) => {
        if (data?.type === "simulationStatus") { window.__seen.status = data.status; window.__seen.statusCount += 1; }
        if (data?.type === "wireVoltages" && data.voltagesByWireId?.w1 !== undefined) window.__seen.pin = data.voltagesByWireId.w1;
      });
    });
    const seen = () => schematic.evaluate(() => window.__seen);
    step("projeto aberto");

    const command = async (text) => {
      await page.keyboard.press("Control+Shift+P");
      const input = page.locator(".quick-input-widget input").first();
      await input.waitFor({ state: "visible", timeout: 15_000 });
      await input.fill(`>${text}`);
      await page.locator(".quick-input-list .monaco-list-row").first().waitFor({ state: "visible", timeout: 15_000 });
      await sleep(300);
      await page.keyboard.press("Enter");
    };
    const problems = async () => {
      const texts = await page.locator(".monaco-dialog-box, .notification-toast").allInnerTexts().catch(() => []);
      return texts.filter((text) => /erro|error|unable|fail|falh|não foi/i.test(text));
    };
    const noProblems = async () => {
      const found = await problems();
      if (found.length) throw new Error(`o VS Code mostrou: ${found.join(" | ")}`);
    };
    /** Linha em que o editor mostra o programa parado (a seta amarela), ou undefined. */
    const stoppedLine = () => page.evaluate(() => {
      const arrow = document.querySelector(".codicon-debug-stackframe, .codicon-debug-breakpoint-stackframe, .codicon-debug-stackframe-focused");
      if (!arrow) return undefined;
      const top = arrow.getBoundingClientRect().top;
      for (const number of document.querySelectorAll(".margin-view-overlays .line-numbers"))
        if (Math.abs(number.getBoundingClientRect().top - top) < 4) return Number(number.textContent);
      return undefined;
    });
    const stoppedAt = async (what, line, seconds = 60) => {
      await until(`${what}: parar na linha ${line}`, seconds, async () => { await noProblems(); return await stoppedLine() === line; });
      const state = await until(`${what}: circuito pausado`, 5, async () => { const now = await seen(); return now.status === "paused" ? now : undefined; });
      await page.screenshot({ path: path.join(artifacts, `${what.replace(/[^a-z0-9]+/gi, "-")}.png`) });
      return state.pin;
    };
    const expectPin = async (what, high) => {
      const volts = await until(`${what}: tensão do ${chip.pin}`, 5, async () => {
        const { pin } = await seen();
        return pin !== undefined && (high ? pin > 3 : pin < 0.1) ? { pin } : undefined;
      }).catch(async (error) => { throw new Error(`${error.message} (esperado ${high ? "3,3" : "0"} V, mostrado ${(await seen()).pin})`); });
      step(`${what}: ${chip.pin} = ${volts.pin.toFixed(2)} V`);
    };
    const press = async (key) => {
      await page.locator(".debug-toolbar").waitFor({ state: "visible", timeout: 15_000 });
      await page.keyboard.press(key);
    };

    // Breakpoint na linha do digitalWrite(HIGH), com o arquivo aberto ao lado.
    await page.keyboard.press("Control+P");
    await page.locator(".quick-input-widget input").first().fill(`${source}:${LINE_HIGH}`);
    await page.locator(".quick-input-list .monaco-list-row").first().waitFor({ state: "visible", timeout: 15_000 });
    await sleep(500);
    await page.keyboard.press("Enter");
    await page.locator(".monaco-editor .view-line", { hasText: "digitalWrite" }).first().waitFor({ state: "visible", timeout: 20_000 });
    await sleep(500);
    const toggleBreakpoint = async (expected) => { // clique na margem do editor
      const gutter = await page.locator(".margin-view-overlays .line-numbers", { hasText: new RegExp(`^${LINE_HIGH}$`) }).first().boundingBox();
      await page.mouse.click(gutter.x - 8, gutter.y + gutter.height / 2);
      const glyph = page.locator(".monaco-editor").locator(".codicon-debug-breakpoint, .codicon-debug-breakpoint-unverified");
      await until(expected ? "breakpoint marcado" : "breakpoint removido", 10, async () => (await glyph.count() > 0) === expected);
    };
    await toggleBreakpoint(true);
    step(`breakpoint na linha ${LINE_HIGH}`);

    // O editor do código tomou o lugar do esquemático: coloca os dois lado a lado.
    await command("View: Move Editor into Right Group");
    const menuFrame = await until("esquemático visível de novo", 30, async () => await schematic.locator(".component").first().isVisible().catch(() => false) ? schematic : undefined);
    await menuFrame.locator(".component").first().click({ button: "right" });
    const boardMenu = menuFrame.locator(".context-menu");
    await boardMenu.first().waitFor({ state: "visible", timeout: 10_000 });
    const debugItem = menuFrame.getByText(/Debug with GDB|Depurar com GDB/).first();
    if (!await debugItem.isVisible().catch(() => false)) {
      for (const item of await boardMenu.first().locator("> *").all()) {
        await item.hover().catch(() => undefined);
        if (await debugItem.isVisible().catch(() => false)) break;
      }
    }
    await page.screenshot({ path: path.join(artifacts, "menu.png") });
    await debugItem.click({ timeout: 5000 });
    step("Depurar com GDB, pelo menu da placa");

    await stoppedAt("início", LINE_SETUP, 30);
    step(`parou em ${chip.entry}, com a simulação iniciada pelo depurador`);
    await press("F5");
    await stoppedAt("breakpoint", LINE_HIGH);
    await expectPin("antes do digitalWrite(HIGH)", false);
    await press("F10");
    await stoppedAt("passo", LINE_HIGH + 1);
    await expectPin("depois do digitalWrite(HIGH)", true);
    await press("F10");
    await stoppedAt("passo sobre delay(500)", LINE_LOW);
    await press("F10");
    await stoppedAt("passo sobre digitalWrite(LOW)", LINE_LOW + 1);
    await expectPin("depois do digitalWrite(LOW)", false);
    await press("F11");
    await until(`passo para dentro: sair de ${chip.source}`, 30, async () => {
      await noProblems();
      if (chip.delayFile.test(await page.locator(".tab.active").allInnerTexts().then((texts) => texts.join(" ")))) return await stoppedLine() !== undefined;
      const line = await stoppedLine(); // andando não há seta: um F5 agora se perderia
      return line !== undefined && line !== LINE_LOW + 1;
    });
    step("passo para dentro de delay()");
    await press("F5");
    await stoppedAt("breakpoint de novo", LINE_HIGH);
    step("breakpoint de novo, na volta seguinte do loop()");

    const before = (await seen()).statusCount;
    await press("Control+Shift+F5");
    await until("reiniciar: o chip recomeçar", 30, async () => (await seen()).statusCount > before);
    await stoppedAt("reiniciado", LINE_SETUP, 90);
    step(`Reiniciar: parou em ${chip.entry} outra vez`);
    await press("F5");
    await stoppedAt("breakpoint depois de reiniciar", LINE_HIGH);
    await expectPin("depois de reiniciar", false);

    await press("Shift+F5");
    await until("parar o depurador: simulação parada", 30, async () => (await seen()).status === "stopped");
    await until("barra do depurador sumir", 15, async () => !await page.locator(".debug-toolbar").isVisible().catch(() => false));
    await sleep(1000);
    await noProblems();
    step("Parar no depurador: a simulação parou junto");

    await schematic.locator(".appbar__button--start").click();
    await until("simulação rodando sem depurador", 60, async () => { const { status, pin } = await seen(); return status === "running" && pin > 3; });
    await command("LasecSimul: Debug Firmware");
    await stoppedAt("segunda sessão", LINE_SETUP, 120);
    step(`Depurar com a simulação já rodando: parou em ${chip.entry}`);
    await toggleBreakpoint(false);
    await sleep(500);
    await press("F5");
    await until("rodar livre", 10, async () => (await seen()).status === "running");
    const toggles = await schematic.evaluate(() => new Promise((resolve) => {
      let changes = 0, high;
      window.addEventListener("message", ({ data }) => {
        const pin = data?.type === "wireVoltages" ? data.voltagesByWireId?.w1 : undefined;
        if (pin !== undefined && pin > 1.6 !== high) { changes += high === undefined ? 0 : 1; high = pin > 1.6; }
      });
      setTimeout(() => resolve(changes), 4200);
    }));
    if (toggles < 7 || toggles > 9) throw new Error(`rodando livre com o depurador, o LED trocou ${toggles} vezes em 4,2 s (esperado: 8)`);
    step(`sem breakpoints o programa roda no ritmo certo (${toggles} trocas do LED em 4,2 s)`);
    await press("F6");
    await until("pausar: programa parado", 30, async () => { await noProblems(); return (await seen()).status === "paused" && await page.locator(".debug-toolbar .codicon-debug-continue").count() > 0; });
    step("Pausar: programa e circuito parados");
    await press("F5");
    await until("continuar depois de pausar", 10, async () => (await seen()).status === "running");
    await schematic.locator(".appbar__button--stop").click();
    await until("parar a simulação: depurador encerrado", 30, async () => !await page.locator(".debug-toolbar").isVisible().catch(() => false));
    await until("simulação parada", 30, async () => (await seen()).status === "stopped");
    await sleep(1000);
    await noProblems();
    step("Parar na simulação: o depurador saiu junto");
    console.log("OK");
  } catch (error) {
    await page?.screenshot({ path: path.join(artifacts, "falha.png") }).catch(() => undefined);
    if (page) console.error(await page.locator(".repl .monaco-list-row").allInnerTexts().then((rows) => rows.slice(-60).join("\n")).catch(() => ""));
    const logs = path.join(userData, "logs");
    for (const name of fs.existsSync(logs) ? fs.readdirSync(logs, { recursive: true }) : [])
      if (/LasecSimul/i.test(path.basename(String(name)))) console.error(fs.readFileSync(path.join(logs, String(name)), "utf8").split("\n").slice(-25).join("\n"));
    throw error;
  } finally {
    // Encerra a sessao antes: morto junto com o VS Code, o GDB do PlatformIO fica girando sozinho a 100% de CPU.
    if (await page?.locator(".debug-toolbar").isVisible().catch(() => false)) {
      await page.keyboard.press("Shift+F5").catch(() => undefined);
      await sleep(3000);
    }
    await browser?.close().catch(() => undefined);
    code.kill();
    await sleep(3000);
    fs.rmSync(work, { recursive: true, force: true, maxRetries: 5 });
  }
})().catch((error) => {
  console.error(`FALHOU: ${error.message}`);
  process.exitCode = 1;
});
