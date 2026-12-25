import * as assert from "assert";
import { CoreClient } from "../ipc/CoreClient";
import { MockCoreServer } from "../ipc/testSupport/MockCoreServer";
import { PROTOCOL_VERSION, RequestEnvelope } from "../ipc/protocol";
const Module = require("module") as { _load: (name: string, parent: NodeModule | null, main: boolean) => unknown };
const load = Module._load;let selected: string | undefined, onDialog: (() => void) | undefined;
Module._load = function (name, parent, main): unknown {
  if (name === "vscode") return { env: { language: "pt-BR" }, workspace: { getConfiguration: () => ({ get: (_key: string, fallback: unknown) => fallback }) },
    window: { showOpenDialog: async () => { onDialog?.();return selected ? [{ fsPath: selected }] : undefined; } } };
  return load.call(this, name, parent, main);
};
const { state, coreInstanceIdByComponentId } = require("../state") as typeof import("../state");
const { insertCheckedMcuCommand } = require("./checkedMcuInsertion") as typeof import("./checkedMcuInsertion");
const { componentBox, pinLocalPosition } = require("../ui/webview/componentSymbols") as typeof import("../ui/webview/componentSymbols");
Module._load = load;
(async () => {
  const pinIds = [...Array.from({ length: 8 }, (_, i) => `PB${i}`), ...Array.from({ length: 7 }, (_, i) => `PC${i}`), ...Array.from({ length: 8 }, (_, i) => `PD${i}`)];
  const samPins = [...Array.from({ length: 30 }, (_, i) => `PA${i}`), ...Array.from({ length: 32 }, (_, i) => `PB${i}`),
    ...Array.from({ length: 30 }, (_, i) => `PC${i + 1}`), ...Array.from({ length: 11 }, (_, i) => `PD${i}`)];
  const f411Pins = [...Array.from({ length: 16 }, (_, i) => `PA${i}`), ...Array.from({ length: 16 }, (_, i) => `PB${i}`).filter(id => id !== "PB11"), "PC13", "PC14", "PC15", "PH0", "PH1"];
  const received: RequestEnvelope[] = [], warnings: unknown[] = [];let refuse = false, stale = false, invalid = false, id = 0, serialPorts: unknown;
  const server = new MockCoreServer(`avr-insert-${process.pid}`, PROTOCOL_VERSION, msg => {
    received.push(msg);
    if (msg.type === "inspectCheckedMcu") {
      const profile = (msg.payload as { profile: string }).profile, sam = profile === "sam3x-pio-clock";
      if (profile === "stm32f411ce") return { id: msg.id, ok: true, payload: { profile, model: "cortex-m4f", pinIds: invalid ? [...f411Pins.slice(0, -1), "PB11"] : f411Pins, serialPorts } };
      return { id: msg.id, ok: true, payload: { profile: sam ? "sam3x-pio-clock" : "avr-gpio", model: sam ? "cortex-m3" : "atmega328p",
        pinIds: sam ? (invalid ? [...samPins.slice(0, -1), "PC0"] : samPins) : invalid ? [...pinIds.slice(0, -1), "PB0"] : pinIds, serialPorts } };
    }
    if (msg.type === "addComponent") {
      if (refuse) return { id: msg.id, ok: false, error: "creation refused" };
      if (stale) state.schematicState = { ...state.schematicState, components: [] };
      return { id: msg.id, ok: true, payload: { instanceId: String(++id) } };
    }
    return { id: msg.id, ok: true, payload: {} };
  });
  const client = new CoreClient(`avr-insert-${process.pid}`);let next = 0, sync = 0, connected = true, initialize = false;
  const options = { ensureCoreConnected: async () => { if (initialize) state.schematicState = { ...state.schematicState };return connected; }, nextId: () => `avr-${++next}`,
    syncSchematicPanel: () => { ++sync; }, reportCoreWarning: (_action: string, error: unknown) => warnings.push(error) };
  const count = (type: string) => received.filter(msg => msg.type === type).length;
  try {
    await server.start();await client.start();state.coreClient = client;state.simulationStatus = "stopped";
    state.schematicState = { ...state.schematicState, components: [] };
    assert.strictEqual(await insertCheckedMcuCommand(options), false);assert.strictEqual(count("inspectCheckedMcu"), 0);
    selected = "C:/chips/chip-á.lqchip";connected = false;
    assert.strictEqual(await insertCheckedMcuCommand(options), false);connected = true;
    state.simulationStatus = "running";assert.strictEqual(await insertCheckedMcuCommand(options), false);state.simulationStatus = "stopped";
    onDialog = () => { state.schematicState = { ...state.schematicState }; };
    assert.strictEqual(await insertCheckedMcuCommand(options), false);assert.strictEqual(count("inspectCheckedMcu"), 0);onDialog = undefined;
    invalid = true;assert.strictEqual(await insertCheckedMcuCommand(options), false);assert.strictEqual(count("addComponent"), 0);invalid = false;
    refuse = true;assert.strictEqual(await insertCheckedMcuCommand(options), false);assert.strictEqual(state.schematicState.components.length, 0);refuse = false;
    stale = true;assert.strictEqual(await insertCheckedMcuCommand(options), false);assert.strictEqual(state.schematicState.components.length, 0);assert.strictEqual(count("removeComponent"), 1);stale = false;
    initialize = true;assert.strictEqual(await insertCheckedMcuCommand(options), true);assert.strictEqual(sync, 1);
    const component = state.schematicState.components[0]!;assert.strictEqual(component.pins.length, 23);
    assert.strictEqual(coreInstanceIdByComponentId.get(component.id), String(id));
    assert.deepStrictEqual(state.schematicState.selectedComponentIds, [component.id]);
    const box = componentBox(component.typeId, component.properties);assert.ok(box.height >= 300);
    component.pins.forEach((pin, index) => {
      assert.deepStrictEqual({ x: pin.x, y: pin.y }, pinLocalPosition(pin.id, index, 23, component.typeId));
      assert.ok(pin.x >= 0 && pin.x <= box.width && pin.y > 0 && pin.y < box.height);
    });
    assert.strictEqual(count("loadMcuFirmware"), 0);assert.ok(warnings.length >= 4);
    const samOptions = { ...options, profile: "sam3x-pio-clock" as const };
    invalid = true;const createdBefore = count("addComponent");
    assert.strictEqual(await insertCheckedMcuCommand(samOptions), false);assert.strictEqual(count("addComponent"), createdBefore);invalid = false;
    assert.strictEqual(await insertCheckedMcuCommand(samOptions), true);
    const sam = state.schematicState.components.at(-1)!;
    assert.strictEqual(sam.checkedMcu!.profile, "sam3x-pio-clock");assert.strictEqual(sam.pins.length, 103);
    const samBox = componentBox(sam.typeId, sam.properties);assert.strictEqual(samBox.height, 1296);
    sam.pins.forEach((pin, index) => {
      assert.deepStrictEqual({ x: pin.x, y: pin.y }, pinLocalPosition(pin.id, index, 103, sam.typeId, sam.properties));
      assert.ok(pin.y > 0 && pin.y < samBox.height);
      if (index >= 2) assert.ok(pin.y - sam.pins[index - 2]!.y >= 24);
    });
    assert.strictEqual(count("loadMcuFirmwareGroup"), 0);
    const f411Options = { ...options, profile: "stm32f411ce" as const };
    invalid = true;const beforeF411 = count("addComponent");
    assert.strictEqual(await insertCheckedMcuCommand(f411Options), false);assert.strictEqual(count("addComponent"), beforeF411);invalid = false;
    assert.strictEqual(await insertCheckedMcuCommand(f411Options), true);
    const f411 = state.schematicState.components.at(-1)!;assert.strictEqual(f411.pins.length, 36);
    assert.strictEqual(f411.checkedMcu!.profile, "stm32f411ce");
    assert.strictEqual(componentBox(f411.typeId, f411.properties).height, 480);
    f411.pins.forEach((pin,index) => {
      assert.deepStrictEqual({x:pin.x,y:pin.y},pinLocalPosition(pin.id,index,36,f411.typeId,f411.properties));
      if(index>=2)assert.ok(pin.y-f411.pins[index-2]!.y>=24);
    });
    assert.strictEqual(count("loadMcuFirmwareGroup"), 0);
    assert.deepStrictEqual(sam.checkedSerialPorts, []);
    serialPorts = [{label:"UART0",usartIndex:0,canInjectRx:false}];
    assert.strictEqual(await insertCheckedMcuCommand(samOptions), true);
    assert.deepStrictEqual(state.schematicState.components.at(-1)!.checkedSerialPorts, serialPorts);
    for (const ports of [
      [{label:"UART0",usartIndex:0,canInjectRx:false},{label:"other",usartIndex:0,canInjectRx:false}],
      [{label:"UART0",usartIndex:8,canInjectRx:false}], [{label:"UART0",usartIndex:0}],
      [{label:" ",usartIndex:0,canInjectRx:false}], "UART0",
    ]) {
      serialPorts=ports;const before=count("addComponent");
      assert.strictEqual(await insertCheckedMcuCommand(samOptions), false);assert.strictEqual(count("addComponent"),before);
    }
  } finally { state.coreClient = undefined;await client.stop();await server.stop(); }
  console.log("AVR insertion: cold inspection, cancel/stopped/stale/invalid/refused/rollback/selection/pin geometry passed; no firmware load.");
})().catch(error => { console.error(error);process.exitCode = 1; });
