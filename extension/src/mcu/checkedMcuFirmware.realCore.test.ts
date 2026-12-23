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
const host = required("LQEMU_AVR_REAL_HOST"), provider = required("LQEMU_AVR_REAL_PROVIDER");
const descriptorSource = required("LQEMU_AVR_REAL_DESCRIPTOR"), firmwareSource = required("LQEMU_AVR_REAL_FIRMWARE");
const rate = process.env.LQEMU_AVR_REAL_RATE ?? "0";
let selectedDescriptor = "";
const Module = require("module") as { _load: (name: string, parent: NodeModule | null, main: boolean) => unknown };
const load = Module._load;
Module._load = function (name, parent, main): unknown {
  if (name === "vscode") return { env: { language: "pt-BR" },
    workspace: { getConfiguration: (section: string) => ({ get: (key: string, fallback: unknown) =>
      section === "lasecsimul.lqemu" && key === "avrProviderPath" ? provider : fallback }) },
    window: { showErrorMessage: async () => undefined, showWarningMessage: async () => undefined,
      showOpenDialog: async () => [{ fsPath: selectedDescriptor }] } };
  return load.call(this, name, parent, main);
};
const commands = require("./mcuCommands") as typeof import("./mcuCommands");
const projects = require("../project/projectCommands") as typeof import("../project/projectCommands");
const lifecycle = require("../core/coreLifecycle") as typeof import("../core/coreLifecycle");
const { insertCheckedMcuCommand } = require("./checkedMcuInsertion") as typeof import("./checkedMcuInsertion");
const { state, coreInstanceIdByComponentId } = require("../state") as typeof import("../state");
Module._load = load;

(async () => {
  const directory = fs.mkdtempSync(path.join(os.tmpdir(), "lqemu-editor-real-"));
  const descriptor = path.join(directory, "chip-á.lqchip"), firmware = path.join(directory, "program.elf");
  fs.copyFileSync(descriptorSource, descriptor);fs.copyFileSync(firmwareSource, firmware);
  const serializer = new ProjectSerializer(), project = createEmptyProject(), file = path.join(directory, "circuit.lsproj");
  await serializer.save(file, project);state.currentProjectFilePath = file;
  state.schematicState = projects.projectToWebviewState(await serializer.load(file), directory);
  const pipe = `avr-editor-real-${process.pid}`, processHost = new CoreProcess({ executablePath: host, pipeName: pipe });
  const client = new CoreClient(pipe, { connectTimeoutMs: 15_000 });let exitCode: number | null | undefined, startupError: Error | undefined;
  processHost.onExit(code => { exitCode = code; });processHost.onError(error => { startupError = error; });
  const options: McuCommandOptions = { syncSchematicPanel: () => {}, reportCoreWarning: (action, error) => { throw new Error(`${action}: ${String(error)}`); },
    gatherInternalComponentSnapshots: () => undefined, readSourceManifest: () => undefined,
    writeSourceManifest: async () => undefined, refreshUnifiedCatalogState: async () => {} };
  const receipts: Array<{ sessionExecutionId: string; launchGeneration: string }> = [];
  const nativeLoad = client.loadCheckedMcuFirmware.bind(client);
  client.loadCheckedMcuFirmware = async (...args) => { const result = await nativeLoad(...args);receipts.push(result.runtimeIdentity);return result; };
  try {
    processHost.start();await client.start();assert.ifError(startupError);state.coreClient = client;
    state.simulationStatus = "stopped";selectedDescriptor = descriptor;
    assert.strictEqual(await insertCheckedMcuCommand({ ensureCoreConnected: async () => true, nextId: () => "avr",
      syncSchematicPanel: () => {}, reportCoreWarning: options.reportCoreWarning }), true);
    assert.strictEqual((await client.getExecutionIdentity()).sessionExecutionId, "0");
    state.schematicState.components[0]!.properties.firmwarePath = "program.elf";
    project.components = state.schematicState.components.map(projects.webviewComponentToProjectComponent);
    await serializer.save(file, projects.projectWithRelativeExternalRefs(project, file));
    state.schematicState = projects.projectToWebviewState(await serializer.load(file), directory);
    if (process.env.LQEMU_AVR_REAL_STATE_OUT) fs.writeFileSync(process.env.LQEMU_AVR_REAL_STATE_OUT, JSON.stringify({ ...state.schematicState, catalog: [] }));
    const live = state.schematicState.components[0]!;
    assert.ok(lifecycle.pinsForProjectComponent(live).length >= 23);
    const id = coreInstanceIdByComponentId.get("avr")!;assert.ok(id);
    const source = (await client.addComponent("sources.fixed_volt", { voltage: 5, out: true })).instanceId;
    const resistor = (await client.addComponent("passive.resistor", { resistance: 1000 })).instanceId;
    const ground = (await client.addComponent("other.ground", {})).instanceId;
    await client.connectWire(id, "PB0", source, "out");await client.connectWire(id, "PB5", resistor, "p1");await client.connectWire(resistor, "p2", ground, "pin");
    for (let epoch = 0; epoch < 2; ++epoch) {
      await client.setSimulationConfig({ realTimeRate: rate === "switch" ? 1 : Number(rate) });
      await client.run({ startPaused: true });state.simulationStatus = "running";
      const identity = (await client.getExecutionIdentity()).sessionExecutionId;assert.notStrictEqual(identity, "0");
      assert.strictEqual((await client.getSimulationTime()).simulatedNs, 0);
      assert.deepStrictEqual(await commands.ensureAllMcuFirmwareUpToDate(options), { ok: true });
      assert.strictEqual(receipts.length, epoch + 1);assert.strictEqual(receipts[epoch]!.sessionExecutionId, identity);
      assert.strictEqual((await client.getSimulationTime()).simulatedNs, 0);
      assert.deepStrictEqual(await commands.ensureAllMcuFirmwareUpToDate(options), { ok: true });assert.strictEqual(receipts.length, epoch + 1);
      await client.resume();
      if (rate === "switch") { await client.setSimulationConfig({ realTimeRate: 3 });await client.setSimulationConfig({ realTimeRate: 0 }); }
      const deadline = Date.now() + 10_000;
      while ((await client.getSimulationTime()).simulatedNs < 2000) assert.ok(Date.now() < deadline, "CPU did not advance");
      await client.pause();state.simulationStatus = "paused";
      for (;;) {
        const volts = await client.getNodeVoltages([{ key: "pad", instanceId: id, pinId: "PB5" }]);
        if (Math.abs(volts.pad! - 5 * 1000 / 1040) < 1e-5) break;
        assert.ok(Date.now() < deadline, "accepted GPIO voltage not published");
      }
      const paused = (await client.getSimulationTime()).simulatedNs;
      const original = fs.readFileSync(firmware);const changed = Buffer.from(original);changed[0] = changed[0]! ^ 1;fs.writeFileSync(firmware, changed);
      assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);
      assert.strictEqual(receipts.length, epoch + 1);assert.strictEqual((await client.getSimulationTime()).simulatedNs, paused);fs.writeFileSync(firmware, original);
      await client.stopSimulation();state.simulationStatus = "stopped";
      assert.strictEqual((await client.getExecutionIdentity()).sessionExecutionId, "0");
    }
    assert.notStrictEqual(receipts[0]!.sessionExecutionId, receipts[1]!.sessionExecutionId);
    assert.ok(BigInt(receipts[1]!.launchGeneration) > BigInt(receipts[0]!.launchGeneration));
  } finally {
    state.coreClient = undefined;await client.stop();const deadline = Date.now() + 10_000;
    while (processHost.isRunning && Date.now() < deadline) await new Promise(resolve => setTimeout(resolve, 5));
    if (processHost.isRunning) processHost.forceKill();
  }
  assert.strictEqual(exitCode, 0);
  console.log(`Checked editor/native Core: epochs=2 rate=${rate} GPIO=4.807692 startPaused=zero cache=per-execution changes=refused restart=fresh shutdown=clean`);
})().catch(error => { console.error(error);process.exitCode = 1; });
