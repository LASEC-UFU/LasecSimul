// Exercise the actual VS Code controller with a small API double.
const assert = require("node:assert/strict");
const Module = require("node:module");
const path = require("node:path");

(async () => {
  let rate = 1, stepUs = 0, choice = 0, updates = 0, menu;
  const listeners = [], commands = new Map();
  const status = { show() {}, dispose() {} };
  const config = {
    get: key => key === "targetStepUs" ? stepUs : rate,
    async update(key, value, target) {
      assert(["realTimeRate", "targetStepUs"].includes(key)); assert.equal(target, "workspace");
      if (key === "targetStepUs") stepUs = value; else rate = value;
      updates++;
      for (const listener of listeners) listener({ affectsConfiguration: fullKey => fullKey === `lasecsimul.simulation.${key}` });
    },
  };
  const vscode = {
    StatusBarAlignment: { Left: 1 }, ConfigurationTarget: { Workspace: "workspace", Global: "global" },
    window: { createStatusBarItem: () => status, async showQuickPick(items) {
      menu = items; return choice === undefined ? undefined : items[choice];
    } },
    workspace: { workspaceFolders: [{}], getConfiguration: () => config,
      onDidChangeConfiguration: listener => { listeners.push(listener); return { dispose() {} }; } },
    commands: { registerCommand: (id, callback) => { commands.set(id, callback); return { dispose() {} }; } },
  };
  const original = Module._load;
  let controller;
  try {
    Module._load = function (id, ...args) { return id === "vscode" ? vscode : original.call(this, id, ...args); };
    controller = require(path.resolve(__dirname, "../out/core/simulationSpeed.js"));
  } finally { Module._load = original; }
  const context = { subscriptions: [] };
  controller.registerSimulationSpeed(context);
  assert.match(status.text, /sol\. 1,00×.*sem medição/);
  const select = commands.get("lasecsimul.selectSimulationSpeed");
  assert.equal(typeof select, "function");
  for (const [index, factor] of [1, 1.5, 2, 2.5, 3].entries()) {
    stepUs = 1000;
    choice = index; await select(); assert.equal(rate, factor);
    assert.equal(stepUs, 0, `Factor ${factor} retained the legacy per-cycle throttle`);
    assert.deepEqual(menu.map(item => item.rate), [1, 1.5, 2, 2.5, 3, 0]);
  }
  controller.sampleSimulationSpeed(1000, 0, 0);
  controller.sampleSimulationSpeed(3000, 6e9, 2e9);
  assert.match(status.text, /sol\. 3,00×.*circuito 3,00×.*MCU 1,00×/);
  stepUs = 1000; choice = 5; await select();
  assert.equal(rate, 0); assert.equal(menu[5].label, "Livre");
  assert.equal(stepUs, 0, "Livre retained the legacy per-cycle throttle");
  assert.match(status.text, /sol\. Livre.*sem medição/);
  controller.sampleSimulationSpeed(4000, 6e9, 2e9);
  controller.sampleSimulationSpeed(6000, 16e9, 12e9);
  assert.match(status.text, /sol\. Livre.*circuito 5,00×.*MCU 5,00×/);
  choice = 1; await select();
  assert.match(status.text, /sol\. 1,50×.*sem medição/);
  const beforeCancel = updates; choice = undefined; await select();
  assert.equal(updates, beforeCancel); assert.equal(rate, 1.5);
  controller.clearSimulationSpeed(); assert.match(status.text, /sem medição/);
  rate = 0;
  controller.sampleSimulationSpeed(5000, 0, 0);
  controller.sampleSimulationSpeed(7000, 0, 0);
  assert.match(status.text, /sol\. Livre.*circuito 0,00×.*MCU 0,00×/);
  for (const disposable of context.subscriptions) disposable.dispose();
  console.log("Simulation speed controller: five factors plus Livre, measured clocks, reset and cancellation passed.");
})().catch(error => { console.error(error); process.exitCode = 1; });
