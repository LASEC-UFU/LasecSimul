import type { WebviewComponentCatalogEntry } from "../ui/webview/model";
import { hartSignalGraphPinIds } from "../ui/views/hartInspectorSections";
import { materializePinGroup } from "../ui/webview/componentSymbols";
import { controlGraphPinIds } from "./controlGraphCatalog";
import { resolveBlockPorts } from "../ui/webview/blockLibrary/ports";

/** Pure catalog snapshot form of `extension.ts::pinsForTypeId`. Keeping the derivation here lets
 * isolated dashboard sessions use the installed catalog without reading or swapping editor state. */
export function pinsForCatalogTypeId(
  typeId: string,
  properties: Record<string, unknown> | undefined,
  catalog: readonly WebviewComponentCatalogEntry[],
): Array<{ id: string; x: number; y: number }> {
  const instanceProperties = properties ?? {};
  const descriptor = catalog.find((item) => item.typeId === typeId);
  if (descriptor?.blockSpec) {
    const ports = resolveBlockPorts(descriptor.blockSpec, instanceProperties as Record<string, string | number | boolean>);
    return [...ports.inputs, ...ports.outputs].map((port, index) => ({ id: port.id, x: 0, y: index * 12 }));
  }
  const controlPins = controlGraphPinIds(typeId, instanceProperties);
  if (controlPins) return controlPins.map((id, index) => ({ id, x: 0, y: index * 12 }));
  if (typeId === "peripherals.udp") {
    const raw = typeof instanceProperties.hartVariablesJson === "string" ? instanceProperties.hartVariablesJson : "[]";
    const ids = hartSignalGraphPinIds(raw);
    if (ids.length) return ids.map((id, index) => ({ id, x: 0, y: index * 12 }));
  }
  if (typeId === "python.programmable") {
    const portsText = typeof instanceProperties.ports === "string" ? instanceProperties.ports : "";
    try {
      const ports = JSON.parse(portsText) as { inputs?: Array<{ name?: unknown }>; outputs?: Array<{ name?: unknown }> };
      const ids = [...(ports.inputs ?? []), ...(ports.outputs ?? [])]
        .map((port) => port.name)
        .filter((name): name is string => typeof name === "string" && /^[A-Za-z_][A-Za-z0-9_]*$/.test(name));
      if (ids.length && new Set(ids).size === ids.length) return ids.map((id, index) => ({ id, x: 0, y: index * 12 }));
    } catch { /* Invalid configuration: match the editor's empty-port behavior. */ }
    return [];
  }
  const packageDescriptor = descriptor?.package;
  const dynamicGroups = packageDescriptor?.dynamicLayout?.pinGroups;
  if (dynamicGroups?.length) {
    const effectiveProperties = properties ?? descriptor?.defaultProperties ?? {};
    const staticPins = packageDescriptor?.dynamicLayout?.replacePins ? [] : packageDescriptor?.pins ?? [];
    const ids = [
      ...staticPins.map((pin) => pin.id),
      ...dynamicGroups.flatMap((group) => materializePinGroup(group, effectiveProperties).map((pin) => pin.id)),
    ];
    if (ids.length) return ids.map((id, index) => ({ id, x: 0, y: index * 12 }));
  }
  const pinCount = descriptor?.pinCount ?? 2;
  if (descriptor?.pinIds && descriptor.pinIds.length === pinCount) {
    return descriptor.pinIds.map((id, index) => ({ id, x: 0, y: index * 12 }));
  }
  return Array.from({ length: pinCount }, (_, index) => ({ id: `pin-${index + 1}`, x: 0, y: index * 12 }));
}
