// SPDX-License-Identifier: GPL-3.0-or-later
// Actual schematic HTML/ESM renderer, using states produced by the native wizard test.
const fs = require("fs"), path = require("path"), http = require("http"), crypto = require("crypto"), assert = require("assert/strict");
const { chromium } = require("playwright");
const root = path.resolve(__dirname, "../.."), native = path.resolve(process.argv[2]), clientFile = path.resolve(process.argv[3]), out = path.resolve(process.argv[4]);
const hash = file => crypto.createHash("sha256").update(fs.readFileSync(file)).digest("hex");
const client = JSON.parse(fs.readFileSync(clientFile, "utf8")), nativeFile = path.join(native, "report.json"), nativeReport = JSON.parse(fs.readFileSync(nativeFile, "utf8"));
assert.ok(client.passed && nativeReport.passed);
for (const report of [client, nativeReport]) for (const field of ["inputs", "tools", "artifacts"]) for (const [file, digest] of Object.entries(report[field] ?? {})) assert.equal(hash(file), digest, file);
fs.mkdirSync(out, { recursive: false });
const Module = require("module"), load = Module._load;
const uri = file => ({ fsPath: file, toString: () => file });
Module._load = function (name, ...args) { if (name === "vscode") return { env: { language: "pt-BR" }, workspace: { getConfiguration: () => ({ get: (_key, fallback) => fallback }) },
  Uri: { file: uri, joinPath: (base, ...parts) => uri(path.join(base.fsPath, ...parts)) } };return load.call(this, name, ...args); };
const { schematicBundleHtml } = require("../../out-test/src/ui/panels/schematicBundleHtml.js");
const { ComponentPaletteViewProvider } = require("../../out-test/src/ui/views/ComponentPaletteViewProvider.js");Module._load = load;
let html = "";
const server = http.createServer((req, res) => {
  const name = decodeURIComponent(new URL(req.url, "http://localhost").pathname);
  if (name === "/") { res.setHeader("Content-Type", "text/html; charset=utf-8");res.end(html);return; }
  const file = path.resolve(root, "." + name);
  if (!file.startsWith(root + path.sep) || !fs.existsSync(file) || !fs.statSync(file).isFile()) { res.writeHead(404);res.end();return; }
  res.setHeader("Content-Type", file.endsWith(".js") ? "text/javascript" : file.endsWith(".css") ? "text/css" : file.endsWith(".svg") ? "image/svg+xml" : "application/octet-stream");res.end(fs.readFileSync(file));
});
(async () => {
  await new Promise(resolve => server.listen(0, "127.0.0.1", resolve));const origin = `http://127.0.0.1:${server.address().port}`;
  const executablePath = ["C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe", "C:/Program Files/Microsoft/Edge/Application/msedge.exe", "C:/Program Files/Google/Chrome/Application/chrome.exe"].find(fs.existsSync);
  const browser = await chromium.launch({ headless: true, ...(executablePath ? { executablePath } : {}) });
  const artifacts = {}, observations = [];
  try {
    for (const model of ["atmega328p", "atmega32u4"]) {
      const file = path.join(native, `${model}-1-state.json`), state = JSON.parse(fs.readFileSync(file, "utf8"));
      const page = await browser.newPage({ viewport: { width: 1280, height: 900 } }), errors = [];
      page.on("pageerror", error => errors.push(error.message));
      await page.addInitScript(() => { window.sent = [];window.acquireVsCodeApi = () => ({ postMessage: value => window.sent.push(value), getState: () => undefined, setState: () => {} }); });
      html = schematicBundleHtml({ webview: { cspSource: origin, asWebviewUri: value => origin + "/" + path.relative(root, value.fsPath).split(path.sep).map(encodeURIComponent).join("/") },
        extensionUri: uri(root), initialState: state, title: "AVR experimental", nonce: "checked-avr-test" });
      await page.goto(origin);const component = page.locator('.component[data-component-id="avr"]');await component.waitFor();
      assert.equal(await component.locator(".pin-terminal").count(), state.components[0].pins.length);
      assert.deepEqual(await component.locator(".checked-avr-pin-label").allTextContents(), state.components[0].pins.map(pin => pin.id));
      assert.equal(await page.locator(".component--unknown").count(), 0);
      assert.equal(await component.locator(".checked-avr-body").count(), 1);
      assert.equal(await page.getByText("Binario QEMU", { exact: true }).count(), 0);
      const boxes = await component.locator(".checked-avr-pin-label").evaluateAll(labels => labels.map(label => { const box = label.getBoundingClientRect();return { x: box.x, y: box.y, width: box.width, height: box.height }; }));
      for (let i = 0; i < boxes.length; ++i) for (let j = i + 1; j < boxes.length; ++j) {
        const a = boxes[i], b = boxes[j];assert.ok(a.x + a.width <= b.x || b.x + b.width <= a.x || a.y + a.height <= b.y || b.y + b.height <= a.y, "overlapping GPIO labels");
      }
      await component.click({ button: "right", position: { x: 80, y: 170 } });
      const menu = page.locator(".context-menu").last();await menu.waitFor();
      assert.equal(await menu.getByText("Depurar firmware", { exact: true }).count(), 0);
      await menu.getByText("Carregar firmware", { exact: true }).click();
      assert.ok(await page.evaluate(() => window.sent.some(value => value.type === "requestChooseMcuFirmware" && value.componentId === "avr")));
      await page.screenshot({ path: path.join(out, model + ".png"), fullPage: true });artifacts[path.join(out, model + ".png")] = hash(path.join(out, model + ".png"));
      assert.deepEqual(errors, []);observations.push({ model, pins: boxes.length, labelsOverlap: false, firmwareMenu: true, unknownPlaceholder: false });await page.close();
    }
    const palette = Object.create(ComponentPaletteViewProvider.prototype), calls = [];
    palette.extensionUri = uri(root);palette.language = "pt-BR";palette.items = [];palette.onRunAction = command => calls.push(command);
    const webview = { cspSource: origin, asWebviewUri: value => origin + "/" + path.relative(root, value.fsPath).split(path.sep).map(encodeURIComponent).join("/") };
    palette.view = { webview };
    html = palette.renderHtml(webview).replace("<head>", `<head><style>:root{--vscode-font-family:'Segoe UI',sans-serif;--vscode-font-size:13px;--vscode-sideBar-background:#f3f3f3;--vscode-sideBar-foreground:#333;--vscode-foreground:#333;--vscode-focusBorder:#007acc;--vscode-list-activeSelectionBackground:#cce8ff;--vscode-list-activeSelectionForeground:#222;--vscode-input-background:white;--vscode-input-foreground:#333;--vscode-input-border:#aaa}</style>`);
    const page = await browser.newPage({ viewport: { width: 600, height: 900 } });
    await page.addInitScript(() => { window.sent = [];window.acquireVsCodeApi = () => ({ postMessage: value => window.sent.push(value), getState: () => undefined, setState: () => {} }); });
    await page.goto(origin);await page.locator('button[data-section="digital"]').click();
    await page.getByPlaceholder(/Pesquisar|Search|Buscar/).fill("AVR");
    await page.locator('.palette-item[data-type-id="action.checkedAvr"]:visible').click();
    const action = await page.evaluate(() => window.sent.find(value => value.type === "runPaletteAction"));
    assert.equal(action.command, "lasecsimul.insertCheckedAvr");palette.handleMessage(action);
    palette.handleMessage({ type: "runPaletteAction", command: "unknown.action" });assert.deepEqual(calls, ["lasecsimul.insertCheckedAvr"]);
    await page.screenshot({ path: path.join(out, "palette.png") });artifacts[path.join(out, "palette.png")] = hash(path.join(out, "palette.png"));await page.close();
  } finally { await browser.close();await new Promise(resolve => server.close(resolve)); }
  const inputs = Object.fromEntries([__filename, clientFile, nativeFile, path.join(root, "src/ui/webview/styles.css"), path.join(root, "src/ui/palette/styles.css")].map(file => [file, hash(file)]));
  fs.writeFileSync(path.join(out, "report.json"), JSON.stringify({ passed: true, inputs, artifacts, observations, paletteActionForwarded: true, vscodeSurfaceMocked: true,
    browser: executablePath ?? "playwright", browserSha256: executablePath ? hash(executablePath) : undefined }, null, 2));
  console.log(JSON.stringify({ passed: true, output: out, models: observations.length }));
})().catch(error => { console.error(error);server.close();process.exitCode = 1; });
