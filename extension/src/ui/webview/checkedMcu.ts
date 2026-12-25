/** Experimental root-circuit creation profile. Descriptor paths are relative
 * on disk and absolute in the editor. No native-library or firmware autoload. */
export type CheckedMcuProfile = "avr-gpio" | "sam3x-pio-clock" | "stm32f411ce";
export interface CheckedMcuSerialPort {label: string;usartIndex: number;canInjectRx: boolean;}
/** Runtime inspection hint. It is refreshed from the Core and never saved in projects. */
export function validatedCheckedSerialPorts(value: unknown): CheckedMcuSerialPort[] {
  if (value === undefined) return [];
  if (!Array.isArray(value) || value.length > 8) throw new Error("Invalid checked MCU serial capabilities");
  const seen = new Set<number>();
  return value.map(item => {
    if (!item || typeof item !== "object" || Array.isArray(item) ||
        typeof item.label !== "string" || !item.label.trim() || item.label.length > 80 ||
        !Number.isInteger(item.usartIndex) || item.usartIndex < 0 || item.usartIndex > 7 ||
        typeof item.canInjectRx !== "boolean" || seen.has(item.usartIndex))
      throw new Error("Invalid checked MCU serial capabilities");
    seen.add(item.usartIndex);return {label: item.label,usartIndex: item.usartIndex,canInjectRx: item.canInjectRx};
  });
}
export interface ProjectCheckedMcuConfig {
  profile: CheckedMcuProfile;
  chipDescriptor: string;
  pins: Array<{ id: string; x: number; y: number }>;
}

/** Visual hint derived from validated creation metadata, never a hardware setting. */
export function checkedMcuSymbolProperties(properties: Record<string, unknown>, profile: CheckedMcuProfile) {
  return { ...properties, __ui_checkedProfile: profile };
}
