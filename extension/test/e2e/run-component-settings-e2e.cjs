"use strict";
const assert = require("assert/strict");
const fs = require("fs");
const os = require("os");
const path = require("path");
const { chromium } = require("playwright");
const Module = require("module");
const load = Module._load;
Module._load = function (request, parent, isMain) {
  if (request === "vscode") return { env: { language: "pt-BR" }, workspace: { getConfiguration: () => ({ get: () => "system" }) } };
  return load.apply(this, [request, parent, isMain]);
};
const { componentSettingsHtml } = require("../../out/ui/panels/ComponentSettingsPanel.js");
Module._load = load;

(async () => {
  const browser = await chromium.launch({ headless: true });
  try {
    const page = await browser.newPage({ viewport: { width: 1440, height: 1000 } });
    const errors = [];
    page.on("pageerror", (e) => errors.push(e.message));
    await page.evaluate(() => {
      window.sent = [];
      window.acquireVsCodeApi = () => ({ postMessage: (message) => window.sent.push(message) });
    });
    await page.setContent(componentSettingsHtml());
    const preferences = { sections: ["analog", "digital", "control", "misc"], components: {} };
    const sections = { analog: "Analógico", digital: "Digital", control: "Controle", misc: "Miscelâneos" };
    const items = [
      { id: "passive.resistor", label: "Resistor", section: "analog", folderPath: ["Passivos"], installed: true, removable: false, visible: true, origin: "Núcleo" },
      { id: "espressif.esp32", label: "QemuDevice", section: "analog", folderPath: ["Microcontroladores", "Espressif"], installed: true, removable: true, visible: false, origin: "Incluído no LasecSimul" },
      { id: "subcircuits.esp32_devkitc_v4", label: "ESP32 DevKitC V4 (placa completa)", section: "analog", folderPath: ["Microcontroladores", "Espressif"], installed: true, removable: true, visible: true, origin: "Incluído no LasecSimul" },
      { id: "digital.gate", label: "Porta lógica", section: "digital", folderPath: ["Portas"], installed: true, removable: true, visible: true, origin: "Incluído no LasecSimul" },
      { id: "custom.sensor", label: '<img src=x onerror="window.injected=true">', section: "misc", folderPath: ["Externos"], installed: true, removable: true, visible: true, origin: "Componente próprio" },
    ];
    await page.evaluate((state) => window.postMessage({ type: "state", ...state }, "*"), { preferences, sections, items });
    await page.getByRole("button", { name: "Ajuda do gerenciador", exact: true }).click();
    assert.equal(await page.evaluate(() => window.sent.at(-1).type), "help");
    await page.getByRole("checkbox", { name: "Mostrar QemuDevice", exact: true }).check();
    const resistor = page.locator("tbody tr").filter({ has: page.getByText("Resistor", { exact: true }) });
    assert.equal(await resistor.getByText("Sempre instalado").count(), 1);
    assert.equal(await resistor.getByRole("checkbox", { name: "Instalar Resistor", exact: true }).count(), 0);
    await page.getByRole("checkbox", { name: "Habilitar área Digital", exact: true }).uncheck();
    assert.equal(await page.getByRole("checkbox", { name: "Instalar Porta lógica", exact: true }).isChecked(), false);
    await page.getByLabel("Pasta de QemuDevice", { exact: true }).fill("Meus componentes/ESP");
    await page.getByLabel("Pasta de QemuDevice", { exact: true }).blur();
    await page.getByRole("button", { name: "Aplicar alterações", exact: true }).click();
    let message = await page.evaluate(() => window.sent.at(-1));
    assert.equal(message.type, "apply");
    assert.equal(message.preferences.components["espressif.esp32"].visible, true);
    assert.deepEqual(message.preferences.components["espressif.esp32"].folderPath, ["Meus componentes", "ESP"]);
    assert.equal(message.preferences.components["digital.gate"].installed, false);
    assert.equal(message.preferences.sections.includes("digital"), false);
    assert.equal(await page.evaluate(() => window.injected), undefined, "labels must be text, never executable markup");
    await page.evaluate((state) => window.postMessage({ type: "state", ...state, notice: "Configurações aplicadas." }, "*"), { preferences: message.preferences, sections, items });
    await page.getByRole("searchbox").fill("QemuDevice");
    assert.equal(await page.locator("tbody tr").count(), 1);
    await page.getByRole("searchbox").fill("");
    await page.getByText("Adicionar componente próprio", { exact: true }).click();
    await page.getByLabel("Área do novo componente").selectOption("digital");
    await page.getByLabel("Pasta do novo componente").fill("Portas/Minha biblioteca");
    await page.getByRole("button", { name: "Escolher arquivo e adicionar…", exact: true }).click();
    message = await page.evaluate(() => window.sent.at(-1));
    assert.equal(message.type, "import");
    assert.equal(message.section, "digital");
    assert.equal(message.folder, "Portas/Minha biblioteca");
    assert.deepEqual(errors, []);
    await page.evaluate((state) => {
      document.documentElement.style.setProperty("--vscode-font-family", "Segoe UI, sans-serif");
      document.documentElement.style.setProperty("--vscode-editor-background", "#1f1f1f");
      document.documentElement.style.setProperty("--vscode-foreground", "#cccccc");
      document.documentElement.style.setProperty("--vscode-input-background", "#313131");
      document.documentElement.style.setProperty("--vscode-input-foreground", "#cccccc");
      document.documentElement.style.setProperty("--vscode-panel-border", "#454545");
      document.documentElement.style.setProperty("--vscode-descriptionForeground", "#aaaaaa");
      document.documentElement.style.setProperty("--vscode-button-background", "#0078d4");
      document.documentElement.style.setProperty("--vscode-button-foreground", "white");
      window.postMessage({ type: "state", ...state, notice: "Configurações aplicadas." }, "*");
    }, { preferences: message.preferences, sections, items: items.map((i) => i.id === "custom.sensor" ? { ...i, label: "Sensor de temperatura" } : i) });
    const output = fs.mkdtempSync(path.join(os.tmpdir(), "lasecsimul-settings-preview-"));
    await page.screenshot({ path: path.join(output, "component-settings.png"), fullPage: true });
    console.log("PASS: sections, native visibility, optional installation, folder assignment, search, safe labels and import destination");
    console.log("Preview:", path.join(output, "component-settings.png"));

    // Exercise the real palette ES modules, including keyboard navigation with disabled tabs.
    const palette = await browser.newPage();
    const paletteState = { language: "pt-BR", enabledSections: ["digital", "misc"], catalog: [] };
    await palette.addInitScript((initial) => {
      window.__LASECSIMUL_PALETTE_STATE__ = initial;
      window.acquireVsCodeApi = () => ({ postMessage() {}, getState: () => ({ section: "analog" }), setState() {} });
    }, paletteState);
    const webviewRoot = path.resolve(__dirname, "../../out-webview");
    await palette.route("https://palette.test/**", async (route) => {
      const name = new URL(route.request().url()).pathname;
      if (name === "/") { await route.fulfill({ contentType: "text/html", body: '<div id="app"></div><script type="module" src="/palette.js"></script>' }); return; }
      const file = path.resolve(webviewRoot, `.${name}`);
      if (!file.startsWith(webviewRoot + path.sep) || !fs.existsSync(file)) { await route.fulfill({ status: 404, body: "Not found" }); return; }
      await route.fulfill({ contentType: "application/javascript", body: fs.readFileSync(file) });
    });
    await palette.goto("https://palette.test/");
    await palette.getByRole("tab", { name: "Digital", exact: true }).waitFor();
    assert.equal(await palette.getByRole("tab").count(), 2, "only enabled tabs are rendered");
    assert.equal(await palette.getByRole("tab", { name: "Digital", exact: true }).getAttribute("aria-selected"), "true", "disabled persisted selection falls back to enabled tab");
    await palette.getByRole("tab", { name: "Digital", exact: true }).press("ArrowRight");
    assert.equal(await palette.getByRole("tab", { name: "Miscelâneos", exact: true }).getAttribute("aria-selected"), "true");
    await palette.evaluate((state) => window.postMessage({ type: "sync", state: { ...state, enabledSections: [] } }, "*"), paletteState);
    await palette.waitForFunction(() => document.querySelectorAll('[role="tab"]').length === 0);
    assert.equal(await palette.getByRole("tab").count(), 0, "all tabs may be disabled");
    console.log("PASS: actual palette hides disabled tabs, chooses a valid active tab and navigates only enabled tabs");
  } finally { await browser.close(); }
})().catch((err) => { console.error(err); process.exitCode = 1; });
