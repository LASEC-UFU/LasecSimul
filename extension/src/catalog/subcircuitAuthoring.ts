import { ProjectComponent } from "../project/ProjectTypes";
import { WebviewComponentModel, WebviewProjectState, PackageDescriptor } from "../ui/webview/model";
import { assertTopologyInvariants } from "../ui/webview/topologyDocument";
import { compileSymbolScene } from "./subcircuitSymbolScene";
import { finalizeSubcircuitDocumentForSave } from "./subcircuitPinModel";
import { SubcircuitDocument } from "./subcircuitDocument";
import { validateSubcircuitDocument } from "./subcircuitValidation";
import { autoRoutedWirePoints, normalizeWireGeometry } from "../ui/webview/wireTopology";
import { buildGenericSubcircuitSymbol } from "../ui/webview/genericSubcircuitPackage";
import { materializeSymbolScene } from "./subcircuitSymbolScene";

export interface MaterializedSubcircuitScene {
  components: WebviewProjectState["components"];
  topology: WebviewProjectState["topology"];
  symbolElements: WebviewProjectState["symbolElements"];
  symbolMode: NonNullable<WebviewProjectState["symbolMode"]>;
  iconElements: WebviewProjectState["iconElements"];
  symbolCanvas: WebviewProjectState["symbolCanvas"];
  iconCanvas: WebviewProjectState["iconCanvas"];
  exposedComponents: WebviewProjectState["exposedComponents"];
  exportedPropertyComponentIds: WebviewProjectState["exportedPropertyComponentIds"];
  hmiApplication: WebviewProjectState["hmiApplication"];
}

/** Converts a validated document to the editable Webview scenes, repairing legacy wire geometry
 * before returning the baseline. No VS Code, filesystem, or Core effects are performed here. */
export function materializeSubcircuitScene(
  document: SubcircuitDocument,
  catalog: WebviewProjectState["catalog"],
  idFactory: () => string,
  componentToWebview: (component: SubcircuitDocument["components"][number], catalog: WebviewProjectState["catalog"]) => WebviewProjectState["components"][number],
): MaterializedSubcircuitScene {
  const components = document.components.map((component) => componentToWebview(component, catalog));
  const rawWires = document.topology.conductors.map((conductor) => ({
    id: conductor.id,
    from: conductor.from,
    to: conductor.to,
    ...(conductor.hidden ? { hidden: true } : {}),
    ...(conductor.lineClass ? { lineClass: conductor.lineClass } : {}),
    ...(conductor.vertices.length > 0 ? { points: conductor.vertices } : {}),
  }));
  const routedWires = rawWires.map((wire) => {
    if (wire.points && wire.points.length > 0) return wire;
    const points = autoRoutedWirePoints(components, wire);
    return points && points.length > 0 ? { ...wire, points } : wire;
  });
  const normalized = normalizeWireGeometry({ components, wires: routedWires, nodes: document.topology.nodes });

  const genericPins = (document.symbol?.pins ?? document.interface).map((pin) => ({
    id: "id" in pin ? pin.id : pin.pinId,
    label: pin.label,
  }));
  const genericSymbol = document.symbolMode === "generic"
    ? buildGenericSubcircuitSymbol(document.name, genericPins, idFactory)
    : undefined;
  const effectiveSymbol = genericSymbol?.descriptor ?? document.symbol;
  const symbolElements = genericSymbol?.elements ?? materializeSymbolScene(effectiveSymbol, idFactory);
  const iconElements = materializeSymbolScene(document.icon, idFactory);
  const symbolCanvas = genericSymbol?.canvas ?? (effectiveSymbol
    ? { width: effectiveSymbol.width, height: effectiveSymbol.height, border: effectiveSymbol.border, background: effectiveSymbol.background }
    : undefined);
  const iconCanvas = document.icon
    ? { width: document.icon.width, height: document.icon.height, border: document.icon.border, background: document.icon.background }
    : undefined;

  return {
    components: normalized.components,
    topology: { revision: document.topology.revision, nodes: normalized.nodes, conductors: normalized.wires },
    symbolElements,
    symbolMode: document.symbolMode ?? "custom",
    iconElements,
    symbolCanvas,
    iconCanvas,
    exposedComponents: document.exposedComponents,
    exportedPropertyComponentIds: document.exportedPropertyComponentIds,
    hmiApplication: document.hmiApplication,
  };
}

export interface SubcircuitSceneBaseline {
  components: WebviewProjectState["components"];
  wires: WebviewProjectState["topology"]["conductors"];
  nodes: WebviewProjectState["topology"]["nodes"];
  symbolElements: WebviewProjectState["symbolElements"];
  symbolMode: NonNullable<WebviewProjectState["symbolMode"]>;
  iconElements: WebviewProjectState["iconElements"];
  exposedComponents: WebviewProjectState["exposedComponents"];
  exportedPropertyComponentIds: WebviewProjectState["exportedPropertyComponentIds"];
  hmiApplication: WebviewProjectState["hmiApplication"];
}

export interface SubcircuitSavePreparation {
  document?: SubcircuitDocument;
  topologyError?: string;
  errors: string[];
  warnings: string[];
}

export function subcircuitSceneIsDirty(
  current: WebviewProjectState,
  baseline: SubcircuitSceneBaseline,
): boolean {
  return JSON.stringify({
    components: current.components,
    wires: current.topology.conductors,
    nodes: current.topology.nodes,
    symbolElements: current.symbolElements,
    symbolMode: current.symbolMode,
    iconElements: current.iconElements,
    exposedComponents: current.exposedComponents,
    exportedPropertyComponentIds: current.exportedPropertyComponentIds,
    hmiApplication: current.hmiApplication,
  }) !== JSON.stringify(baseline);
}

export function compileSubcircuitScene(
  elements: WebviewComponentModel[],
  canvas: WebviewProjectState["symbolCanvas"],
): { descriptor: PackageDescriptor | undefined; errors: string[]; warnings: string[] } {
  if (!canvas) return { descriptor: undefined, errors: [], warnings: [] };
  const compiled = compileSymbolScene(elements);
  return {
    descriptor: {
      width: canvas.width,
      height: canvas.height,
      ...(canvas.border !== undefined ? { border: canvas.border } : {}),
      ...(canvas.background ? { background: canvas.background } : {}),
      pins: compiled.pins,
      ...(compiled.shapes.length > 0 ? { shapes: compiled.shapes } : {}),
    },
    errors: compiled.errors,
    warnings: compiled.warnings,
  };
}

export function prepareSubcircuitDocumentForSave(
  schematic: WebviewProjectState,
  originalDocument: SubcircuitDocument,
  toProjectComponent: (component: WebviewComponentModel) => ProjectComponent,
): SubcircuitSavePreparation {
  const symbolResult = compileSubcircuitScene(schematic.symbolElements, schematic.symbolCanvas);
  const iconResult = compileSubcircuitScene(schematic.iconElements, schematic.iconCanvas);

  try {
    assertTopologyInvariants(
      schematic.topology,
      new Set(schematic.components.map((component) => component.id)),
    );
  } catch (error) {
    return {
      topologyError: error instanceof Error ? error.message : String(error),
      errors: [],
      warnings: [],
    };
  }

  const rawDocument: SubcircuitDocument = {
    schemaVersion: originalDocument.schemaVersion,
    typeId: originalDocument.typeId,
    name: originalDocument.name,
    ...(originalDocument.language ? { language: originalDocument.language } : {}),
    ...(originalDocument.translations ? { translations: originalDocument.translations } : {}),
    ...(originalDocument.serialPorts ? { serialPorts: originalDocument.serialPorts } : {}),
    ...(originalDocument.folderPath ? { folderPath: originalDocument.folderPath } : {}),
    ...(originalDocument.defaultProperties ? { defaultProperties: originalDocument.defaultProperties } : {}),
    ...(originalDocument.propertySchema ? { propertySchema: originalDocument.propertySchema } : {}),
    ...(originalDocument.help ? { help: originalDocument.help } : {}),
    components: schematic.components.map(toProjectComponent),
    topology: {
      revision: schematic.topology.revision,
      nodes: schematic.topology.nodes,
      conductors: schematic.topology.conductors.map((wire) => ({
        id: wire.id,
        from: wire.from,
        to: wire.to,
        vertices: wire.points ?? [],
        ...(wire.hidden ? { hidden: true } : {}),
        ...(wire.lineClass ? { lineClass: wire.lineClass } : {}),
      })),
    },
    interface: [],
    symbolMode: schematic.symbolMode ?? "custom",
    ...(symbolResult.descriptor ? { symbol: symbolResult.descriptor } : {}),
    ...(iconResult.descriptor ? { icon: iconResult.descriptor } : {}),
    exposedComponents: schematic.exposedComponents,
    exportedPropertyComponentIds: schematic.exportedPropertyComponentIds,
    hmiApplication: schematic.hmiApplication,
  };

  const finalized = finalizeSubcircuitDocumentForSave(rawDocument);
  const validation = validateSubcircuitDocument(finalized);
  const errors = [...symbolResult.errors, ...iconResult.errors, ...validation.errors];
  return {
    ...(errors.length === 0 ? { document: validation.autoFixed ?? finalized } : {}),
    errors,
    warnings: [...symbolResult.warnings, ...iconResult.warnings, ...validation.warnings],
  };
}
