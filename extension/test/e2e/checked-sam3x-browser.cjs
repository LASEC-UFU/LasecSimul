// SPDX-License-Identifier: GPL-3.0-or-later
// Actual schematic/palette bundles; the surrounding VS Code surface is mocked.
const fs = require('fs'), path = require('path'), http = require('http'), crypto = require('crypto'), assert = require('assert/strict');
const { chromium } = require('playwright');
const [ts, bundle, stateFile, output] = process.argv.slice(2).map(value => path.resolve(value));
const monitorFile = process.argv[6] ? path.resolve(process.argv[6]) : undefined;
const root = path.resolve(__dirname, '../..'), state = JSON.parse(fs.readFileSync(stateFile, 'utf8'));
const model = state.components[0], sam = model.checkedMcu.profile === 'sam3x-pio-clock', f411 = model.checkedMcu.profile === 'stm32f411ce', id = model.id;
const count = sam ? 103 : model.pins.length;
assert.ok(sam || (f411 ? count === 36 : count === 23 || count === 26));
const hash = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
const uri = file => ({ fsPath: file, toString: () => file });
const Module = require('module'), load = Module._load;
Module._load = function (name, ...args) {
  if (name === 'vscode') return { env: { language: 'pt-BR' }, workspace: { getConfiguration: () => ({ get: (_key, fallback) => fallback }) },
    Uri: { file: uri, joinPath: (base, ...parts) => uri(path.join(base.fsPath, ...parts)) } };
  return load.call(this, name, ...args);
};
const { schematicBundleHtml } = require(path.join(ts, 'src/ui/panels/schematicBundleHtml.js'));
const { ComponentPaletteViewProvider } = require(path.join(ts, 'src/ui/views/ComponentPaletteViewProvider.js'));
Module._load = load;
let html = '';
const server = http.createServer((req, res) => {
  const name = decodeURIComponent(new URL(req.url, 'http://localhost').pathname);
  if (name === '/') { res.setHeader('Content-Type', 'text/html; charset=utf-8');res.end(html);return; }
  const base = name.startsWith('/out-webview/') ? bundle : root;
  const file = path.resolve(base, '.' + (base === bundle ? name.slice('/out-webview'.length) : name));
  if (!file.startsWith(base + path.sep) || !fs.existsSync(file) || !fs.statSync(file).isFile()) { res.writeHead(404);res.end();return; }
  res.setHeader('Content-Type', file.endsWith('.js') ? 'text/javascript' : file.endsWith('.css') ? 'text/css' : file.endsWith('.svg') ? 'image/svg+xml' : 'application/octet-stream');res.end(fs.readFileSync(file));
});
(async () => {
  fs.mkdirSync(output, { recursive: false });
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));const origin = `http://127.0.0.1:${server.address().port}`;
  const executablePath = ['C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', 'C:/Program Files/Microsoft/Edge/Application/msedge.exe', 'C:/Program Files/Google/Chrome/Application/chrome.exe'].find(fs.existsSync);
  const browser = await chromium.launch({ headless: true, ...(executablePath ? { executablePath } : {}) });
  const artifacts = {}, errors = [];
  const webview = { cspSource: origin, asWebviewUri: value => origin + '/' + path.relative(root, value.fsPath).split(path.sep).map(encodeURIComponent).join('/') };
  const page = await browser.newPage({ viewport: { width: 1280, height: 1000 } });
  page.on('pageerror', error => errors.push(error.message));
  await page.addInitScript(() => { window.sent = [];window.acquireVsCodeApi = () => ({ postMessage: value => window.sent.push(value), getState: () => undefined, setState: () => {} }); });
  try {
    html = schematicBundleHtml({ webview, extensionUri: uri(root), initialState: state, title: `${f411 ? 'STM32F411CE' : sam ? 'SAM3X' : 'AVR'} experimental`, nonce: 'checked-mcu-browser' });
    await page.goto(origin);const component = page.locator(`.component[data-component-id="${id}"]`);await component.waitFor();
    assert.equal(await component.locator('.pin-terminal').count(), count);
    assert.deepEqual(await component.locator('.checked-mcu-pin-label').allTextContents(), state.components[0].pins.map(pin => pin.id));
    assert.equal(await page.locator('.component--unknown').count(), 0);assert.equal(await component.locator('.checked-mcu-body').count(), 1);
    assert.equal(await component.getByText(f411 ? 'STM32F411CE' : sam ? 'SAM3X8E' : 'AVR', { exact: true }).count(), 1);
    assert.equal(await component.getByText(f411 ? '3,3 V' : sam ? 'PIO 3,3 V' : 'GPIO 5 V', { exact: true }).count(), 1);
    const boxes = await component.locator('.checked-mcu-pin-label').evaluateAll(labels => labels.map(label => {
      const box = label.getBoundingClientRect();return { x: box.x, y: box.y, width: box.width, height: box.height };
    }));
    for (let i = 0; i < boxes.length; ++i) for (let j = i + 1; j < boxes.length; ++j) {
      const a = boxes[i], b = boxes[j];assert.ok(a.width > 0 && a.height > 0);
      assert.ok(a.x + a.width <= b.x || b.x + b.width <= a.x || a.y + a.height <= b.y || b.y + b.height <= a.y, 'overlapping MCU labels');
    }
    await component.click({ button: 'right', position: { x: 80, y: 170 } });
    await page.locator('.context-menu').last().getByText('Carregar firmware', { exact: true }).click();
    assert.ok(await page.evaluate(id => window.sent.some(value => value.type === 'requestChooseMcuFirmware' && value.componentId === id), id));
    if (model.checkedSerialPorts?.length) {
      await component.click({ button: 'right', position: { x: 80, y: 170 } });
      await page.locator('.context-menu').last().getByText(/Abrir monitor serial.*UART0/).click();
      assert.ok(await page.evaluate(id => window.sent.some(value => value.type === 'requestOpenMcuSerialMonitor' && value.componentId === id && value.usartIndex === 0), id));
      assert.ok(monitorFile);const messages = JSON.parse(fs.readFileSync(monitorFile, 'utf8'));
      const end = messages.findIndex(message => message.type === 'mcuSerialMonitorStatus' && !message.opened);
      assert.ok(end > 0);
      await page.evaluate(messages => { for (const message of messages) window.dispatchEvent(new MessageEvent('message', { data: message })); }, messages.slice(0, end));
      const monitor = page.locator('.mcu-serial-monitor-window');await monitor.waitFor();
      assert.equal(await monitor.getByRole('button', { name: 'Enviar', exact: true }).isDisabled(), true);
      assert.equal(await monitor.locator('textarea').isDisabled(), true);
      await monitor.locator('select').first().selectOption('HEX');
      const hex = '0055a6ff80017faa10080402fe8133cc'.repeat(5).toUpperCase().match(/../g).join(' ') + ' ';
      assert.deepEqual(await monitor.locator('pre').allTextContents(), [hex, hex]);
      await monitor.getByRole('button', { name: 'Enviar', exact: true }).dispatchEvent('click');
      assert.equal(await page.evaluate(() => window.sent.filter(message => message.type === 'requestMcuSerialMonitorWrite').length), 0);
      await monitor.locator('.mcu-serial-monitor-window__title button').click();
      assert.equal(await page.locator('.mcu-serial-monitor-window').count(), 0);
    }
    const schematicImage = path.join(output, 'schematic.png');await page.screenshot({ path: schematicImage, fullPage: true });artifacts[schematicImage] = hash(schematicImage);
    const palette = Object.create(ComponentPaletteViewProvider.prototype), calls = [];
    palette.extensionUri = uri(root);palette.language = 'pt-BR';palette.items = [];palette.onRunAction = command => calls.push(command);palette.view = { webview };
    html = palette.renderHtml(webview).replace('<head>', `<head><style>:root{--vscode-font-family:'Segoe UI',sans-serif;--vscode-font-size:13px;--vscode-sideBar-background:#f3f3f3;--vscode-sideBar-foreground:#333;--vscode-foreground:#333;--vscode-focusBorder:#007acc;--vscode-list-activeSelectionBackground:#cce8ff;--vscode-list-activeSelectionForeground:#222;--vscode-input-background:white;--vscode-input-foreground:#333;--vscode-input-border:#aaa}</style>`);
    await page.setViewportSize({ width: 600, height: 900 });
    await page.goto(origin);await page.locator('button[data-section="digital"]').click();
    await page.getByPlaceholder(/Pesquisar|Search|Buscar/).fill(f411 ? 'STM32F411' : sam ? 'SAM3X' : 'AVR');
    await page.locator(`.palette-item[data-type-id="${f411 ? 'action.checkedStm32F411' : sam ? 'action.checkedSam3x' : 'action.checkedAvr'}"]:visible`).click();
    assert.equal(await page.evaluate(() => getComputedStyle(document.body).margin), '0px');
    assert.ok((await page.evaluate(() => getComputedStyle(document.body).fontFamily)).includes('Segoe UI'));
    await page.waitForFunction(() => [...document.querySelectorAll('.palette-item img')].every(img => img.complete && img.naturalWidth > 0));
    const action = await page.evaluate(() => window.sent.find(value => value.type === 'runPaletteAction'));
    const expectedCommand = f411 ? 'lasecsimul.insertCheckedStm32F411' : sam ? 'lasecsimul.insertCheckedSam3x' : 'lasecsimul.insertCheckedAvr';
    assert.equal(action.command, expectedCommand);palette.handleMessage(action);
    palette.handleMessage({ type: 'runPaletteAction', command: 'unknown.action' });assert.deepEqual(calls, [expectedCommand]);
    const paletteImage = path.join(output, 'palette.png');await page.screenshot({ path: paletteImage });artifacts[paletteImage] = hash(paletteImage);
    assert.deepEqual(errors, []);
    fs.writeFileSync(path.join(output, 'report.json'), JSON.stringify({ passed: true, pins: count, labelsOverlap: false, firmwareMenu: true,
      unknownPlaceholder: false, paletteActionForwarded: true, vscodeSurfaceMocked: true, vscodeThemeMocked: true, iconsLoaded: true,
      uartMonitor: Boolean(monitorFile), monitorCanWrite: false,
      inputs: Object.fromEntries([__filename, stateFile, ...(monitorFile ? [monitorFile] : [])].map(file => [file, hash(file)])), artifacts,
      browser: executablePath ?? 'playwright', browserSha256: executablePath ? hash(executablePath) : undefined }, null, 2));
    console.log(`CHECKED BROWSER passed=1 pins=${count} labels=separate menu=firmware palette=forwarded`);
  } finally { await browser.close();await new Promise(resolve => server.close(resolve)); }
})().catch(error => { console.error(error);server.close();process.exitCode = 1; });
