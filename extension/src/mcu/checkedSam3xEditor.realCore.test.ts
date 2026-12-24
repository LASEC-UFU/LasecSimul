// SPDX-License-Identifier: GPL-3.0-or-later
import * as assert from "assert";
import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import { CoreClient } from "../ipc/CoreClient";
import { CoreProcess } from "../ipc/CoreProcess";
import { ProjectSerializer } from "../project/ProjectSerializer";
import { createEmptyProject } from "../project/ProjectTypes";
import type { McuCommandOptions } from "./mcuCommands";

function required(name: string): string { const value = process.env[name];if (!value) throw new Error(`Missing ${name}`);return value; }
const host = required("LQEMU_SAM_REAL_HOST"), provider = required("LQEMU_SAM_REAL_PROVIDER");
const descriptorSource = required("LQEMU_SAM_REAL_DESCRIPTOR"), firmwareSource = required("LQEMU_SAM_REAL_FIRMWARE");
const rate = process.env.LQEMU_SAM_EDITOR_RATE ?? "0";
const corpus = process.env.LQEMU_SAM_EDITOR_CORPUS === "1";
let selected = "";
const Module = require("module") as { _load: (name: string, parent: NodeModule | null, main: boolean) => unknown };
const load = Module._load;
Module._load = function (name, parent, main): unknown {
  if (name === "vscode") return { env: { language: "pt-BR" },
    workspace: { getConfiguration: (section: string) => ({ get: (key: string, fallback: unknown) =>
      section === "lasecsimul.lqemu" && key === "sam3xProviderPath" ? provider : fallback }) },
    window: { showErrorMessage: async () => undefined, showWarningMessage: async () => undefined,
      showOpenDialog: async () => [{ fsPath: selected }] } };
  return load.call(this, name, parent, main);
};
const commands = require("./mcuCommands") as typeof import("./mcuCommands");
const projects = require("../project/projectCommands") as typeof import("../project/projectCommands");
const lifecycle = require("../core/coreLifecycle") as typeof import("../core/coreLifecycle");
const { insertCheckedMcuCommand } = require("./checkedMcuInsertion") as typeof import("./checkedMcuInsertion");
const { state, coreInstanceIdByComponentId } = require("../state") as typeof import("../state");
Module._load = load;

(async () => {
  const directory = fs.mkdtempSync(path.join(os.tmpdir(), "lqemu-sam-editor-")), old = path.join(directory, "old"), moved = path.join(directory, "moved");
  fs.mkdirSync(old);fs.mkdirSync(moved);
  const descriptorName = "chip-\u00e1.lqchip", firmwareName = "program.elf";
  fs.copyFileSync(descriptorSource, path.join(old, descriptorName));fs.copyFileSync(firmwareSource, path.join(old, firmwareName));
  const serializer = new ProjectSerializer(), project = createEmptyProject(), oldFile = path.join(old, "circuit.lsproj"), file = path.join(moved, "circuit.lsproj");
  await serializer.save(oldFile, project);state.currentProjectFilePath = oldFile;
  state.schematicState = projects.projectToWebviewState(await serializer.load(oldFile), old);
  const pipe = `sam-editor-real-${process.pid}`, processHost = new CoreProcess({ executablePath: host, pipeName: pipe });
  const client = new CoreClient(pipe, { connectTimeoutMs: 15_000 });let exitCode: number | null | undefined;
  processHost.onExit(code => { exitCode = code; });
  const options: McuCommandOptions = { syncSchematicPanel: () => {}, reportCoreWarning: (action, error) => { throw new Error(`${action}: ${String(error)}`); },
    gatherInternalComponentSnapshots: () => undefined, readSourceManifest: () => undefined,
    writeSourceManifest: async () => undefined, refreshUnifiedCatalogState: async () => {} };
  const receipts: Array<{ sessionExecutionId: string; launchGeneration: string }> = [];
  const nativeLoad = client.loadCheckedMcuFirmwareGroup.bind(client);
  client.loadCheckedMcuFirmwareGroup = async (...args) => { const result = await nativeLoad(...args);receipts.push(result.instances[0]!.runtimeIdentity);return result; };
  const wait = async (condition: () => Promise<boolean>) => {
    const end = Date.now() + 60_000;
    while (!(await condition())) { assert.ok(Date.now() < end, "SAM editor condition timed out");await new Promise(resolve => setTimeout(resolve, 2)); }
  };
  try {
    processHost.start();await client.start();state.coreClient = client;state.simulationStatus = "stopped";
    selected = path.join(old, descriptorName);
    assert.strictEqual(await insertCheckedMcuCommand({ ...options, profile: "sam3x-pio-clock", ensureCoreConnected: async () => true, nextId: () => "sam" }), true);
    assert.strictEqual((await client.getExecutionIdentity()).sessionExecutionId, "0");assert.strictEqual(receipts.length, 0);
    selected = path.join(old, firmwareName);await commands.chooseMcuFirmwareCommand("sam", options);
    project.components = state.schematicState.components.map(projects.webviewComponentToProjectComponent);
    await serializer.save(oldFile, projects.projectWithRelativeExternalRefs(project, oldFile));
    const portable = await serializer.load(oldFile);
    assert.strictEqual(portable.components[0]!.checkedMcu!.chipDescriptor, descriptorName);
    assert.strictEqual(portable.components[0]!.properties.firmwarePath, firmwareName);
    assert.ok(!JSON.stringify(portable).includes(provider), "DLL path must stay in the environment");
    for (const name of [descriptorName, firmwareName, "circuit.lsproj"]) fs.copyFileSync(path.join(old, name), path.join(moved, name));
    state.currentProjectFilePath = file;state.schematicState = projects.projectToWebviewState(await serializer.load(file), moved);
    const live = state.schematicState.components[0]!;
    assert.strictEqual(live.checkedMcu!.profile, "sam3x-pio-clock");assert.strictEqual(live.pins.length, 103);
    assert.strictEqual(live.checkedMcu!.chipDescriptor, path.join(moved, descriptorName));
    await lifecycle.rebuildCoreFromSchematicState();
    assert.strictEqual((await client.getExecutionIdentity()).sessionExecutionId, "0");assert.strictEqual(receipts.length, 0);
    if (process.env.LQEMU_SAM_EDITOR_STATE_OUT) fs.writeFileSync(process.env.LQEMU_SAM_EDITOR_STATE_OUT, JSON.stringify({ ...state.schematicState, catalog: [] }));
    const id = coreInstanceIdByComponentId.get("sam")!;assert.ok(id);
    const source = (await client.addComponent("sources.fixed_volt", { voltage: 0, out: true })).instanceId;
    const resistor = (await client.addComponent("passive.resistor", { resistance: 1000 })).instanceId;
    const ground = (await client.addComponent("other.ground", {})).instanceId;
    await client.connectWire(id, "PB26", source, "out");await client.connectWire(id, "PB27", resistor, "p1");await client.connectWire(resistor, "p2", ground, "pin");
    if (corpus) {
      const errorLoad = (await client.addComponent("passive.resistor", { resistance: 1_000_000 })).instanceId;
      await client.connectWire(id, "PA14", errorLoad, "p1");await client.connectWire(errorLoad, "p2", ground, "pin");
      const pins = ["PA2", "PA3", "PA4", "PA6", "PA22", "PA23", "PA24", "PA16", "PB12", "PB13", "PB17", "PB18", "PB19", "PB20", "PB21"];
      for (let channel = 0; channel < pins.length; ++channel) {
        const analog = (await client.addComponent("sources.fixed_volt", { voltage: (channel % 5) * 0.825, out: true })).instanceId;
        await client.connectWire(id, pins[channel]!, analog, "out");
      }
    }
    const output = async () => (await client.getNodeVoltages([{ key: "out", instanceId: id, pinId: "PB27" }])).out!;
    for (let epoch = 0; epoch < 2; ++epoch) {
      await client.setProperty(source, "voltage", 0);
      await client.setSimulationConfig({ realTimeRate: rate === "switch" ? 1 : Number(rate) });
      await client.run({ startPaused: true });state.simulationStatus = "running";
      const identity = (await client.getExecutionIdentity()).sessionExecutionId;
      assert.notStrictEqual(identity, "0");assert.strictEqual((await client.getSimulationTime()).simulatedNs, 0);
      assert.deepStrictEqual(await commands.ensureAllMcuFirmwareUpToDate(options), { ok: true });
      assert.strictEqual(receipts.length, epoch + 1);assert.strictEqual(receipts[epoch]!.sessionExecutionId, identity);
      assert.strictEqual((await client.getSimulationTime()).simulatedNs, 0);
      assert.deepStrictEqual(await commands.ensureAllMcuFirmwareUpToDate(options), { ok: true });assert.strictEqual(receipts.length, epoch + 1);
      await client.resume();await wait(async () => Math.abs(await output() - 3.3 * 1000 / 1046) < 1e-5);
      if (rate === "switch") await client.setSimulationConfig({ realTimeRate: 3 });
      await client.setProperty(source, "voltage", 3.3);
      if (rate === "switch") await client.setSimulationConfig({ realTimeRate: 0 });
      await wait(async () => {
        if (corpus) {
          const error = (await client.getNodeVoltages([{ key: "error", instanceId: id, pinId: "PA14" }])).error!;
          assert.ok(error < 0.001, `Arduino corpus reported failure on D23/PA14: ${error}`);
        }
        return await output() < 0.001;
      });await client.pause();state.simulationStatus = "paused";
      const paused = (await client.getSimulationTime()).simulatedNs;
      const firmware = path.join(moved, firmwareName), original = fs.readFileSync(firmware), changed = Buffer.from(original);
      changed[0] = changed[0]! ^ 1;fs.writeFileSync(firmware, changed);
      assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);
      assert.strictEqual(receipts.length, epoch + 1);assert.strictEqual((await client.getSimulationTime()).simulatedNs, paused);fs.writeFileSync(firmware, original);
      if (corpus) {
        const chipFile = path.join(moved, descriptorName), descriptor = fs.readFileSync(chipFile), changedDescriptor = Buffer.from(descriptor);
        changedDescriptor[0] = changedDescriptor[0]! ^ 1;fs.writeFileSync(chipFile, changedDescriptor);
        assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);
        assert.strictEqual(receipts.length, epoch + 1);assert.strictEqual((await client.getSimulationTime()).simulatedNs, paused);fs.writeFileSync(chipFile, descriptor);
      }
      await client.stopSimulation();state.simulationStatus = "stopped";
      assert.strictEqual((await client.getExecutionIdentity()).sessionExecutionId, "0");
    }
    assert.notStrictEqual(receipts[0]!.sessionExecutionId, receipts[1]!.sessionExecutionId);
    assert.ok(BigInt(receipts[1]!.launchGeneration) > BigInt(receipts[0]!.launchGeneration));
    await client.stop();await wait(async () => exitCode !== undefined);assert.strictEqual(exitCode, 0);
    console.log(`SAM EDITOR passed=1 epochs=2 rate=${rate} pins=103 SDK=upstream moved=1 restart=fresh cache=per-execution changes=refused shutdown=clean`);
    if (corpus) console.log("SAM EDITOR ADC CORPUS analog=12x10,12 external=15 IRQ37=53 sequences=numeric15,permuted3 firmware=verified-by-guest descriptor-changes=refused");
  } finally { state.coreClient = undefined;await client.stop().catch(() => {});if (processHost.isRunning) processHost.forceKill(); }
})().catch(error => { console.error(error);process.exitCode = 1; });
