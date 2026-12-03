import { createEmptyProject } from "../project/ProjectTypes";
import { DashboardCoreComponent } from "./DashboardSimulationSession";
import { projectDashboardModel } from "./DashboardModelProjector";
import { createTestRunner, assert } from "../ipc/testSupport/MockCoreServer";

const { test, finish } = createTestRunner("Dashboard .lsproj model projection");

(async () => {
  await test("flattens junctions into real Core pins and preserves runtime parameters", () => {
    const project = createEmptyProject();
    project.components = [
      { id: "a", typeId: "source.step", properties: {} },
      { id: "b", typeId: "passive.resistor", properties: {} },
      { id: "c", typeId: "probe.voltage", properties: {} },
    ];
    project.topology = {
      revision: 1,
      nodes: [{ id: "junction-1", position: { x: 10, y: 10 } }],
      conductors: [
        { id: "w1", from: { kind: "port", componentId: "a", pinId: "out" }, to: { kind: "node", nodeId: "junction-1" }, vertices: [] },
        { id: "w2", from: { kind: "node", nodeId: "junction-1" }, to: { kind: "port", componentId: "b", pinId: "left" }, vertices: [] },
        { id: "w3", from: { kind: "port", componentId: "c", pinId: "positive" }, to: { kind: "node", nodeId: "junction-1" }, vertices: [] },
      ],
    };
    project.modelWorkspace = [{ name: "R", value: "1000" }];
    project.simulationSettings = { initialStepSeconds: 1e-6, integrationMethod: "trapezoidal", relativeTolerance: 1e-5 };
    const resolve = (component: { id: string; typeId: string; properties: Record<string, unknown> }): DashboardCoreComponent => ({
      id: component.id, typeId: component.typeId, properties: component.properties,
      pins: (component.id === "a" ? ["out"] : component.id === "b" ? ["left"] : ["positive"])
        .map((id) => ({ id, x: 0, y: 0 })),
    });

    const model = projectDashboardModel(project, resolve);
    assert(model.components.length === 3, "all components must be preserved");
    assert(model.wires.length === 2, "a three-pin net must become two real Core edges");
    const pins = new Set(model.wires.flatMap((wire) => [wire.from.pinId, wire.to.pinId]));
    assert(pins.has("out") && pins.has("left") && pins.has("positive"), "all connected pins must remain in the net");
    assert(model.workspace?.[0]?.value === "1000", "workspace expressions must be preserved");
    assert(model.simulationConfig?.initialStepNs === 1000, "solver seconds must map to Core nanoseconds");
    assert(model.simulationConfig?.integrationMethod === "trapezoidal", "solver method must be preserved");
  });

  await test("fails closed for unresolved components and wires", () => {
    const project = createEmptyProject();
    project.components = [{ id: "a", typeId: "plugin.missing", properties: {} }];
    let resolverFailed = false;
    try {
      projectDashboardModel(project, () => { throw new Error("unsupported dependency"); });
    } catch { resolverFailed = true; }
    assert(resolverFailed, "unsupported dependency must stop projection");

    let wireFailed = false;
    project.topology.conductors = [{
      id: "bad", from: { kind: "port", componentId: "a", pinId: "not-a-pin" },
      to: { kind: "port", componentId: "a", pinId: "not-a-pin-either" }, vertices: [],
    }];
    try {
      projectDashboardModel(project, (component) => ({
        id: component.id, typeId: component.typeId, properties: {}, pins: [{ id: "p", x: 0, y: 0 }],
      }));
    } catch { wireFailed = true; }
    assert(wireFailed, "unknown topology pins must stop projection");
  });

  await test("embeds subsystem definitions in dependency-first Core order", () => {
    const project = createEmptyProject();
    project.components = [{ id: "plant", typeId: "subsystem.plant", properties: {} }];
    project.subsystems = [
      { typeId: "subsystem.plant", name: "Planta", components: [{ id: "inner", typeId: "subsystem.inner", properties: {} }] },
      { typeId: "subsystem.inner", name: "Interno", components: [] },
    ];
    const model = projectDashboardModel(project, (component) => ({
      id: component.id, typeId: component.typeId, properties: component.properties,
      pins: [{ id: "out", x: 0, y: 0 }],
    }));
    const subcircuits = model.subcircuits ?? [];
    assert(subcircuits.length === 2, "all embedded subsystem definitions must be included");
    assert(subcircuits[0]?.typeId === "subsystem.inner" && subcircuits[1]?.typeId === "subsystem.plant",
      "nested definitions must be registered before their parents");
  });

  process.exitCode = finish().failed ? 1 : 0;
})();
