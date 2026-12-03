import type { ProjectDocument, ProjectComponent } from "../project/ProjectTypes";
import type { DashboardCoreComponent, DashboardCoreModel } from "./DashboardSimulationSession";
import { subsystemTopologicalOrder } from "../ui/webview/subsystemModel";

/** Resolves a persisted component using the installed catalog and explicitly approved resources.
 * It must fail for missing plugins, subcircuits, firmware, or toolchains; silently omitting one
 * would produce a different simulation from the project the author exported. */
export type DashboardComponentResolver = (component: ProjectComponent) => DashboardCoreComponent;

/** Projects the canonical .lsproj graph into Core IPC primitives. No editor globals are read. */
export function projectDashboardModel(
  project: ProjectDocument,
  resolveComponent: DashboardComponentResolver,
): DashboardCoreModel {
  if (!project || project.schemaVersion !== 2 || !Array.isArray(project.components) || !project.topology) {
    throw new Error("Unsupported or invalid LasecSimul project snapshot.");
  }
  const components = project.components.map((persisted) => {
    const resolved = resolveComponent(persisted);
    if (!resolved || resolved.id !== persisted.id || resolved.typeId !== persisted.typeId) {
      throw new Error(`Component resolver changed identity or failed: ${persisted.id}`);
    }
    return resolved;
  });
  const componentById = new Map(components.map((component) => [component.id, component]));
  const nodeIds = new Set<string>();
  for (const node of project.topology.nodes ?? []) {
    if (!node.id || nodeIds.has(node.id) || !Number.isFinite(node.position.x) || !Number.isFinite(node.position.y)) {
      throw new Error("Project topology contains an invalid or duplicate junction.");
    }
    nodeIds.add(node.id);
  }

  const endpointKey = (endpoint: { kind: string; componentId?: string; pinId?: string; nodeId?: string }): string => {
    if (endpoint.kind === "node" && endpoint.nodeId) {
      if (!nodeIds.has(endpoint.nodeId)) throw new Error(`Unknown topology junction: ${endpoint.nodeId}`);
      return `n:${endpoint.nodeId}`;
    }
    if (endpoint.kind === "port" && endpoint.componentId && endpoint.pinId) {
      const component = componentById.get(endpoint.componentId);
      if (!component) throw new Error(`Wire references unknown component: ${endpoint.componentId}`);
      if (!component.pins.some((pin) => pin.id === endpoint.pinId)) {
        throw new Error(`Wire references unknown pin ${endpoint.pinId} on ${endpoint.componentId}`);
      }
      return `p:${JSON.stringify([endpoint.componentId, endpoint.pinId])}`;
    }
    throw new Error("Project topology contains an invalid endpoint.");
  };
  const endpointFor = (key: string): { componentId: string; pinId: string } | undefined => {
    if (!key.startsWith("p:")) return undefined;
    const [componentId, pinId] = JSON.parse(key.slice(2)) as [string, string];
    return { componentId, pinId };
  };
  const adjacency = new Map<string, Set<string>>();
  for (const conductor of project.topology.conductors ?? []) {
    const from = endpointKey(conductor.from);
    const to = endpointKey(conductor.to);
    if (from === to) throw new Error(`Topology conductor is a self-loop: ${conductor.id}`);
    (adjacency.get(from) ?? (adjacency.set(from, new Set()), adjacency.get(from)!)).add(to);
    (adjacency.get(to) ?? (adjacency.set(to, new Set()), adjacency.get(to)!)).add(from);
  }

  // Core connects real pins, not visual junction nodes. Each connected net becomes a deterministic
  // star with N-1 edges, matching LasecSimul's electricalEdgesForProject behavior.
  const wires: NonNullable<DashboardCoreModel["wires"]>[number][] = [];
  const visited = new Set<string>();
  for (const start of adjacency.keys()) {
    if (visited.has(start)) continue;
    const pending = [start];
    visited.add(start);
    const pins: { componentId: string; pinId: string }[] = [];
    while (pending.length) {
      const current = pending.pop()!;
      const pin = endpointFor(current);
      if (pin) pins.push(pin);
      for (const next of adjacency.get(current) ?? []) {
        if (!visited.has(next)) { visited.add(next); pending.push(next); }
      }
    }
    for (let index = 1; index < pins.length; index++) {
      wires.push({ from: pins[0]!, to: pins[index]! });
    }
  }

  const settings = project.simulationSettings ?? {};
  const simulationConfig: NonNullable<DashboardCoreModel["simulationConfig"]> = {
    ...(settings.integrationMethod ? { integrationMethod: settings.integrationMethod } : {}),
    ...(settings.initialStepSeconds !== undefined ? { initialStepNs: secondsToNanoseconds(settings.initialStepSeconds) } : {}),
    ...(settings.minimumStepSeconds !== undefined ? { minimumStepNs: secondsToNanoseconds(settings.minimumStepSeconds) } : {}),
    ...(settings.maximumStepSeconds !== undefined ? { maximumStepNs: secondsToNanoseconds(settings.maximumStepSeconds) } : {}),
    ...(settings.relativeTolerance !== undefined ? { relativeTolerance: settings.relativeTolerance } : {}),
    ...(settings.absoluteTolerance !== undefined ? { absoluteTolerance: settings.absoluteTolerance } : {}),
    ...(settings.maximumNewtonIterations !== undefined ? { maximumNewtonIterations: settings.maximumNewtonIterations } : {}),
    ...(settings.adaptiveTimeStep !== undefined ? { adaptiveTimeStep: settings.adaptiveTimeStep } : {}),
  };
  return {
    components,
    wires,
    ...(project.subsystems?.length ? {
      subcircuits: subsystemTopologicalOrder(project.subsystems).map((definition) => {
        const { faceplate: _faceplate, origin: _origin, ...runtimeDefinition } = definition;
        return runtimeDefinition;
      }),
    } : {}),
    workspace: (project.modelWorkspace ?? []).map(({ name, value }) => ({ name, value })),
    simulationConfig,
  };
}

function secondsToNanoseconds(seconds: number): number {
  const nanoseconds = seconds * 1_000_000_000;
  if (!Number.isFinite(nanoseconds) || nanoseconds <= 0 || nanoseconds > Number.MAX_SAFE_INTEGER) {
    throw new Error("Project solver timestep is outside the supported Core range.");
  }
  return nanoseconds;
}
