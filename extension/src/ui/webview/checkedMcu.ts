/** Experimental root-circuit creation profile. Descriptor paths are relative
 * on disk and absolute in the editor. No native-library or firmware autoload. */
export interface ProjectCheckedMcuConfig {
  profile: "avr-gpio";
  chipDescriptor: string;
  pins: Array<{ id: string; x: number; y: number }>;
}
