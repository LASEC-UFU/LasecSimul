/** Experimental root-circuit creation profile. Descriptor paths are relative
 * on disk and absolute in the editor. No native-library or firmware autoload. */
export type CheckedMcuProfile = "avr-gpio" | "sam3x-pio-clock";
export interface ProjectCheckedMcuConfig {
  profile: CheckedMcuProfile;
  chipDescriptor: string;
  pins: Array<{ id: string; x: number; y: number }>;
}

/** Visual hint derived from validated creation metadata, never a hardware setting. */
export function checkedMcuSymbolProperties(properties: Record<string, unknown>, profile: CheckedMcuProfile) {
  return { ...properties, __ui_checkedProfile: profile };
}
