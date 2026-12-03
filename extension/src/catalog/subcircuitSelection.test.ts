import { assert, createTestRunner } from "../ipc/testSupport/MockCoreServer";
import { buildSubcircuitSelection } from "./subcircuitSelection";
import { CanonicalEndpoint, portEndpoint, WebviewComponentModel, WebviewWireModel } from "../ui/webview/model";

interface BuiltDefinition {
  interface: Array<{ direction?: "in" | "out" }>;
  components: Array<{ id: string; typeId: string }>;
  topology: { conductors: Array<{ from: CanonicalEndpoint; to: CanonicalEndpoint; vertices: Array<{ x: number; y: number }> }> };
}

(async () => {
  const { test, finish } = createTestRunner("subcircuitSelection");
  const components: WebviewComponentModel[] = [
    { id: "a", typeId: "control.block", label: "Block-1", x: 100, y: 20, rotation: 0, pins: [], properties: {} },
    { id: "b", typeId: "control.block", label: "Block-2", x: 140, y: 40, rotation: 90, pins: [], properties: {} },
    { id: "outside", typeId: "control.block", label: "Block-3", x: 300, y: 80, rotation: 0, pins: [], properties: {} },
  ];
  const wires: WebviewWireModel[] = [
    { id: "inside", from: portEndpoint("a", "out"), to: portEndpoint("b", "in"), points: [{ x: 110, y: 30 }] },
    { id: "outgoing", from: portEndpoint("b", "out"), to: portEndpoint("outside", "in") },
    { id: "incoming", from: portEndpoint("outside", "out"), to: portEndpoint("a", "in") },
  ];
  let id = 0;
  const result = buildSubcircuitSelection({
    componentIds: ["a", "b"],
    components,
    wires,
    name: "Controle",
    typeId: "subsystem.controle",
    signalTunnelTypeId: "connectors.signal_tunnel",
    boundaryPortKind: (_component, pinId) => pinId === "in" || pinId === "out"
      ? { signal: true, output: pinId === "out" }
      : { signal: false },
    isSubsystemTypeId: (typeId) => typeId.startsWith("subsystem."),
    absoluteSubcircuitRefPath: (filePath) => `absolute:${filePath}`,
    createId: (prefix) => `${prefix}-${++id}`,
  });

  await test("constructs directional signal interface and rewires the selected boundary", () => {
    assert(result !== undefined, "selection should produce a subcircuit");
    if (!result) return;
    const definition = result.definition as unknown as BuiltDefinition;
    assert(definition.interface.length === 2, "each boundary conductor should become one interface pin");
    assert(definition.interface[0]?.direction === "in" && definition.interface[1]?.direction === "out",
      "input tunnels should precede output tunnels");
    assert(definition.components.some((component) => component.id === "tunnel_p1" && component.typeId === "connectors.signal_tunnel"),
      "signal boundaries should use signal tunnel components");
    assert(result.boundaryWires.length === 2 && result.boundaryWires.every((wire) => wire.from.kind === "port" && wire.from.componentId === result.component.id),
      "outside wires should reconnect to the replacement instance");
    assert(result.removedWireIds.size === 3, "all old internal and boundary wires should be removed from the source scene");
    assert(result.component.pins.map((pin) => pin.id).join(",") === "P1,P2", "instance pins should match the generated interface");
  });

  await test("preserves and relocates internal wiring while keeping external components outside", () => {
    assert(result !== undefined, "selection should produce a subcircuit");
    if (!result) return;
    const definition = result.definition as unknown as BuiltDefinition;
    const internalWires = definition.topology.conductors;
    assert(internalWires.length === 3, "two tunnel stubs and the internal wire should be serialized");
    const relocated = internalWires.find((wire) => wire.from.kind === "port" && wire.from.componentId === "a" && wire.to.kind === "port" && wire.to.componentId === "b");
    assert(relocated?.vertices[0]?.x === 130 && relocated.vertices[0]?.y === 70,
      "internal route points should move by the same offset as selected components");
    assert(!definition.components.some((component) => component.id === "outside"),
      "external components must not be copied into the subcircuit");
    assert(result.component.x === 120 && result.component.y === 30,
      "replacement instance should be centered on the selected bounds");
  });

  await test("empty and unrelated selections produce no scene transformation", () => {
    const empty = buildSubcircuitSelection({
      componentIds: ["missing"], components, wires, name: "Empty", typeId: "subsystem.empty",
      signalTunnelTypeId: "connectors.signal_tunnel", boundaryPortKind: () => undefined,
      isSubsystemTypeId: () => false, absoluteSubcircuitRefPath: (value) => value, createId: (prefix) => prefix,
    });
    assert(empty === undefined, "unknown-only selection should be ignored");
  });

  finish();
})();
