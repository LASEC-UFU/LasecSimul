import type { ProjectCheckedMcuConfig } from "./ProjectTypes";

/** Cold creation metadata only. Native libraries and firmware are deliberately
 * absent; loading them remains an explicit, separate operation. */
export function validateCheckedMcuConfig(typeId: string, value: unknown): ProjectCheckedMcuConfig | undefined {
  if (value === undefined && typeId !== "mcu.checked") return undefined;
  const bad = (): never => { throw new Error("Invalid mcu.checked project profile"); };
  if (typeId !== "mcu.checked" || !value || typeof value !== "object" || Array.isArray(value)) return bad();
  const config = value as Record<string, unknown>;
  if (Object.keys(config).some(key => !["profile", "chipDescriptor", "pins"].includes(key)) ||
      (config.profile !== "avr-gpio" && config.profile !== "sam3x-pio-clock") || typeof config.chipDescriptor !== "string" ||
      !config.chipDescriptor.trim() || !Array.isArray(config.pins) ||
      config.pins.length > (config.profile === "avr-gpio" ? 26 : 103)) return bad();
  const seen = new Set<string>();
  const pins = config.pins.map((value: unknown) => {
    if (!value || typeof value !== "object" || Array.isArray(value)) return bad();
    const pin = value as Record<string, unknown>;
    if (Object.keys(pin).some(key => !["id", "x", "y"].includes(key)) ||
        typeof pin.id !== "string" || !validPin(config.profile, pin.id) || seen.has(pin.id) ||
        typeof pin.x !== "number" || !Number.isFinite(pin.x) ||
        typeof pin.y !== "number" || !Number.isFinite(pin.y)) return bad();
    seen.add(pin.id);
    return { id: pin.id, x: pin.x, y: pin.y };
  });
  return { profile: config.profile as ProjectCheckedMcuConfig["profile"], chipDescriptor: config.chipDescriptor, pins };
}

function validPin(profile: unknown, id: string): boolean {
  if (profile === "avr-gpio") return /^P[B-F][0-7]$/.test(id);
  const match = /^P([A-D])(0|[1-9][0-9]?)$/.exec(id);
  if (!match) return false;
  const bit = Number(match[2]);
  return match[1] === "A" ? bit < 30 : match[1] === "B" ? bit < 32 : match[1] === "C" ? bit >= 1 && bit <= 30 : bit <= 10;
}

/** Strip authoring pin metadata: the Core creation object has exactly two keys. */
export function checkedMcuCreationPayload(typeId: string, config?: ProjectCheckedMcuConfig) {
  const checked = validateCheckedMcuConfig(typeId, config);
  return checked ? { profile: checked.profile, chipDescriptor: checked.chipDescriptor } : undefined;
}
