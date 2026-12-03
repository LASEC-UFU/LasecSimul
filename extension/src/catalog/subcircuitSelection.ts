import { SUBCIRCUIT_SCHEMA_VERSION } from "./subcircuitDocument";
import { nextIndexedLabel } from "./catalogMerge";
import { buildGenericSubcircuitPackage } from "../ui/webview/genericSubcircuitPackage";
import {
  endpointId,
  endpointPinId,
  portEndpoint,
  TUNNEL_TYPE_ID,
  WebviewComponentModel,
  WebviewWireModel,
} from "../ui/webview/model";
import { SubsystemDefinition } from "../ui/webview/subsystemModel";

export interface BoundaryPortKind {
  signal: boolean;
  output?: boolean;
}

export interface BuildSubcircuitSelectionInput {
  componentIds: string[];
  components: WebviewComponentModel[];
  wires: WebviewWireModel[];
  name: string;
  typeId: string;
  signalTunnelTypeId: string;
  boundaryPortKind: (component: WebviewComponentModel | undefined, pinId: string) => BoundaryPortKind | undefined;
  isSubsystemTypeId: (typeId: string) => boolean;
  absoluteSubcircuitRefPath: (filePath: string) => string;
  createId: (prefix: string) => string;
}

export interface BuildSubcircuitSelectionResult {
  definition: SubsystemDefinition;
  component: WebviewComponentModel;
  boundaryWires: WebviewWireModel[];
  removedWireIds: Set<string>;
}

/** Builds an internal subcircuit definition and its replacement instance from a selection. */
export function buildSubcircuitSelection(
  input: BuildSubcircuitSelectionInput,
): BuildSubcircuitSelectionResult | undefined {
  const selectedSet = new Set(input.componentIds);
  const selectedComponents = input.components.filter((component) => selectedSet.has(component.id));
  if (selectedComponents.length === 0) return undefined;

  const internalWires: WebviewWireModel[] = [];
  const boundaryWires: WebviewWireModel[] = [];
  for (const wire of input.wires) {
    const fromIn = selectedSet.has(endpointId(wire.from));
    const toIn = selectedSet.has(endpointId(wire.to));
    if (fromIn && toIn) internalWires.push(wire);
    else if (fromIn || toIn) boundaryWires.push(wire);
  }

  let minX = Infinity, minY = Infinity, maxX = -Infinity, maxY = -Infinity;
  for (const component of selectedComponents) {
    minX = Math.min(minX, component.x);
    minY = Math.min(minY, component.y);
    maxX = Math.max(maxX, component.x);
    maxY = Math.max(maxY, component.y);
  }
  const shiftX = Math.max(0, 120 - minX);
  const shiftY = Math.max(0, 60 - minY);

  interface TunnelEntry {
    id: string;
    name: string;
    x: number;
    y: number;
    internalComponentId: string;
    internalPinId: string;
    isFromInside: boolean;
    wireId: string;
    lineClass?: WebviewWireModel["lineClass"];
    signalDirection?: "in" | "out";
  }
  const componentById = new Map(input.components.map((component) => [component.id, component]));
  const classifiedWires = boundaryWires.map((wire) => {
    const fromIn = selectedSet.has(endpointId(wire.from));
    const inside = fromIn ? wire.from : wire.to;
    const outside = fromIn ? wire.to : wire.from;
    const insideKind = input.boundaryPortKind(componentById.get(endpointId(inside)), endpointPinId(inside));
    const outsideKind = input.boundaryPortKind(componentById.get(endpointId(outside)), endpointPinId(outside));
    const signal = Boolean(insideKind?.signal || outsideKind?.signal);
    const direction: "in" | "out" = insideKind?.signal
      ? (insideKind.output ? "out" : "in")
      : outsideKind?.signal && outsideKind.output === false ? "out" : "in";
    return { wire, fromIn, signal, direction };
  }).sort((a, b) => Number(a.direction === "out") - Number(b.direction === "out"));
  const tunnels: TunnelEntry[] = classifiedWires.map(({ wire, fromIn, signal, direction }, index) => {
    const pinName = `P${index + 1}`;
    return {
      id: `tunnel_${pinName.toLowerCase()}`,
      name: pinName,
      x: direction === "out" ? maxX + 140 + shiftX : minX - 64 + shiftX,
      y: minY + index * 16 + shiftY,
      internalComponentId: fromIn ? endpointId(wire.from) : endpointId(wire.to),
      internalPinId: fromIn ? endpointPinId(wire.from) : endpointPinId(wire.to),
      isFromInside: fromIn,
      wireId: wire.id,
      lineClass: wire.lineClass,
      ...(signal ? { signalDirection: direction } : {}),
    };
  });

  const internalCompObjects = selectedComponents.map((component) => ({
    id: component.id,
    typeId: component.typeId,
    properties: { ...component.properties },
    visual: { x: component.x + shiftX, y: component.y + shiftY, rotation: component.rotation },
    exposed: false,
    ...(component.subcircuitRef?.path && !input.isSubsystemTypeId(component.typeId)
      ? { subcircuitRef: { ...component.subcircuitRef, path: input.absoluteSubcircuitRefPath(component.subcircuitRef.path) } }
      : {}),
  }));
  const tunnelCompObjects = tunnels.map((tunnel) => ({
    id: tunnel.id,
    typeId: tunnel.signalDirection ? input.signalTunnelTypeId : TUNNEL_TYPE_ID,
    properties: tunnel.signalDirection
      ? { name: tunnel.name, pinId: tunnel.name, direction: tunnel.signalDirection === "out" ? "Output" : "Input", valueType: "Real", ...(tunnel.signalDirection === "in" ? { defaultValue: 0 } : {}) }
      : { name: tunnel.name, pinId: tunnel.name },
    visual: { x: tunnel.x, y: tunnel.y, rotation: tunnel.signalDirection === "out" ? 180 : 0 },
    exposed: false,
  }));
  const internalWireObjects = internalWires.map((wire) => ({
    from: { componentId: endpointId(wire.from), pinId: endpointPinId(wire.from) },
    to: { componentId: endpointId(wire.to), pinId: endpointPinId(wire.to) },
    ...(wire.points ? { points: wire.points.map((point) => ({ x: point.x + shiftX, y: point.y + shiftY })) } : {}),
    ...(wire.lineClass ? { lineClass: wire.lineClass } : {}),
  }));
  const stubWireObjects = tunnels.map((tunnel) => {
    const tunnelEnd = { componentId: tunnel.id, pinId: tunnel.signalDirection ? "value" : "pin" };
    const innerEnd = { componentId: tunnel.internalComponentId, pinId: tunnel.internalPinId };
    return {
      ...(tunnel.signalDirection === "out" ? { from: innerEnd, to: tunnelEnd } : { from: tunnelEnd, to: innerEnd }),
      ...(tunnel.lineClass ? { lineClass: tunnel.lineClass } : {}),
    };
  });
  const interfaceEntries = tunnels.map((tunnel) => ({
    pinId: tunnel.name,
    label: tunnel.name,
    internalTunnel: tunnel.name,
    ...(tunnel.signalDirection ? { domain: "signal" as const, direction: tunnel.signalDirection, valueType: "Real" as const, width: 1 } : {}),
  }));
  const rawDefinition = {
    schemaVersion: SUBCIRCUIT_SCHEMA_VERSION,
    typeId: input.typeId,
    name: input.name,
    language: "pt-BR",
    components: [...internalCompObjects, ...tunnelCompObjects],
    topology: {
      revision: 0,
      nodes: [],
      conductors: [...internalWireObjects, ...stubWireObjects].map((wire, index) => ({
        id: `wire-${index + 1}`,
        from: { kind: "port" as const, ...wire.from },
        to: { kind: "port" as const, ...wire.to },
        vertices: "points" in wire ? wire.points ?? [] : [],
        ...(wire.lineClass ? { lineClass: wire.lineClass } : {}),
      })),
    },
    interface: interfaceEntries,
    symbolMode: "generic",
    symbol: buildGenericSubcircuitPackage(input.name, interfaceEntries.map((entry) => ({ id: entry.pinId, label: entry.label }))),
    exposedComponents: [],
    exportedPropertyComponentIds: [],
  };
  const definition: SubsystemDefinition = { ...rawDefinition, typeId: input.typeId, name: input.name } as unknown as SubsystemDefinition;

  const newComponentId = input.createId("component");
  const pinIds = interfaceEntries.map((entry) => entry.pinId);
  const component: WebviewComponentModel = {
    id: newComponentId,
    typeId: input.typeId,
    label: nextIndexedLabel(input.typeId, input.name, input.components),
    hidden: false,
    showDialValue: false,
    x: Math.round((minX + maxX) / 2),
    y: Math.round((minY + maxY) / 2),
    rotation: 0,
    pins: pinIds.map((id, index) => ({ id, x: 0, y: index * 12 })),
    properties: {},
  };
  const newBoundaryWires: WebviewWireModel[] = tunnels.map((tunnel) => {
    const original = boundaryWires.find((wire) => wire.id === tunnel.wireId)!;
    const externalEndpoint = tunnel.isFromInside ? original.to : original.from;
    return {
      id: input.createId("wire"),
      from: portEndpoint(newComponentId, tunnel.name),
      to: externalEndpoint,
      ...(original.lineClass ? { lineClass: original.lineClass } : {}),
    };
  });
  const removedWireIds = new Set(
    input.wires.filter((wire) => selectedSet.has(endpointId(wire.from)) || selectedSet.has(endpointId(wire.to))).map((wire) => wire.id),
  );
  return { definition, component, boundaryWires: newBoundaryWires, removedWireIds };
}
