import type { ProjectCheckedMcuConfig } from "./ProjectTypes";

/** Cold creation metadata only. Native libraries and firmware are deliberately
 * absent; loading them remains an explicit, separate operation. */
export function validateCheckedMcuConfig(typeId: string, value: unknown): ProjectCheckedMcuConfig | undefined {
  if (value === undefined && typeId !== "mcu.checked") return undefined;
  const bad = (): never => { throw new Error("Invalid mcu.checked project profile"); };
  if (typeId !== "mcu.checked" || !value || typeof value !== "object" || Array.isArray(value)) return bad();
  const config = value as Record<string, unknown>;
  if (Object.keys(config).some(key => !["profile", "chipDescriptor", "pins"].includes(key)) ||
      config.profile !== "avr-gpio" || typeof config.chipDescriptor !== "string" ||
      !config.chipDescriptor.trim() || !Array.isArray(config.pins) || config.pins.length > 26) return bad();
  const seen = new Set<string>();
  const pins = config.pins.map((value: unknown) => {
    if (!value || typeof value !== "object" || Array.isArray(value)) return bad();
    const pin = value as Record<string, unknown>;
    if (Object.keys(pin).some(key => !["id", "x", "y"].includes(key)) ||
        typeof pin.id !== "string" || !/^P[B-F][0-7]$/.test(pin.id) || seen.has(pin.id) ||
        typeof pin.x !== "number" || !Number.isFinite(pin.x) ||
        typeof pin.y !== "number" || !Number.isFinite(pin.y)) return bad();
    seen.add(pin.id);
    return { id: pin.id, x: pin.x, y: pin.y };
  });
  return { profile: "avr-gpio", chipDescriptor: config.chipDescriptor, pins };
}

/** Strip authoring pin metadata: the Core creation object has exactly two keys. */
export function checkedMcuCreationPayload(typeId: string, config?: ProjectCheckedMcuConfig) {
  const checked = validateCheckedMcuConfig(typeId, config);
  return checked ? { profile: checked.profile, chipDescriptor: checked.chipDescriptor } : undefined;
}
