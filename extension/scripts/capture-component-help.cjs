"use strict";
// Capture the actual settings UI with catalog metadata and an isolated demonstration profile.
// No install/remove action is sent to the running extension or applied to the user's files.
const fs = require("fs");
const path = require("path");
const os = require("os");
const Module = require("module");
const { chromium } = require("playwright");
const root = path.resolve(__dirname, "..");
const output = path.join(root, "media", "help", "component-manager");
const load = Module._load;
Module._load = function (request, parent, isMain) {
  if (request === "vscode") return { env: { language: "pt-BR" }, workspace: { getConfiguration: () => ({ get: () => "system" }) } };
  return load.apply(this, [request, parent, isMain]);
};
const { componentSettingsHtml } = require(path.join(root, "out/ui/panels/ComponentSettingsPanel.js"));
const { initializeComponentManager, DEFAULT_HIDDEN_COMPONENTS } = require(path.join(root, "out/catalog/componentManager.js"));
const { readLibraryCatalog } = require(path.join(root, "out/catalog/catalogCommands.js"));
const temp = fs.mkdtempSync(path.join(os.tmpdir(), "lasecsimul-help-captures-"));
const manager = initializeComponentManager(root, temp);
const library = readLibraryCatalog(root);
Module._load = load;
const entries = new Map([...library.unifiedCatalog.catalog, ...library.resolved.map((r) => r.entry)].map((e) => [e.typeId, e]));
const { workspaceSectionForCatalogEntry } = require(path.join(root, "out/ui/webview/workspace.js"));
const state = {
  preferences: { sections: ["analog", "digital", "control", "misc"], components: {} },
  sections: { analog: "Analógico", digital: "Digital", control: "Controle", misc: "Miscelâneos" },
  items: [...entries.values()].filter((e) => !e.hidden && !e.paletteActionCommand).map((e) => ({
    id: e.typeId, label: e.label, section: workspaceSectionForCatalogEntry(e), folderPath: e.folderPath ?? [e.category],
    installed: true, removable: Boolean(manager.packages[e.typeId]), visible: !(e.paletteHidden || DEFAULT_HIDDEN_COMPONENTS.has(e.typeId)),
    origin: manager.packages[e.typeId] ? "Incluído no LasecSimul" : "Núcleo",
  })).sort((a, b) => a.label.localeCompare(b.label, "pt-BR")),
};

(async () => {
  fs.mkdirSync(output, { recursive: true });
  const browser = await chromium.launch({ headless: true });
  try {
    const page = await browser.newPage({ viewport: { width: 1440, height: 1080 }, deviceScaleFactor: 1.25 });
    await page.evaluate(() => { window.acquireVsCodeApi = () => ({ postMessage() {} }); });
    await page.setContent(componentSettingsHtml());
    await page.evaluate((initial) => {
      const theme = { "font-family": '"Segoe UI",sans-serif', "editor-background": "#1f1f1f", foreground: "#cccccc", "input-background": "#313131", "input-foreground": "#cccccc", "panel-border": "#454545", "descriptionForeground": "#aaaaaa", "button-background": "#0078d4", "button-foreground": "white", focusBorder: "#007fd4" };
      for (const [name, value] of Object.entries(theme)) document.documentElement.style.setProperty(`--vscode-${name}`, value);
      window.postMessage({ type: "state", ...initial }, "*");
    }, state);
    await page.getByRole("checkbox", { name: "Habilitar área Analógico", exact: true }).waitFor();
    await page.getByRole("searchbox").fill("ESP32");
    await page.screenshot({ path: path.join(output, "visao-geral.png"), fullPage: true });
    await page.getByRole("checkbox", { name: "Habilitar área Controle", exact: true }).uncheck();
    await page.getByRole("checkbox", { name: "Habilitar área Miscelâneos", exact: true }).uncheck();
    await page.locator(".sections").screenshot({ path: path.join(output, "escolher-abas.png") });
    // Reset the demonstration profile between workflows.
    const reset = async () => {
      await page.evaluate((initial) => window.postMessage({ type: "state", ...initial }, "*"), state);
      await page.getByRole("searchbox").fill("ESP32");
    };
    await reset();
    await page.getByRole("checkbox", { name: "Mostrar QemuDevice", exact: true }).check();
    await page.getByRole("checkbox", { name: "Mostrar ESP32-S3", exact: true }).check();
    await page.locator(".scroll").screenshot({ path: path.join(output, "habilitar-espressif.png") });
    await reset();
    await page.getByRole("searchbox").fill("passive.resistor");
    await page.locator(".scroll").screenshot({ path: path.join(output, "componentes-nucleo.png") });
    await page.getByRole("searchbox").fill("SSD1306");
    await page.getByRole("checkbox", { name: "Instalar SSD1306", exact: true }).uncheck();
    await page.locator(".scroll").screenshot({ path: path.join(output, "instalar-dispositivo.png") });
    await reset();
    await page.getByText("Adicionar componente próprio", { exact: true }).click();
    await page.getByLabel("Área do novo componente").selectOption("digital");
    await page.getByLabel("Pasta do novo componente").fill("Portas/Minha biblioteca");
    await page.locator("details").screenshot({ path: path.join(output, "adicionar-componente.png") });
    await page.getByRole("searchbox").fill("SSD1306");
    await page.getByLabel("Área de SSD1306", { exact: true }).selectOption("misc");
    await page.getByLabel("Pasta de SSD1306", { exact: true }).fill("Minha biblioteca/Displays");
    await page.getByLabel("Pasta de SSD1306", { exact: true }).blur();
    await page.locator(".scroll").screenshot({ path: path.join(output, "organizar-pastas.png") });
    const files = fs.readdirSync(output).filter((name) => name.endsWith(".png"));
    console.log(`Capturadas ${files.length} imagens da interface em ${output}`);
  } finally {
    await browser.close();
    if (path.dirname(path.resolve(temp)) !== path.resolve(os.tmpdir()) || !path.basename(temp).startsWith("lasecsimul-help-captures-")) throw new Error("Pasta de teste inválida");
    fs.rmSync(temp, { recursive: true, force: true });
  }
})().catch((err) => { console.error(err); process.exitCode = 1; });
