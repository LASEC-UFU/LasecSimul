import * as assert from "assert";
import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import { CoreClient } from "../ipc/CoreClient";
import { MockCoreServer } from "../ipc/testSupport/MockCoreServer";
import { PROTOCOL_VERSION, RequestEnvelope } from "../ipc/protocol";
import type { McuCommandOptions } from "./mcuCommands";

let provider = "", samProvider = "", f411Provider = "";const dialogs: string[] = [], notices: string[] = [], filters: unknown[] = [];
const Module = require("module") as { _load: (name: string, parent: NodeModule | null, main: boolean) => unknown };
const load = Module._load;
Module._load = function (name, parent, main): unknown {
  if (name === "vscode") return { env: { language: "pt-BR" }, ConfigurationTarget: { Global: 1 },
    workspace: { getConfiguration: (section: string) => ({
      get: (key: string, fallback: unknown) => section === "lasecsimul.lqemu" ? key === "avrProviderPath" ? provider : key === "sam3xProviderPath" ? samProvider : key === "stm32f411ProviderPath" ? f411Provider : fallback : fallback,
      update: async (key: string, value: string, target: number) => { assert.ok(["avrProviderPath", "sam3xProviderPath", "stm32f411ProviderPath"].includes(key));assert.strictEqual(target, 1);
        if (key === "avrProviderPath") provider = value;else if(key === "sam3xProviderPath") samProvider = value;else f411Provider = value; },
    }) },
    window: { showOpenDialog: async (options: { filters: unknown }) => { filters.push(options.filters);const file = dialogs.shift();return file ? [{ fsPath: file }] : undefined; },
      showErrorMessage: async (message: string) => { notices.push(message);return undefined; },
      showWarningMessage: async (message: string) => { notices.push(message);return undefined; } },
  };
  return load.call(this, name, parent, main);
};
const commands = require("./mcuCommands") as typeof import("./mcuCommands");
const checked = require("./checkedMcuFirmware") as typeof import("./checkedMcuFirmware");
const { state, coreInstanceIdByComponentId } = require("../state") as typeof import("../state");
Module._load = load;

(async () => {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), "checked-firmware-editor-"));
  const dll = path.join(root, "provider.dll"), descriptor = path.join(root, "chip.lqchip"), elf = path.join(root, "program.elf");
  fs.writeFileSync(dll, "mock DLL: never loaded");fs.writeFileSync(descriptor, "mock descriptor");fs.writeFileSync(elf, "mock ELF");
  const stamp = new Date("2026-12-01T12:00:00.000Z");fs.utimesSync(elf, stamp, stamp);
  state.currentProjectFilePath = path.join(root, "circuit.lsproj");state.simulationStatus = "stopped";
  state.schematicState.catalog = [];
  state.schematicState.components = [{ id: "avr", typeId: "mcu.checked", label: "AVR", properties: {}, x: 0, y: 0, rotation: 0,
    pins: [{ id: "PB5", x: 1, y: 2 }], checkedMcu: { profile: "avr-gpio", chipDescriptor: "chip.lqchip", pins: [{ id: "PB5", x: 1, y: 2 }] } }];
  const options: McuCommandOptions = { syncSchematicPanel: () => {}, reportCoreWarning: (action, error) => notices.push(`${action}: ${String(error)}`),
    gatherInternalComponentSnapshots: () => undefined, readSourceManifest: () => undefined,
    writeSourceManifest: async () => undefined, refreshUnifiedCatalogState: async () => {} };
  // Missing firmware is visible even without palette metadata; dialog cancellation is inert.
  assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);
  await commands.chooseMcuFirmwareCommand("avr", options);
  assert.strictEqual(state.schematicState.components[0]!.properties.firmwarePath, undefined);
  dialogs.push(elf, dll);await commands.chooseMcuFirmwareCommand("avr", options);
  assert.deepStrictEqual(filters[1], { Firmware: ["bin", "elf"] });assert.strictEqual(provider, dll);
  assert.strictEqual(state.schematicState.components[0]!.properties.firmwarePath, elf);
  assert.ok(!JSON.stringify(state.schematicState.components).includes("provider.dll"), "provider is environment-only");
  state.simulationStatus = "running";const before = filters.length;await commands.chooseMcuFirmwareCommand("avr", options);
  assert.strictEqual(filters.length, before);assert.ok(notices.some(text => text.includes("Pare a simulacao")));

  const received: RequestEnvelope[] = [];let execution = "0", serial = 18446744073709551000n, generation = 0, refuse = false, mismatch = false;
  const server = new MockCoreServer(`checked-firmware-${process.pid}`, PROTOCOL_VERSION, msg => {
    received.push(msg);
    if (msg.type === "start") execution = String(++serial);
    if (msg.type === "stop") execution = "0";
    if (msg.type === "getExecutionIdentity") return { id: msg.id, ok: true, payload: { sessionExecutionId: execution } };
    if (msg.type === "loadMcuFirmware") {
      if (refuse) return { id: msg.id, ok: false, error: "native load refused" };
      return { id: msg.id, ok: true, payload: { backend: "lqemu", runtimeIdentity: {
        sessionExecutionId: mismatch ? "123" : execution, runtimeInstanceId: "1", launchGeneration: String(++generation) } } };
    }
    if (msg.type === "loadMcuFirmwareGroup") {
      if (refuse) return { id: msg.id, ok: false, error: "group load refused" };
      return { id: msg.id, ok: true, payload: { backend: "lqemu-service", debug: false, instances: [{ instanceId: "9", runtimeIdentity: {
        sessionExecutionId: mismatch ? "123" : execution, runtimeInstanceId: "2", launchGeneration: String(++generation) } }] } };
    }
    return { id: msg.id, ok: true, payload: msg.type === "getMcuLogs" ? { logs: "mock diagnostic" } : {} };
  });
  const client = new CoreClient(`checked-firmware-${process.pid}`);const loads = () => received.filter(msg => msg.type === "loadMcuFirmware");
  coreInstanceIdByComponentId.set("avr", "7");
  try {
    await server.start();await client.start();state.coreClient = client;
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);assert.strictEqual(loads().length, 0);
    await client.run({ startPaused: true });
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, true);
    assert.deepStrictEqual(loads()[0]!.payload, { instanceId: "7", firmwarePath: elf, backend: "lqemu", cpuLibrary: dll,
      chipDescriptor: descriptor, firmwareFormat: "elf", gdbPort: 0 });
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, true);assert.strictEqual(loads().length, 1);
    // Preserve both size and mtime: content changes still invalidate the checked cache.
    const old = fs.statSync(elf);fs.writeFileSync(elf, "neww ELF");fs.utimesSync(elf, old.atime, old.mtime);
    assert.strictEqual(fs.statSync(elf).mtimeMs, old.mtimeMs);assert.strictEqual(fs.statSync(elf).size, old.size);
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);assert.strictEqual(loads().length, 1);
    await client.stopSimulation();await client.run({ startPaused: true });
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, true);assert.strictEqual(loads().length, 2);
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, true);assert.strictEqual(loads().length, 2);
    const profile = state.schematicState.components[0]!.checkedMcu!;
    await assert.rejects(checked.loadCheckedProjectFirmware(client, "7", elf, undefined, root), /Invalid mcu.checked/);
    await assert.rejects(checked.loadCheckedProjectFirmware(client, "7", path.join(root, "program.hex"), profile, root), /ELF ou BIN/);
    provider = "relative.dll";
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);assert.strictEqual(loads().length, 2);provider = dll;
    fs.writeFileSync(descriptor, "changed descriptor");
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);assert.strictEqual(loads().length, 2);
    await client.stopSimulation();await client.run({ startPaused: true });refuse = true;
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);refuse = false;
    mismatch = true;assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);mismatch = false;
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, true);
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, true);assert.strictEqual(loads().length, 5);
    coreInstanceIdByComponentId.delete("avr");
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);
    assert.ok(loads().every(msg => (msg.payload as { backend?: string }).backend === "lqemu"), "no QEMU fallback");
    const bin = path.join(root, "program.bin");fs.writeFileSync(bin, "mock BIN");
    state.schematicState.components[0]!.properties.firmwarePath = bin;coreInstanceIdByComponentId.set("avr", "7");
    await client.stopSimulation();await client.run({ startPaused: true });
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, true);
    assert.strictEqual((loads().at(-1)!.payload as { firmwareFormat: string }).firmwareFormat, "bin");
    // The existing catalog MCU path still emits the ordinary QEMU request and
    // keeps its original mtime/size cache; checked code does not redirect it.
    state.schematicState.catalog = [{ typeId: "mcu.legacy", label: "Legacy", category: "MCU", pinCount: 1, defaultProperties: {}, mcuHost: true }];
    state.schematicState.components = [{ id: "legacy", typeId: "mcu.legacy", label: "Legacy", properties: { firmwarePath: elf, qemuBinaryOverride: "legacy.exe" },
      x: 0, y: 0, rotation: 0, pins: [] }];coreInstanceIdByComponentId.set("legacy", "8");
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, true);
    const legacyPayload = loads().at(-1)!.payload as Record<string, unknown>;
    assert.strictEqual(legacyPayload.backend, undefined);assert.strictEqual(legacyPayload.qemuBinaryOverride, "legacy.exe");
    const count = loads().length;assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, true);assert.strictEqual(loads().length, count);
    state.simulationStatus = "stopped";
    state.schematicState.components = [{ id: "sam", typeId: "mcu.checked", label: "SAM", properties: {}, x: 0, y: 0, rotation: 0,
      pins: [{ id: "PB27", x: 0, y: 24 }], checkedMcu: { profile: "sam3x-pio-clock", chipDescriptor: "chip.lqchip", pins: [{ id: "PB27", x: 0, y: 24 }] } }];
    dialogs.push(elf, dll);await commands.chooseMcuFirmwareCommand("sam", options);
    assert.strictEqual(samProvider, dll);assert.strictEqual(provider, dll);coreInstanceIdByComponentId.set("sam", "9");
    await client.stopSimulation();await client.run({ startPaused: true });
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, true);
    const groups = () => received.filter(msg => msg.type === "loadMcuFirmwareGroup");
    assert.deepStrictEqual(groups()[0]!.payload, { backend: "lqemu-service", instances: [{ instanceId: "9", firmwarePath: elf,
      cpuLibrary: dll, chipDescriptor: descriptor, firmwareFormat: "elf" }] });
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, true);assert.strictEqual(groups().length, 1);
    await client.stopSimulation();await client.run({ startPaused: true });refuse = true;
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);refuse = false;
    mismatch = true;assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);mismatch = false;
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, true);assert.strictEqual(groups().length, 4);
    assert.strictEqual(loads().length, count, "SAM must use the explicit service without QEMU fallback");
    const groupCount = groups().length;
    state.schematicState.components.push({ ...state.schematicState.components[0]!, id: "sam-two" });
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok, false);
    assert.strictEqual(groups().length, groupCount, "unsupported independent SAM clocks must be refused before any partial load");
    state.simulationStatus="stopped";
    state.schematicState.components=[{id:"f411",typeId:"mcu.checked",label:"F411",properties:{},x:0,y:0,rotation:0,pins:[{id:"PC13",x:0,y:24}],
      checkedMcu:{profile:"stm32f411ce",chipDescriptor:"chip.lqchip",pins:[{id:"PC13",x:0,y:24}]}}];
    dialogs.push(elf,dll);await commands.chooseMcuFirmwareCommand("f411",options);assert.strictEqual(f411Provider,dll);
    coreInstanceIdByComponentId.set("f411","9");await client.stopSimulation();await client.run({startPaused:true});
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok,true);
    assert.strictEqual(groups().length,groupCount+1);assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok,true);
    assert.strictEqual(groups().length,groupCount+1);
    state.schematicState.components.push({...state.schematicState.components[0]!,id:"f411-two"});
    assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok,false);assert.strictEqual(groups().length,groupCount+1);
  } finally { state.coreClient = undefined;await client.stop();await server.stop(); }
  console.log("Checked firmware editor: selection/cancel/provider environment/startPaused/ELF-BIN/cache/content changes/Stop-Start/identity/failures/no QEMU fallback and legacy cache passed.");
})().catch(error => { console.error(error);process.exitCode = 1; });
