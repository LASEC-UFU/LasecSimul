import type { ProjectComponent, ProjectTopology } from "../project/ProjectTypes";

/**
 * Amp-op gravado antes de `powerPins` existir: os pinos de alimentação (pin-4/pin-5) estavam sempre
 * no símbolo, só decorativos. Hoje eles seguem o SimulIDE e só existem com `powerPins` ligado. Se o
 * projeto liga fio neles, ligamos `powerPins` (os fios passam a valer, e a saída satura nessas
 * tensões, como no SimulIDE com Power_Pins); sem fio, fica o padrão do SimulIDE (sem pinos,
 * saturação em `voltPos`/`voltNeg`). Projeto que já grava `powerPins` não é tocado.
 */
export function migrateLegacyOpAmpPowerPins(components: ProjectComponent[], topology: ProjectTopology): ProjectComponent[] {
  const wired = new Set<string>();
  for (const conductor of topology.conductors) {
    for (const end of [conductor.from, conductor.to]) {
      if (end.kind === "port" && (end.pinId === "pin-4" || end.pinId === "pin-5")) wired.add(end.componentId);
    }
  }
  return components.map((component) =>
    component.typeId !== "active.opamp" || "powerPins" in component.properties || !wired.has(component.id)
      ? component
      : { ...component, properties: { ...component.properties, powerPins: true } },
  );
}
