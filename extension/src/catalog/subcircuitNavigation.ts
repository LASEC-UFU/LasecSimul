import { isSubsystemTypeId, subsystemDependsOn } from "../ui/webview/subsystemModel";
import type { SubsystemDefinition } from "../ui/webview/subsystemModel";

export interface SubcircuitNavigationFrame {
  kind: "internal" | "external";
  definitionTypeId?: string;
}

/** Recusa inserções cujas dependências apontariam de volta a um nível ainda aberto do editor. */
export function subsystemInsertionCycleProblem(
  frames: readonly SubcircuitNavigationFrame[],
  typeIds: Iterable<string>,
  table: readonly SubsystemDefinition[],
): string | undefined {
  const chain: string[] = [];
  for (const frame of frames) {
    if (frame.kind !== "internal") chain.length = 0;
    else if (frame.definitionTypeId) chain.push(frame.definitionTypeId);
  }
  if (chain.length === 0) return undefined;

  const name = (id: string) => table.find((entry) => entry.typeId === id)?.name ?? id;
  for (const typeId of typeIds) {
    if (!isSubsystemTypeId(typeId)) continue;
    const container = chain.find((open) => subsystemDependsOn(table, typeId, open));
    if (container === typeId) {
      return `"${name(typeId)}" está aberto acima deste nível: inseri-lo dentro dele mesmo criaria uma referência recursiva entre definições.`;
    }
    if (container) {
      return `"${name(typeId)}" contém "${name(container)}" (direta ou indiretamente), que está aberto acima deste nível: inseri-lo aqui criaria uma referência recursiva entre definições.`;
    }
  }
  return undefined;
}
