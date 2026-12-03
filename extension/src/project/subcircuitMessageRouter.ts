import { WebviewToHostMessage } from "../ui/webview/messages";

export interface SubcircuitMessageHandlers {
  createFromSelection(componentIds: string[]): void;
  openForEditing(sourceId: string, mode?: "circuit" | "symbol"): void;
  openInstanceFaceplate(componentId: string): void;
  openDefinitionFaceplate(typeId: string): void;
  insertInstance(typeId: string): void;
  duplicateDefinition(componentId: string): void;
  renameDefinition(typeId: string): void;
  exportDefinition(typeId: string): void;
  embedExternalSystem(componentId: string): void;
  addExternalToPalette(componentId: string): void;
  closeEditor(): void;
}

/** Routes subcircuit authoring and navigation messages to their domain commands. */
export function dispatchSubcircuitMessage(
  message: WebviewToHostMessage,
  handlers: SubcircuitMessageHandlers,
): boolean {
  switch (message.type) {
    case "requestCreateSubcircuitFromSelection": handlers.createFromSelection(message.componentIds); return true;
    case "requestOpenSubcircuit": handlers.openForEditing(message.sourceId); return true;
    case "requestOpenSubsystemPanel": handlers.openForEditing(message.sourceId, "symbol"); return true;
    case "requestOpenInstanceFaceplate": handlers.openInstanceFaceplate(message.componentId); return true;
    case "requestOpenDefinitionFaceplate": handlers.openDefinitionFaceplate(message.typeId); return true;
    case "requestInsertSubsystemInstance": handlers.insertInstance(message.typeId); return true;
    case "requestDuplicateSubsystem": handlers.duplicateDefinition(message.componentId); return true;
    case "requestRenameSubsystem": handlers.renameDefinition(message.typeId); return true;
    case "requestExportSubsystem": handlers.exportDefinition(message.typeId); return true;
    case "requestEmbedExternalSystem": handlers.embedExternalSystem(message.componentId); return true;
    case "requestAddExternalToPalette": handlers.addExternalToPalette(message.componentId); return true;
    case "requestCloseSubcircuitEditor": handlers.closeEditor(); return true;
    default: return false;
  }
}
