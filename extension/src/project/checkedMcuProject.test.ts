import * as assert from "assert";
import * as fs from "fs/promises";
import * as os from "os";
import * as path from "path";
import { CoreClient } from "../ipc/CoreClient";
import { MockCoreServer } from "../ipc/testSupport/MockCoreServer";
import { PROTOCOL_VERSION } from "../ipc/protocol";
import type { RequestEnvelope } from "../ipc/protocol";
import { createEmptyProject } from "./ProjectTypes";
import { ProjectSerializer } from "./ProjectSerializer";

// Only the VS Code surface is stubbed. Exercise the actual editor converters,
// state, queued component push and CoreClient against a mock IPC endpoint.
const Module = require("module") as { _load: (name: string, parent: NodeModule | null, main: boolean) => unknown };
const load = Module._load;
Module._load = function (name, parent, main): unknown {
  if (name === "vscode") return { env: { language: "pt-BR" },
    workspace: { getConfiguration: () => ({ get: (_key: string, fallback: unknown) => fallback }) } };
  return load.call(this, name, parent, main);
};
const commands = require("./projectCommands") as typeof import("./projectCommands");
const lifecycle = require("../core/coreLifecycle") as typeof import("../core/coreLifecycle");
const { state } = require("../state") as typeof import("../state");
Module._load = load;

(async () => {
 for (const profile of ["avr-gpio", "sam3x-pio-clock", "stm32f411ce"] as const) {
  const directory = await fs.mkdtemp(path.join(os.tmpdir(), "lqemu-project-editor-"));
  const serializer = new ProjectSerializer(), project = createEmptyProject();
  const oldDirectory = path.join(directory, "old"), newDirectory = path.join(directory, "moved");
  const pins = [{ id: profile === "avr-gpio" ? "PB0" : profile === "stm32f411ce" ? "PA0" : "PA29", x: 0, y: 0 }, { id: profile === "avr-gpio" ? "PB5" : profile === "stm32f411ce" ? "PC13" : "PB27", x: 64, y: 12 }];
  const descriptor = path.join(oldDirectory, "chips", "chip-á.lqchip");
  project.components.push({ id: "avr", typeId: "mcu.checked", properties: { firmwarePath: path.join(oldDirectory, "firmware", "program.elf") }, label: "AVR laboratório",
    checkedMcu: { profile, chipDescriptor: descriptor, pins }, visual: { x: 23, y: 45, rotation: 90 } });
  state.currentProjectFilePath = path.join(oldDirectory, "circuit.lsproj");
  const portable = commands.projectWithRelativeExternalRefs(project, state.currentProjectFilePath);
  assert.strictEqual(portable.components[0]!.checkedMcu!.chipDescriptor, "chips/chip-á.lqchip");
  assert.strictEqual(portable.components[0]!.properties.firmwarePath, "firmware/program.elf");
  const file = path.join(newDirectory, "circuit.lsproj"); await serializer.save(file, portable);
  state.schematicState = commands.projectToWebviewState(await serializer.load(file), newDirectory);
  state.currentProjectFilePath = file;
  const live = state.schematicState.components[0]!;
  assert.deepStrictEqual(live.pins, pins);
  assert.strictEqual(live.checkedMcu!.chipDescriptor, path.join(newDirectory, "chips", "chip-á.lqchip"));
  assert.strictEqual(live.rotation, 90);
  live.pins[1]!.x = 80;
  const saved = commands.webviewComponentToProjectComponent(live);
  assert.strictEqual(saved.checkedMcu!.pins[1]!.x, 80, "save must use the live pin geometry");
  live.checkedMcu = saved.checkedMcu;
  assert.deepStrictEqual(lifecycle.pinsForProjectComponent(saved), live.pins);
  const received: RequestEnvelope[] = [], pipe = `checked-editor-${process.pid}`;
  const server = new MockCoreServer(pipe, PROTOCOL_VERSION, msg => {
    received.push(msg);return { id: msg.id, ok: true, payload: msg.type === "addComponent" ? { instanceId: "7" } : {} };
  });
  const client = new CoreClient(pipe);
  try {
    await server.start(); await client.start(); state.coreClient = client;
    assert.strictEqual(await lifecycle.pushComponentToCore(live.id, live.typeId, live.properties, lifecycle.pinsForProjectComponent(saved)), true);
    const requests = received.filter(msg => msg.type === "addComponent"); assert.strictEqual(requests.length, 1);
    const payload = requests[0]!.payload as Record<string, unknown>;
    assert.deepStrictEqual(payload.checkedMcu, { profile, chipDescriptor: live.checkedMcu!.chipDescriptor });
    assert.deepStrictEqual(payload.pins, live.pins);
    assert.strictEqual(payload.typeId, "mcu.checked");
    assert.ok(!received.some(msg => msg.type === "loadMcuFirmware"), "opening the project must not autoload native code");
  } finally { state.coreClient = undefined; await client.stop(); await server.stop(); }
 }
  console.log("Checked root project: actual save/reopen/relocation/editor converters/pin geometry/queued IPC passed; native autoload absent.");
})().catch(error => { console.error(error); process.exitCode = 1; });
