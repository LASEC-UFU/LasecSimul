import * as vscode from "vscode";
import { state } from "../state";
import { enqueueCoreMutation, registerCoreIdsForComponent } from "../core/coreLifecycle";
import { nextIndexedLabel } from "../catalog/catalogMerge";
import { pinLocalPosition } from "../ui/webview/componentSymbols";
import type { WebviewComponentModel } from "../ui/webview/model";
import { validateCheckedMcuConfig } from "../project/checkedMcuProject";
import { checkedMcuSymbolProperties, validatedCheckedSerialPorts, type CheckedMcuProfile } from "../ui/webview/checkedMcu";

export interface CheckedMcuInsertionOptions {
  profile?: CheckedMcuProfile;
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
    const profile = options.profile ?? "avr-gpio", sam = profile === "sam3x-pio-clock", f411 = profile === "stm32f411ce";
    const name = f411 ? "STM32F411CE experimental" : sam ? "SAM3X experimental" : "AVR experimental";
    if (state.simulationStatus !== "stopped" || state.subcircuitEditingStack.length)
      throw new Error(`Insira o ${name} no circuito raiz com a simulacao parada.`);
    if (!(await options.ensureCoreConnected())) return false;
    if (state.simulationStatus !== "stopped" || state.subcircuitEditingStack.length)
      throw new Error(`O circuito deixou de estar disponivel para inserir o ${name}.`);
    const original = state.schematicState, projectPath = state.currentProjectFilePath;
    const client = state.coreClient;
    const current = () => state.schematicState === original && state.currentProjectFilePath === projectPath &&
      !state.subcircuitEditingStack.length && state.simulationStatus === "stopped";
    const selected = (await vscode.window.showOpenDialog({ canSelectMany: false,
      title: f411 ? "Inserir STM32F411CE experimental: descritor HAL/DMA (3,3 V)" : sam ? "Inserir SAM3X experimental: PIO e clock (3,3 V)" : "Inserir AVR experimental: descritor GPIO de laboratorio (5 V)", filters: { "Descritor LQEMU": ["lqchip"] } }))?.[0];
    if (!selected) return false;
    if (!client || state.coreClient !== client || !current()) throw new Error("O circuito mudou durante a selecao. Insira novamente no projeto atual.");
    const info = await client.inspectCheckedMcu({ profile, chipDescriptor: selected.fsPath });
    if (info.profile !== profile || (f411 ? info.model !== "cortex-m4f" || info.pinIds.length !== 36 : sam ? info.model !== "cortex-m3" || info.pinIds.length !== 103 :
        !["atmega328p", "atmega32u4"].includes(info.model) || info.pinIds.length !== (info.model === "atmega328p" ? 23 : 26)))
      throw new Error("Perfil MCU inesperado retornado pelo Core.");
    const properties = checkedMcuSymbolProperties({}, profile);
    const pins = info.pinIds.map((id, index) => ({ id, ...pinLocalPosition(id, index, info.pinIds.length, "mcu.checked", properties) }));
    const checkedMcu = validateCheckedMcuConfig("mcu.checked", { profile, chipDescriptor: selected.fsPath, pins })!;
    const component: WebviewComponentModel = { id: options.nextId(), typeId: "mcu.checked",
      label: nextIndexedLabel("mcu.checked", f411 ? "STM32F411CE (experimental)" : sam ? "SAM3X8E (PIO/clock experimental)" : `AVR ${info.model} (GPIO experimental)`, original.components),
      x: 140 + original.components.length * 24, y: 140 + original.components.length * 24, rotation: 0,
      properties, pins, checkedMcu, checkedSerialPorts: validatedCheckedSerialPorts(info.serialPorts) };
    return await enqueueCoreMutation(async () => {
      if (!current() || state.coreClient !== client || original.components.some(item => item.id === component.id))
        throw new Error("O circuito mudou antes da insercao do MCU.");
      const created = await client.addCheckedMcu({ profile, chipDescriptor: selected.fsPath }, pins, component.id);
      if (!current() || state.coreClient !== client) {
        await client.removeComponent(created.instanceId);
        throw new Error("A insercao MCU foi cancelada porque o circuito mudou.");
      }
      registerCoreIdsForComponent(component.id, component.typeId, created);
      state.schematicState = { ...original, components: [...original.components, component],
        selectedComponentIds: [component.id], selectedWireIds: [] };
      options.syncSchematicPanel();return true;
    });
  } catch (error) { options.reportCoreWarning("inserir MCU experimental", error);return false; }
  finally { pending = false; }
}
