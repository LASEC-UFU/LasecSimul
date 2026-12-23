import * as vscode from "vscode";
import { state } from "../state";
import { enqueueCoreMutation, registerCoreIdsForComponent } from "../core/coreLifecycle";
import { nextIndexedLabel } from "../catalog/catalogMerge";
import { pinLocalPosition } from "../ui/webview/componentSymbols";
import type { WebviewComponentModel } from "../ui/webview/model";
import { validateCheckedMcuConfig } from "../project/checkedMcuProject";

export interface CheckedMcuInsertionOptions {
  ensureCoreConnected: () => Promise<boolean>;
  nextId: () => string;
  syncSchematicPanel: () => void;
  reportCoreWarning: (action: string, error: unknown) => void;
}
let pending = false;

/** Cold inspection, then queued Core/editor insertion. Stale or refused
 * dialogs must not leave a component in only one side of the editor. */
export async function insertCheckedMcuCommand(options: CheckedMcuInsertionOptions): Promise<boolean> {
  if (pending) return false;
  pending = true;
  try {
    if (state.simulationStatus !== "stopped" || state.subcircuitEditingStack.length)
      throw new Error("Insira o AVR experimental no circuito raiz com a simulacao parada.");
    if (!(await options.ensureCoreConnected())) return false;
    if (state.simulationStatus !== "stopped" || state.subcircuitEditingStack.length)
      throw new Error("O circuito deixou de estar disponivel para inserir o AVR.");
    const original = state.schematicState, projectPath = state.currentProjectFilePath;
    const client = state.coreClient;
    const current = () => state.schematicState === original && state.currentProjectFilePath === projectPath &&
      !state.subcircuitEditingStack.length && state.simulationStatus === "stopped";
    const selected = (await vscode.window.showOpenDialog({ canSelectMany: false,
      title: "Inserir AVR experimental: descritor GPIO de laboratorio (5 V)", filters: { "Descritor LQEMU": ["lqchip"] } }))?.[0];
    if (!selected) return false;
    if (!client || state.coreClient !== client || !current()) throw new Error("O circuito mudou durante a selecao. Insira novamente no projeto atual.");
    const info = await client.inspectCheckedMcu({ profile: "avr-gpio", chipDescriptor: selected.fsPath });
    if (info.profile !== "avr-gpio" || !["atmega328p", "atmega32u4"].includes(info.model) ||
        info.pinIds.length !== (info.model === "atmega328p" ? 23 : 26)) throw new Error("Perfil AVR inesperado retornado pelo Core.");
    const pins = info.pinIds.map((id, index) => ({ id, ...pinLocalPosition(id, index, info.pinIds.length, "mcu.checked") }));
    const checkedMcu = validateCheckedMcuConfig("mcu.checked", { profile: "avr-gpio", chipDescriptor: selected.fsPath, pins })!;
    const component: WebviewComponentModel = { id: options.nextId(), typeId: "mcu.checked",
      label: nextIndexedLabel("mcu.checked", `AVR ${info.model} (GPIO experimental)`, original.components),
      x: 140 + original.components.length * 24, y: 140 + original.components.length * 24, rotation: 0,
      properties: {}, pins, checkedMcu };
    return await enqueueCoreMutation(async () => {
      if (!current() || state.coreClient !== client || original.components.some(item => item.id === component.id))
        throw new Error("O circuito mudou antes da insercao do AVR.");
      const created = await client.addCheckedMcu({ profile: "avr-gpio", chipDescriptor: selected.fsPath }, pins, component.id);
      if (!current() || state.coreClient !== client) {
        await client.removeComponent(created.instanceId);
        throw new Error("A insercao AVR foi cancelada porque o circuito mudou.");
      }
      registerCoreIdsForComponent(component.id, component.typeId, created);
      state.schematicState = { ...original, components: [...original.components, component],
        selectedComponentIds: [component.id], selectedWireIds: [] };
      options.syncSchematicPanel();return true;
    });
  } catch (error) { options.reportCoreWarning("inserir AVR experimental", error);return false; }
  finally { pending = false; }
}
