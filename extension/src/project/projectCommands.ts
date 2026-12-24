import * as path from "path";
import * as vscode from "vscode";
import { hasShowOnSymbolProperty, nextIndexedLabel } from "../catalog/catalogMerge";
import { parseSubcircuitManifest } from "../catalog/registeredSources";
import { currentLasecSimulLanguage } from "../currentLanguage";
import { fileExists, normalizeAbsolutePath, readJsonFile } from "../pathUtils";
import { state, projectSerializer } from "../state";
import { applyModelWorkspaceToCore, rebuildCoreFromSchematicState, pinsForProjectComponent, syncHartSubcircuitPropertiesFromRuntime } from "../core/coreLifecycle";
import { CanonicalTopologyDocument, WebviewComponentCatalogEntry, WebviewComponentModel, WebviewProjectState, WebviewWireModel, nodeEndpoint, portEndpoint } from "../ui/webview/model";
import { ProjectComponent, ProjectDocument, ProjectTopology, createEmptyProject } from "./ProjectTypes";
import { assertTopologyInvariants } from "../ui/webview/topologyDocument";
import { autoRoutedWirePoints } from "../ui/webview/wireTopology";
import { decideSaveTarget } from "./savePolicy";
import { resolveProjectSourcePaths } from "./projectPathPolicy";
import { validateCheckedMcuConfig } from "./checkedMcuProject";
import { checkedMcuSymbolProperties } from "../ui/webview/checkedMcu";
import { isSimulideCircuitPath } from "../import/simulide/SimulideImporter";
import { openSimulideAsLsproj } from "../import/simulide/SimulideOpenWorkflow";
import { isSimulinkModelPath } from "../import/simulink/SimulinkImporter";
import { openSimulinkAsLsproj } from "../import/simulink/SimulinkOpenWorkflow";
import { editModelWorkspaceCommand } from "./modelWorkspaceCommand";
import { createPlantTemplateLookup, embedLegacyPlantReferences, plantDisplayName, plantPinIds, resolvePlantTemplateDir } from "./plantTemplates";
import { currentDocumentDir, projectLocalCatalogEntry, reservedSubsystemTypeIds, syncDocumentSubsystems, tryRegisterExternalSystemFile } from "./subsystemRuntime";
import { hoistEmbeddedSubsystems, importExternalAsSubsystem, importSubsystemDefinitions, isSubsystemTypeId, mapTableRefPaths, rewriteComponentTypeIds } from "../ui/webview/subsystemModel";
import { faceplatesForSave, reconcileScreenButtons, resetScreens, screensForSave } from "../visual/screenStore";
import { migrateLegacyHmiApplication } from "../visual/legacyHmiMigration";
import { LAB_SCREEN_TITLE, createLabScreenDocument, findLabScreen, labScreenButton } from "../visual/labScreens";
import { uniqueScreenId, type VisualDocument } from "../ui/webview/visualDocument";
import { adoptRestoredVisualPanels, closeAllVisualPanels } from "../visual/visualPanels";
import type { ControlMigrationReport } from "../migration/controlLibrary/migrateDocument";
import { MigrationReportWriteError, persistDocumentMigration } from "../migration/controlLibrary/migrationFiles";

export function absoluteSubcircuitRefPath(refPath: string): string {
  if (path.isAbsolute(refPath)) return path.normalize(refPath);
  const baseDir = state.currentProjectFilePath ? path.dirname(state.currentProjectFilePath) : process.cwd();
  return path.resolve(baseDir, refPath);
}

export const absoluteDeviceRefPath = absoluteSubcircuitRefPath;

export function projectWithRelativeExternalRefs(project: ProjectDocument, targetProjectPath: string): ProjectDocument {
  const targetDir = path.dirname(targetProjectPath);
  const portable = (refPath: string): string => {
    const absolutePath = absoluteSubcircuitRefPath(refPath);
    const relativePath = path.relative(targetDir, absolutePath);
    return relativePath && !path.isAbsolute(relativePath) ? relativePath : absolutePath;
  };
  // Sistemas externos: relativo com "/" (o projeto copiado abre também fora do Windows).
  const portableSystemRef = (refPath: string): string => {
    const value = portable(refPath);
    return path.isAbsolute(value) ? value : value.split(path.sep).join("/");
  };
  return {
    ...project,
    components: project.components.map((component) => ({
      ...component,
      ...(component.subcircuitRef?.path ? { subcircuitRef: {
        ...component.subcircuitRef,
        path: portableSystemRef(component.subcircuitRef.path),
      } } : {}),
      ...(component.deviceRef?.path ? { deviceRef: {
        ...component.deviceRef,
        path: portable(component.deviceRef.path),
      } } : {}),
      ...(component.fpga?.sources.length ? { fpga: {
        ...component.fpga,
        sources: component.fpga.sources.map(portable),
      } } : {}),
      ...(component.checkedMcu ? { checkedMcu: {
        ...component.checkedMcu,
        chipDescriptor: portableSystemRef(component.checkedMcu.chipDescriptor),
      } } : {}),
      ...(component.typeId === "mcu.checked" && typeof component.properties.firmwarePath === "string" && component.properties.firmwarePath
        ? { properties: { ...component.properties, firmwarePath: portableSystemRef(component.properties.firmwarePath) } } : {}),
      ...(component.plc ? { plc: {
        ...component.plc,
        ...(component.plc.iecProjectRef ? { iecProjectRef: portable(component.plc.iecProjectRef) } : {}),
        ...(component.plc.artifactRef ? { artifactRef: portable(component.plc.artifactRef) } : {}),
      } } : {}),
    })),
    // Sistemas externos usados DENTRO das definições internas também viajam relativos ao projeto.
    ...(project.subsystems ? { subsystems: project.subsystems.map((definition) => ({
      ...definition,
      components: (definition.components ?? []).map((component) => (component.subcircuitRef?.path
        ? { ...component, subcircuitRef: { ...component.subcircuitRef, path: portableSystemRef(component.subcircuitRef.path) } }
        : component)),
    })) } : {}),
  };
}

export function webviewComponentToProjectComponent(component: WebviewComponentModel): ProjectComponent {
  return {
    id: component.id,
    typeId: component.typeId,
    properties: component.properties,
    label: component.label,
    showId: component.showId,
    showValue: component.showValue,
    showDialValue: component.showDialValue,
    valueLabelPropertyKey: component.valueLabelPropertyKey,
    flipH: component.flipH,
    flipV: component.flipV,
    locked: component.locked,
    hiddenByUser: component.hiddenByUser,
    visual: { x: component.x, y: component.y, rotation: component.rotation },
    subcircuitRef: component.subcircuitRef,
    deviceRef: component.deviceRef,
    fpga: component.fpga,
    plc: component.plc,
    checkedMcu: validateCheckedMcuConfig(component.typeId, component.checkedMcu
      ? { ...component.checkedMcu, pins: component.pins.map(({ id, x, y }) => ({ id, x, y })) }
      : undefined),
  };
}

function validVisualPoints(points: unknown): Array<{ x: number; y: number }> {
  if (!Array.isArray(points)) return [];
  return points
    .filter((point): point is { x: number; y: number } =>
      typeof point === "object" &&
      point !== null &&
      "x" in point &&
      "y" in point &&
      Number.isFinite(point.x) &&
      Number.isFinite(point.y)
    )
    .map((point) => ({ x: point.x, y: point.y }));
}

/** `ProjectComponent` (formato persistido, `.lsproj`/`.lssubcircuit` -- mesmo tipo usado por
 * `catalog/subcircuitDocument.ts::SubcircuitDocument.components`) -> `WebviewComponentModel` (shape
 * vivo da Webview). Único ponto de conversão, reaproveitado tanto pelo circuito principal
 * (`projectToWebviewState`) quanto por "Abrir Subcircuito" (`extension.ts::
 * openSubcircuitForEditingCommand`) -- os dois carregam a MESMA forma de componente interno. */
export function projectComponentToWebviewComponent(component: ProjectComponent, catalog: WebviewComponentCatalogEntry[]): WebviewComponentModel {
  const descriptor = catalog.find((item) => item.typeId === component.typeId);
  const checkedMcu = validateCheckedMcuConfig(component.typeId, component.checkedMcu);
  return {
    id: component.id,
    typeId: component.typeId,
    label: component.label ?? descriptor?.label ?? component.typeId,
    hidden: descriptor?.hidden ?? false,
    showId: component.showId,
    showValue: component.showValue ?? hasShowOnSymbolProperty(descriptor),
    showDialValue: component.showDialValue,
    valueLabelPropertyKey: component.valueLabelPropertyKey,
    flipH: component.flipH,
    flipV: component.flipV,
    locked: component.locked,
    hiddenByUser: component.hiddenByUser,
    x: component.visual?.x ?? 0,
    y: component.visual?.y ?? 0,
    rotation: component.visual?.rotation ?? 0,
    pins: pinsForProjectComponent(component),
    properties: (checkedMcu ? checkedMcuSymbolProperties(component.properties, checkedMcu.profile) : component.properties) as Record<string, string | number | boolean>,
    subcircuitRef: component.subcircuitRef,
    deviceRef: component.deviceRef,
    fpga: component.fpga,
    plc: component.plc,
    checkedMcu,
  };
}

export function projectToWebviewState(project: ProjectDocument, projectDir?: string): WebviewProjectState {
  const catalog = state.schematicState.catalog;
  const visualWirePoints = new Map(
    project.visual.wires.map((wire) => [
      wire.id,
      validVisualPoints(wire.points),
    ])
  );
  const components: WebviewComponentModel[] = project.components.map((component) => {
    const loaded = projectComponentToWebviewComponent(component, catalog);
    // Referência a sistema externo: absoluta em memória (copiar/colar entre pastas resolve no destino).
    const mapped = projectDir && loaded.subcircuitRef?.path && !path.isAbsolute(loaded.subcircuitRef.path)
      ? { ...loaded, subcircuitRef: { ...loaded.subcircuitRef, path: path.resolve(projectDir, loaded.subcircuitRef.path) } }
      : loaded;
    if (!projectDir || (!mapped.fpga && !mapped.plc && !mapped.checkedMcu)) return mapped;
    return {
      ...mapped,
      ...(mapped.checkedMcu ? { checkedMcu: {
        ...mapped.checkedMcu,
        chipDescriptor: resolveProjectSourcePaths([mapped.checkedMcu.chipDescriptor], projectDir)[0]!,
      } } : {}),
      ...(mapped.fpga ? { fpga: {
        ...mapped.fpga,
        sources: resolveProjectSourcePaths(mapped.fpga.sources, projectDir),
      } } : {}),
      ...(mapped.plc ? { plc: {
        ...mapped.plc,
        ...(mapped.plc.iecProjectRef ? { iecProjectRef: resolveProjectSourcePaths([mapped.plc.iecProjectRef], projectDir)[0] } : {}),
        ...(mapped.plc.artifactRef ? { artifactRef: resolveProjectSourcePaths([mapped.plc.artifactRef], projectDir)[0] } : {}),
      } } : {}),
    };
  });
  // Projetos salvos antes das duas entradas diferenciais tinham um único pino
  // `pressure`. A identidade da ligação passa a `high`; `low` fica em zero até
  // o usuário conectar a segunda pressão.
  const legacyLd301Ids = new Set(components
    .filter((component) => component.typeId === "subcircuits.hart.smar_ld301")
    .map((component) => component.id));
  const migrateLd301Endpoint = <T extends { kind: string; componentId?: string; pinId?: string }>(endpoint: T): T =>
    endpoint.kind === "port" && endpoint.pinId === "pressure" && endpoint.componentId && legacyLd301Ids.has(endpoint.componentId)
      ? { ...endpoint, pinId: "high" } : endpoint;
  // `ProjectTopology` (`ProjectTypes.ts`, formato persistido) e `CanonicalTopologyDocument`
  // (`model.ts`, modelo vivo) têm a MESMA forma de endpoint (`{kind:"port"|"node",...}`) desde a
  // Fase C completa (`.spec` seção 25.6) -- só o nome do campo de geometria difere (`vertices` no
  // arquivo, `points` no vivo, por convenção já estabelecida em cada camada). Conversão direta,
  // sem ponte/função auxiliar.
  const topology: CanonicalTopologyDocument = {
    revision: project.topology.revision,
    nodes: project.topology.nodes,
    conductors: project.topology.conductors.map((conductor): WebviewWireModel => {
      const points = (conductor.vertices.length > 0 ? conductor.vertices : visualWirePoints.get(conductor.id));
      return {
        id: conductor.id,
        from: migrateLd301Endpoint(conductor.from),
        to: migrateLd301Endpoint(conductor.to),
        ...(conductor.hidden ? { hidden: true } : {}),
        ...(conductor.lineClass ? { lineClass: conductor.lineClass } : {}),
        ...(points && points.length > 0 ? { points } : {}),
      };
    }),
  };
  // Validação de invariante (nó/condutor duplicado, endpoint órfão, comprimento zero) já rodou no
  // load -- `ProjectSerializer.ts::validateTopology` rejeita o arquivo antes de chegar aqui; esta
  // função só projeta o documento já validado pro shape vivo, não normaliza nada de novo.
  return {
    locale: currentLasecSimulLanguage(),
    catalog,
    components,
    hmiApplication: project.hmiApplication,
    calculusLab: project.calculusLab,
    // Caminhos de sistemas externos usados dentro das definições: absolutos em memória (como os dos
    // componentes acima); `projectWithRelativeExternalRefs` volta a relativizar ao gravar.
    subsystems: projectDir ? mapTableRefPaths(project.subsystems ?? [], (refPath) => (path.isAbsolute(refPath) ? path.normalize(refPath) : path.resolve(projectDir, refPath))) : project.subsystems ?? [],
    controlDesignProject: project.controlDesignProject,
    identProject: project.identProject,
    modelWorkspace: project.modelWorkspace,
    topology,
    viewport: project.visual.viewport,
    selectedComponentIds: [],
    selectedWireIds: [],
    symbolElements: [],
    iconElements: [],
    exposedComponents: [],
    exportedPropertyComponentIds: [],
  };
}

/** Sistemas EXTERNOS usados por referência (`subcircuitRef.path`): lê cada arquivo, registra no Core
 * (com os subsistemas internos dele em espaço de nomes próprio) e cria a entrada de catálogo do
 * projeto. Subsistemas internos não passam por aqui (ver `syncDocumentSubsystems`). */
async function resolveProjectSubcircuitReferences(projectDir: string): Promise<void> {
  const componentsWithRef = state.schematicState.components.filter((component) => component.subcircuitRef?.path && !isSubsystemTypeId(component.typeId));
  if (componentsWithRef.length === 0) return;

  const language = currentLasecSimulLanguage();
  const newCatalogEntries: WebviewComponentCatalogEntry[] = [];
  const updatedComponents = new Map<string, WebviewComponentModel>();
  let missingCount = 0;
  const mcuTypeIds = new Set(state.schematicState.catalog.filter((entry) => entry.registeredSourceKind === "mcu-adapter").map((entry) => entry.typeId));

  for (const component of componentsWithRef) {
    const ref = component.subcircuitRef!;
    const absolutePath = normalizeAbsolutePath(projectDir, ref.path);
    if (!fileExists(absolutePath)) {
      missingCount++;
      continue;
    }
    // O Core pode ainda estar subindo (projeto restaurado na ativação): a reconstrução registra de
    // novo (`registerProjectSubcircuitsInCore`), então aqui é só uma tentativa antecipada.
    await tryRegisterExternalSystemFile(absolutePath);
    const parsed = parseSubcircuitManifest(readJsonFile(absolutePath) as Record<string, unknown>, path.dirname(absolutePath), language, mcuTypeIds);
    if (parsed.schemaVersionRejected || !parsed.typeId) {
      // Versão de formato antiga tratada igual a "arquivo ausente" (placeholder/relink) -- nunca
      // meio-carregado com pinos/símbolo desatualizados.
      missingCount++;
      continue;
    }
    const newPinIds = parsed.pinIds.length > 0 ? parsed.pinIds : Array.from({ length: parsed.pinCount }, (_, index) => `pin-${index + 1}`);
    newCatalogEntries.push(projectLocalCatalogEntry(parsed, absolutePath));
    updatedComponents.set(component.id, {
      ...component,
      typeId: parsed.typeId,
      pins: newPinIds.map((id, index) => ({ id, x: 0, y: index * 12 })),
      // Em memória o caminho fica ABSOLUTO (copiar/colar entre pastas resolve no destino); ao salvar
      // volta a relativo à pasta do projeto (`projectWithRelativeExternalRefs`).
      subcircuitRef: { path: absolutePath, lastKnownTypeId: parsed.typeId, lastKnownPinIds: newPinIds },
    });
  }

  if (newCatalogEntries.length > 0 || updatedComponents.size > 0) {
    const catalogTypeIds = new Set(newCatalogEntries.map((entry) => entry.typeId));
    state.schematicState = {
      ...state.schematicState,
      catalog: [...state.schematicState.catalog.filter((entry) => !catalogTypeIds.has(entry.typeId)), ...newCatalogEntries],
      components: state.schematicState.components.map((component) => updatedComponents.get(component.id) ?? component),
    };
  }

  if (missingCount > 0) {
    vscode.window.showWarningMessage(
      `${missingCount} sistema(s) externo(s) não encontrado(s). Clique com o botão direito no bloco para localizar o arquivo.`
    );
  }
}

/** Mesma resolução da abertura, para o documento aberto (ex.: sistema externo colado de outro
 * projeto). Referências por caminho relativo usam a pasta do documento atual. */
export function resolveCurrentProjectSubcircuitReferences(): Promise<void> {
  return resolveProjectSubcircuitReferences(currentDocumentDir());
}

function plantTemplateLookup(): ReturnType<typeof createPlantTemplateLookup> {
  return createPlantTemplateLookup(state.extensionContext ? resolvePlantTemplateDir(state.extensionContext.extensionPath) : undefined);
}

/** Migração de leitura de projetos gravados quando as plantas eram registradas globalmente (guardam
 * só o `typeId`, em qualquer nível): cada planta vira uma definição interna da tabela. */
function embedLegacyPlants(project: ProjectDocument): { project: ProjectDocument; count: number } {
  const lookup = plantTemplateLookup();
  const top = embedLegacyPlantReferences(project.components, lookup);
  let count = top.embedded.length;
  const table = (project.subsystems ?? []).map((definition) => {
    const nested = embedLegacyPlantReferences((definition.components ?? []) as unknown as ProjectComponent[], lookup);
    count += nested.embedded.length;
    return nested.embedded.length > 0 ? { ...definition, components: nested.components } : definition;
  });
  if (count === 0) return { project, count: 0 };
  const hoisted = hoistEmbeddedSubsystems(top.components, table);
  return { project: { ...project, components: hoisted.components, subsystems: hoisted.table }, count };
}

/** O projeto aberto funciona igual; só o arquivo em disco ainda não contém a planta. Avisa e
 * oferece salvar -- nunca grava sozinho. */
function notifyLegacyPlantsEmbedded(count: number, projectFilePath: string | undefined): void {
  if (count === 0) return;
  const english = currentLasecSimulLanguage() === "en";
  const save = english ? "Save" : "Salvar";
  const name = projectFilePath ? path.basename(projectFilePath) : "";
  const message = english
    ? `${count} plant(s) that used to come from the global catalog became internal subsystems of this project${name ? ` (${name})` : ""}. Save the project so the file contains them and no longer depends on any registration.`
    : `${count} planta(s) que antes vinham do catálogo global viraram subsistemas internos deste projeto${name ? ` (${name})` : ""}. Salve o projeto para que o arquivo passe a contê-las e não dependa de nenhum registro.`;
  void vscode.window.showInformationMessage(message, save).then((choice) => {
    // Só salva o MESMO projeto do aviso (o usuário pode ter trocado de projeto antes de clicar).
    if (choice === save && projectFilePath && state.currentProjectFilePath === projectFilePath) void saveProjectCommand();
  });
}

/**
 * Insere no documento aberto uma planta-modelo (`subcircuits/plants.json`) como subsistema INTERNO --
 * usado pelo Laboratório de Cálculo. Uma cópia idêntica já incorporada é reaproveitada (mesma
 * definição, outra instância). `undefined` quando o modelo não existe no pacote.
 */
export async function insertEmbeddedPlant(typeId: string, syncSchematicPanel: () => void): Promise<string | undefined> {
  const loaded = plantTemplateLookup()(typeId);
  if (!loaded) return undefined;
  const imported = importExternalAsSubsystem(state.schematicState.subsystems ?? [], loaded.manifest, { reservedTypeIds: reservedSubsystemTypeIds(), reuseEquivalent: true });
  state.schematicState = { ...state.schematicState, subsystems: imported.table };
  await syncDocumentSubsystems();
  const entry = state.schematicState.catalog.find((candidate) => candidate.typeId === imported.typeId);
  const components = state.schematicState.components;
  const componentId = `component-${Date.now()}-${Math.floor(Math.random() * 1_000_000)}`;
  const component: WebviewComponentModel = {
    id: componentId,
    typeId: imported.typeId,
    label: nextIndexedLabel(imported.typeId, plantDisplayName(loaded.manifest), components),
    hidden: false,
    showDialValue: false,
    x: 140 + components.length * 24,
    y: 140 + components.length * 24,
    rotation: 0,
    pins: (entry?.pinIds ?? plantPinIds(loaded.manifest)).map((id, index) => ({ id, x: 0, y: index * 12 })),
    properties: {},
  };
  state.schematicState = { ...state.schematicState, components: [...components, component], selectedComponentIds: [componentId], selectedWireIds: [] };
  syncSchematicPanel();
  await rebuildCoreFromSchematicState();
  return componentId;
}

/** O que `ProjectSerializer` de fato persiste (ver `ProjectSerializer.ts::save`) -- usado tanto pra
 * gravar o snapshot "salvo por último" (`markProjectSaved`) quanto pra decidir se há alteração não
 * salva (`isProjectDirty`). Comparação estrutural (`JSON.stringify`) é barata o bastante pro
 * tamanho típico de um esquemático e evita persistir/computar um diff campo a campo à parte. */
/** Definições como vão para o arquivo: cada uma com o Faceplate dela (`subsystems[].faceplate`), que em
 * memória vive na loja de documentos visuais (`screenStore.ts`), não na tabela. */
function subsystemsForSave(): NonNullable<WebviewProjectState["subsystems"]> {
  const faceplates = faceplatesForSave();
  return (state.schematicState.subsystems ?? []).map((definition) => {
    const { faceplate: _stale, ...rest } = definition as typeof definition & { faceplate?: unknown };
    const faceplate = faceplates.get(definition.typeId);
    return (faceplate ? { ...rest, faceplate } : rest) as typeof definition;
  });
}

function projectContentSnapshot(): {
  components: WebviewProjectState["components"];
  topology: WebviewProjectState["topology"];
  visualDocuments: ReturnType<typeof screensForSave>;
  hmiApplication: WebviewProjectState["hmiApplication"];
  calculusLab: WebviewProjectState["calculusLab"];
  controlDesignProject: WebviewProjectState["controlDesignProject"];
  identProject: WebviewProjectState["identProject"];
  modelWorkspace: WebviewProjectState["modelWorkspace"];
  subsystems: WebviewProjectState["subsystems"];
} {
  return {
    components: state.schematicState.components,
    subsystems: structuredClone(subsystemsForSave()),
    topology: state.schematicState.topology,
    visualDocuments: structuredClone(screensForSave()),
    hmiApplication: state.schematicState.hmiApplication ? structuredClone(state.schematicState.hmiApplication) : undefined,
    calculusLab: state.schematicState.calculusLab ? structuredClone(state.schematicState.calculusLab) : undefined,
    controlDesignProject: state.schematicState.controlDesignProject ? structuredClone(state.schematicState.controlDesignProject) : undefined,
    identProject: state.schematicState.identProject ? structuredClone(state.schematicState.identProject) : undefined,
    modelWorkspace: state.schematicState.modelWorkspace ? structuredClone(state.schematicState.modelWorkspace) : undefined,
  };
}

function markProjectSaved(): void {
  state.lastSavedProjectState = projectContentSnapshot();
  state.schematicPanel?.setDirty(false);
}

/** `undefined` (projeto novo, nunca salvo) conta como "sujo" assim que há QUALQUER componente --
 * um esquemático vazio recém-aberto não deve disparar aviso nenhum. */
export function isProjectDirty(): boolean {
  const current = projectContentSnapshot();
  if (!state.lastSavedProjectState) return current.components.length > 0 || current.topology.conductors.length > 0 || current.visualDocuments.length > 0 || Boolean(current.hmiApplication) || Boolean(current.calculusLab) || Boolean(current.controlDesignProject) || Boolean(current.identProject) || (current.modelWorkspace?.length ?? 0) > 0 || (current.subsystems?.length ?? 0) > 0;
  return JSON.stringify(current) !== JSON.stringify(state.lastSavedProjectState);
}

/** Chamado por `syncSchematicPanel()` (roda depois de toda mutação relevante) -- mantém o indicador
 * "●" no título da aba em sincronia sem precisar instrumentar cada handler de mutação
 * individualmente. */
export function refreshDirtyIndicator(): void {
  state.schematicPanel?.setDirty(isProjectDirty());
}

// ── Arquivos recentes (MRU) ─────────────────────────────────────────────────────────────────────
// Achado de auditoria de UI 2026-07-09: SimulIDE mantém uma lista de até `MaxRecentFiles` circuitos
// recentes (toolbar/menu dedicados); LasecSimul só tinha o diálogo nativo de Abrir/Salvar avulso.
// Persistido em `ExtensionContext.globalState` (mesmo padrão de `TrustStore.ts`) -- sobrevive a
// reinícios do VSCode, local à máquina (não sincroniza, é só uma lista de caminhos de arquivo).

const RECENT_PROJECTS_KEY = "lasecsimul.recentProjectPaths";
const MAX_RECENT_PROJECTS = 10;

/** Filtra caminhos que não existem mais no disco -- uma lista "recentes" com entradas mortas é pior
 * que uma lista vazia (usuário clica, dá erro). Não persiste a filtragem de volta aqui (efeito
 * colateral surpreendente numa função de leitura); quem ESCREVE (`addRecentProjectPath`) já grava
 * só o que existia no momento. */
export function recentProjectPaths(): string[] {
  if (!state.extensionContext) return [];
  const stored = state.extensionContext.globalState.get<string[]>(RECENT_PROJECTS_KEY, []);
  return stored.filter((filePath) => fileExists(filePath));
}

async function addRecentProjectPath(filePath: string): Promise<void> {
  if (!state.extensionContext) return;
  const stored = state.extensionContext.globalState.get<string[]>(RECENT_PROJECTS_KEY, []);
  const deduped = [filePath, ...stored.filter((existing) => existing !== filePath)].slice(0, MAX_RECENT_PROJECTS);
  await state.extensionContext.globalState.update(RECENT_PROJECTS_KEY, deduped);
}

/** Comando `lasecsimul.openRecentProject` -- QuickPick nativo do VSCode (sem UI nova na Webview,
 * mesmo espírito de outros comandos só-Command-Palette do projeto) com os últimos projetos
 * abertos/salvos. Reaproveita EXATAMENTE o mesmo caminho de carga de `openProjectCommand` (dirty
 * check, `projectToWebviewState`, resolução de subcircuitos, `rebuildCoreFromSchematicState`) --
 * só troca de onde o `filePath` vem (QuickPick em vez de `showOpenDialog`). */
export async function openRecentProjectCommand(options: {
  extensionUri: vscode.Uri;
  beforeOpen?: () => void;
  /** Depois de o projeto abrir e o Core recebê-lo. */
  afterOpen?: () => void;
  resolveExternalDeviceReferences?: (projectDir: string) => Promise<void>;
  openSchematicEditor: (extensionUri: vscode.Uri) => void;
  syncSchematicPanel: () => void;
}): Promise<void> {
  if (!warnIfEditingSubcircuit()) return;
  const paths = recentProjectPaths();
  if (paths.length === 0) {
    vscode.window.showInformationMessage("Nenhum projeto recente ainda.");
    return;
  }
  const picked = await vscode.window.showQuickPick(
    paths.map((filePath) => ({ label: path.basename(filePath), description: filePath, filePath })),
    { placeHolder: "Abrir projeto recente" }
  );
  if (!picked) return;
  if (!(await confirmDiscardUnsavedChanges())) return;
  await openProjectFile(picked.filePath, options);
}

/** Abrir/Salvar/Importar Projeto usam o formato `.lsproj` (`ProjectDocument`), incompatível com o
 * circuito INTERNO de um `.lssubcircuit` sendo editado via "Abrir Subcircuito" (ver `state.
 * subcircuitEditingStack`/`extension.ts::openSubcircuitForEditingCommand`) -- rodar qualquer um deles
 * nessa hora sobrescreveria a sessão de edição sem gravá-la de volta primeiro. `true` == pode seguir. */
function warnIfEditingSubcircuit(): boolean {
  if (state.subcircuitEditingStack.length === 0) return true;
  vscode.window.showWarningMessage(
    "Termine a edição do sistema/subsistema atual (\"Voltar ao nível superior\" até o projeto) antes de abrir, salvar ou importar um projeto."
  );
  return false;
}

/** `true` == usuário confirmou continuar (ou não havia nada pra perder); `false` == cancelou. */
async function confirmDiscardUnsavedChanges(): Promise<boolean> {
  if (!isProjectDirty()) return true;
  const save = "Salvar";
  const discard = "Descartar";
  // Sem botão "Cancelar" explícito -- o modal já oferece isso via Escape/X, retornando `undefined`.
  const choice = await vscode.window.showWarningMessage(
    "O esquemático atual tem alterações não salvas. O que deseja fazer antes de continuar?",
    { modal: true },
    save,
    discard
  );
  if (choice === save) {
    await saveProjectCommand();
    return !isProjectDirty(); // usuário pode ter cancelado o diálogo de salvar -- ainda sujo, não continua
  }
  return choice === discard;
}

/** Valida a topologia, monta o `ProjectDocument` e grava em `filePath` -- núcleo compartilhado por
 * `saveProjectCommand` (grava direto, sem diálogo) e `saveProjectAsCommand` (sempre com diálogo).
 * `state.schematicState.topology` JÁ é o documento canônico (Fase C completa, `.spec` seção 25.6) --
 * só falta validar antes de gravar e renomear `points` (campo vivo) pra `vertices` (campo
 * persistido, mesma convenção já usada por `ProjectTopology`). */
async function writeProjectToFile(filePath: string): Promise<boolean> {
  try {
    await syncHartSubcircuitPropertiesFromRuntime();
  } catch (err) {
    vscode.window.showErrorMessage(`Nao foi possivel capturar a configuracao HART atual antes de salvar: ${err instanceof Error ? err.message : String(err)}`);
    return false;
  }
  const canonicalTopology: ProjectTopology = {
    revision: state.schematicState.topology.revision,
    nodes: state.schematicState.topology.nodes,
    conductors: state.schematicState.topology.conductors.map((wire) => ({
      id: wire.id,
      from: wire.from,
      to: wire.to,
      vertices: wire.points ?? [],
      ...(wire.hidden ? { hidden: true } : {}),
      ...(wire.lineClass ? { lineClass: wire.lineClass } : {}),
    })),
  };
  try {
    assertTopologyInvariants(
      { revision: canonicalTopology.revision, nodes: canonicalTopology.nodes, conductors: state.schematicState.topology.conductors },
      new Set(state.schematicState.components.map((component) => component.id))
    );
  } catch (err) {
    vscode.window.showErrorMessage(`Não foi possível salvar o projeto: topologia inválida (${err instanceof Error ? err.message : String(err)})`);
    return false;
  }
  const project: ProjectDocument = projectWithRelativeExternalRefs({
    ...createEmptyProject(),
    components: state.schematicState.components.map(webviewComponentToProjectComponent),
    wires: [],
    topology: canonicalTopology,
    visualDocuments: screensForSave(),
    calculusLab: state.schematicState.calculusLab,
    subsystems: subsystemsForSave(),
    controlDesignProject: state.schematicState.controlDesignProject,
    identProject: state.schematicState.identProject,
    modelWorkspace: state.schematicState.modelWorkspace,
    visual: {
      wires: state.schematicState.topology.conductors
        .filter((wire) => wire.points && wire.points.length > 0)
        .map((wire) => ({ id: wire.id, points: wire.points })),
      viewport: state.schematicState.viewport,
    },
  }, filePath);
  try {
    await projectSerializer.save(filePath, project);
  } catch (err) {
    vscode.window.showErrorMessage(`Não foi possível salvar o projeto: ${err instanceof Error ? err.message : String(err)}`);
    return false;
  }
  state.currentProjectFilePath = filePath;
  markProjectSaved();
  await addRecentProjectPath(filePath);
  vscode.window.showInformationMessage(`Projeto LasecSimul salvo em ${filePath}`);
  return true;
}

/** Botão "Salvar" da toolbar -- grava direto no arquivo já associado ao projeto
 * (`state.currentProjectFilePath`), sem diálogo nenhum. Só cai pro fluxo de "Salvar Como" (diálogo
 * de arquivo) quando ainda não há nenhum arquivo associado (projeto novo, nunca salvo) -- antes
 * disto, o botão "Salvar" sempre abria o diálogo, igual a "Salvar Como", mesmo pra um projeto já
 * salvo antes. */
export async function saveProjectCommand(): Promise<void> {
  if (!warnIfEditingSubcircuit()) return;
  const decision = decideSaveTarget(state.currentProjectFilePath);
  if (decision.kind === "saveAs") {
    await saveProjectAsCommand();
    return;
  }
  await writeProjectToFile(decision.filePath);
}

/** Botão "Salvar Como" da toolbar -- sempre mostra o diálogo de arquivo, mesmo que o projeto já
 * tenha um arquivo associado. */
export async function saveProjectAsCommand(): Promise<void> {
  if (!warnIfEditingSubcircuit()) return;
  const uri = await vscode.window.showSaveDialog({ filters: { "LasecSimul Project": ["lsproj"] } });
  if (!uri) return;
  await writeProjectToFile(uri.fsPath);
}

/** Mesmo par de guardas antes de qualquer troca de projeto que SUBSTITUI `state.schematicState`
 * (Abrir Projeto, Abrir Recente, editor personalizado de `.lsproj` no double-click do Explorer) --
 * extraído pra ficar num só lugar assim que surgiu um 2º chamador, evitando que um deles esqueça uma
 * das duas checagens (ex: double-click sobrescrevendo silenciosamente uma sessão de edição de
 * subcircuito ou alterações não salvas). `true` == pode prosseguir com a troca. */
export async function canReplaceCurrentProject(): Promise<boolean> {
  if (!warnIfEditingSubcircuit()) return false;
  return confirmDiscardUnsavedChanges();
}

export async function openProjectCommand(options: {
  extensionUri: vscode.Uri;
  beforeOpen?: () => void;
  /** Depois de o projeto abrir e o Core recebê-lo. */
  afterOpen?: () => void;
  resolveExternalDeviceReferences?: (projectDir: string) => Promise<void>;
  openSchematicEditor: (extensionUri: vscode.Uri) => void;
  syncSchematicPanel: () => void;
}): Promise<void> {
  if (!(await canReplaceCurrentProject())) return;
  const uris = await vscode.window.showOpenDialog({
    filters: {
      "LasecSimul / SimulIDE / Simulink": ["lsproj", "sim1", "sim2", "slx", "mdl"],
      "LasecSimul Project": ["lsproj"],
      "SimulIDE Circuit": ["sim1", "sim2"],
      "Simulink Model": ["slx", "mdl"],
    },
    canSelectMany: false,
  });
  const selected = uris?.[0];
  if (!selected) return;
  await openSupportedProjectFile(selected.fsPath, options);
}

/**
 * Única porta de entrada de arquivos de projeto suportados. `.lsproj` segue pelo pipeline nativo;
 * `.sim1`/`.sim2` é convertido para `.lsproj` no mesmo diretório e só então aberto pelo mesmo
 * pipeline (usado tanto pelo diálogo "Abrir Projeto" acima quanto pelo clique direto no Explorer,
 * ver `SimulideImportCustomEditorProvider`).
 */
export async function openSupportedProjectFile(filePath: string, options: {
  extensionUri: vscode.Uri;
  beforeOpen?: () => void;
  /** Depois de o projeto abrir e o Core recebê-lo. */
  afterOpen?: () => void;
  resolveExternalDeviceReferences?: (projectDir: string) => Promise<void>;
  openSchematicEditor: (extensionUri: vscode.Uri) => void;
  syncSchematicPanel: () => void;
}): Promise<void> {
  const extension = path.extname(filePath).toLowerCase();
  if (extension === ".lsproj") {
    await openProjectFile(filePath, options);
    return;
  }
  if (isSimulideCircuitPath(filePath)) {
    await openSimulideAsLsproj(filePath, (convertedPath) => openProjectFile(convertedPath, options));
    return;
  }
  // Modelo do Simulink: convertido para `.lsproj` com a biblioteca equivalente (docs/66) e aberto.
  if (isSimulinkModelPath(filePath)) {
    await openSimulinkAsLsproj(filePath, options.extensionUri.fsPath, (convertedPath) => openProjectFile(convertedPath, options),
      () => editModelWorkspaceCommand(async () => { refreshDirtyIndicator(); await applyModelWorkspaceToCore(); }));
    return;
  }
  vscode.window.showErrorMessage(`Formato de projeto não suportado: ${extension || filePath}`);
}

/** Abertura não-interativa pelo mesmo pipeline de produção. O harness E2E usa este ponto em vez
 * de falsificar estado dentro da Webview. */
export async function openProjectFile(filePath: string, options: {
  extensionUri: vscode.Uri;
  beforeOpen?: () => void;
  /** Depois de o projeto abrir e o Core recebê-lo. */
  afterOpen?: () => void;
  resolveExternalDeviceReferences?: (projectDir: string) => Promise<void>;
  openSchematicEditor: (extensionUri: vscode.Uri) => void;
  syncSchematicPanel: () => void;
}): Promise<void> {
  let project: ProjectDocument;
  let controlMigration: ControlMigrationReport | undefined;
  try {
    ({ project, controlMigration } = await projectSerializer.loadWithMigration(filePath));
  } catch (err) {
    vscode.window.showErrorMessage(`Não foi possível abrir o projeto: ${err instanceof Error ? err.message : String(err)}`);
    return;
  }
  // Blocos legados `control.*` convertidos para a biblioteca equivalente ao Simulink (docs/69): o
  // arquivo é regravado no formato novo com backup verificado do original e relatório ao lado. Sem
  // permissão de escrita, o projeto abre migrado em memória e fica marcado como não salvo.
  let migrationUnsaved = false;
  if (controlMigration) {
    try {
      const migratedProject = project;
      await persistDocumentMigration(filePath, controlMigration, () => projectSerializer.save(filePath, migratedProject));
    } catch (err) {
      migrationUnsaved = !(err instanceof MigrationReportWriteError);
      const advice = migrationUnsaved ? "Salve o projeto em outro local." : "O arquivo j\u00e1 foi salvo; confira a pasta de backup e o relat\u00f3rio de auditoria.";
      vscode.window.showWarningMessage(`O projeto foi convertido para a nova biblioteca de blocos, mas ocorreu um problema ao registrar a migra\u00e7\u00e3o: ${err instanceof Error ? err.message : String(err)}. ${advice}`);
    }
  }
  options.beforeOpen?.();
  const legacyPlants = embedLegacyPlants(project);
  state.currentProjectFilePath = filePath;
  // O projeto anterior sai inteiro, inclusive os subcircuitos/plantas que eram SÓ dele: sem isto as
  // definições incorporadas dele continuavam no catálogo e eram registradas de novo no Core a cada
  // reconstrução (`registerProjectSubcircuitsInCore`) enquanto outro projeto estava aberto.
  state.schematicState = { ...state.schematicState, catalog: state.schematicState.catalog.filter((entry) => !entry.projectLocal) };
  state.schematicState = projectToWebviewState(legacyPlants.project, path.dirname(filePath));
  const convertedScreens = adoptProjectScreens(legacyPlants.project);
  await syncDocumentSubsystems();
  await resolveProjectSubcircuitReferences(path.dirname(filePath));
  await options.resolveExternalDeviceReferences?.(path.dirname(filePath));
  // Depois de resolver subcircuitos/dispositivos: a geometria de pino/caixa já é a definitiva.
  if (project.visual.wireRoutes !== "explicit") freezeLegacyAutomaticRoutes();
  // Opening a project replaces the whole document, including its conductors.
  // A full snapshot repairs any stale state retained by an existing webview.
  options.openSchematicEditor(options.extensionUri);
  options.syncSchematicPanel();
  markProjectSaved();
  if (migrationUnsaved) {
    state.lastSavedProjectState = undefined;
    refreshDirtyIndicator();
  }
  // A HMI antiga e/ou o Laboratório antigo viraram Telas HMI só na memória: o arquivo ainda está no
  // formato anterior.
  if (convertedScreens.length > 0) {
    state.lastSavedProjectState = undefined;
    refreshDirtyIndicator();
    const names = convertedScreens.map((title) => `"${title}"`).join(" e ");
    vscode.window.showInformationMessage(`Este projeto agora usa ${convertedScreens.length > 1 ? "as Telas HMI" : "a Tela HMI"} ${names} (botão no esquemático, Controle › Ferramentas). Salve o projeto para gravar no formato novo.`);
  }
  await addRecentProjectPath(filePath);
  await rebuildCoreFromSchematicState();
  notifyLegacyPlantsEmbedded(legacyPlants.count, filePath);
  options.afterOpen?.();
}

/** Telas do projeto aberto: as gravadas (`visualDocuments`) e, num arquivo anterior, a HMI única
 * (`legacyHmiMigration.ts`) e as atividades do Laboratório (`labScreens.ts`) convertidas em tela + botão.
 * Devolve os títulos das telas convertidas. */
function adoptProjectScreens(project: ProjectDocument): string[] {
  const documents = [...(project.visualDocuments ?? [])];
  const converted: string[] = [];
  // Faceplates das definições (`subsystems[].faceplate`) vão para a loja de documentos visuais; a tabela
  // em memória fica só com o que o Core e o esquemático usam.
  for (const definition of project.subsystems ?? []) {
    const faceplate = (definition as { faceplate?: unknown }).faceplate;
    if (faceplate && typeof faceplate === "object") documents.push(faceplate as VisualDocument);
  }
  if ((state.schematicState.subsystems ?? []).some((definition) => "faceplate" in definition)) {
    state.schematicState = {
      ...state.schematicState,
      subsystems: (state.schematicState.subsystems ?? []).map((definition) => {
        const { faceplate: _moved, ...rest } = definition as typeof definition & { faceplate?: unknown };
        return rest as typeof definition;
      }),
    };
  }
  if (project.hmiApplication) {
    const { document, button } = migrateLegacyHmiApplication(project.hmiApplication, state.schematicState.components,
      new Set(documents.map((doc) => doc.id)), new Set(state.schematicState.components.map((component) => component.id)));
    documents.push(document);
    state.schematicState = { ...state.schematicState, components: [...state.schematicState.components, button], hmiApplication: undefined };
    converted.push(document.title);
  }
  const labActivities = project.calculusLab?.activities ?? [];
  if (labActivities.length > 0 && !findLabScreen(documents)) {
    // docs/64 §1: as atividades viram páginas de uma Tela HMI do Laboratório (refeitas, não embrulhadas).
    const id = uniqueScreenId(new Set(documents.map((doc) => doc.id)));
    documents.push(createLabScreenDocument(id, LAB_SCREEN_TITLE, labActivities));
    const components = state.schematicState.components;
    const button = labScreenButton(id, LAB_SCREEN_TITLE, components, new Set(components.map((component) => component.id)));
    state.schematicState = { ...state.schematicState, components: [...components, button] };
    converted.push(LAB_SCREEN_TITLE);
  }
  if (labActivities.length > 0 || project.calculusLab) state.schematicState = { ...state.schematicState, calculusLab: undefined };
  closeAllVisualPanels();
  resetScreens(documents);
  reconcileScreenButtons();
  adoptRestoredVisualPanels();
  return converted;
}

/** Arquivos anteriores à rota explícita não gravavam os cantos de um fio roteado automaticamente:
 * o desenho era recalculado a cada render, desviando dos componentes. Agora a rota de um fio é a
 * gravada (`wireTopology.ts::wirePolylinePoints`); sem isto, esses fios abririam como retas/"L"
 * passando por cima de componentes. Roda o MESMO roteador uma única vez na abertura e grava o
 * resultado -- o projeto abre com a aparência de antes e, daí em diante, só muda quando o usuário
 * edita. Fios que já tinham vértices não são tocados. */
function freezeLegacyAutomaticRoutes(): void {
  const { components, topology } = state.schematicState;
  let changed = false;
  const conductors = topology.conductors.map((wire) => {
    if (wire.points && wire.points.length > 0) return wire;
    const routed = autoRoutedWirePoints(components, wire, topology.nodes);
    if (!routed || routed.length === 0) return wire;
    changed = true;
    return { ...wire, points: routed };
  });
  if (changed) state.schematicState = { ...state.schematicState, topology: { ...topology, conductors } };
}

let importIdCounter = 0;
function nextImportedId(prefix: string): string {
  importIdCounter += 1;
  return `${prefix}-imported-${Date.now()}-${importIdCounter}`;
}

/** "Importar Circuito" (achado de auditoria de UI 2026-07-09, paridade com `Circuit::importCircuit()`
 * real do SimulIDE) -- MESCLA outro `.lsproj` no esquemático ABERTO (diferente de "Abrir Projeto",
 * que SUBSTITUI). IDs de componente/fio remapeados (mesma técnica de `pasteClipboardItems` na
 * Webview, agora do lado Extension já que o gatilho é um comando nativo, sem round-trip de IPC
 * pra montar os itens antes de inserir -- `state.schematicState` é mutado direto, `syncSchematicPanel`
 * já sabe computar o patch incremental certo). Posições NÃO deslocadas (ao contrário de colar) --
 * um circuito importado normalmente já tem seu próprio layout coerente; deslocar tudo por um valor
 * fixo só ajudaria a evitar sobreposição num caso especial (importar o MESMO arquivo duas vezes),
 * não vale a complexidade extra pra este caso raro. */
export async function importProjectCommand(options: { syncSchematicPanel: () => void }): Promise<void> {
  if (!warnIfEditingSubcircuit()) return;
  if (!state.schematicPanel) {
    vscode.window.showInformationMessage("Abra ou crie um esquemático antes de importar um circuito nele.");
    return;
  }
  const uris = await vscode.window.showOpenDialog({ filters: { "LasecSimul Project": ["lsproj"] }, canSelectMany: false });
  const selected = uris?.[0];
  if (!selected) return;

  let project: ProjectDocument;
  try {
    project = await projectSerializer.load(selected.fsPath);
  } catch (err) {
    vscode.window.showErrorMessage(`Não foi possível importar o projeto: ${err instanceof Error ? err.message : String(err)}`);
    return;
  }

  const legacyPlants = embedLegacyPlants(project);
  const imported = projectToWebviewState(legacyPlants.project, path.dirname(selected.fsPath));
  // Definições internas do projeto importado: entram na tabela deste com remapeamento (nunca
  // sobrescrevem, nunca criam vínculo com o arquivo de origem).
  const importedTable = importSubsystemDefinitions(state.schematicState.subsystems ?? [], imported.subsystems ?? [], reservedSubsystemTypeIds());
  imported.components = rewriteComponentTypeIds(imported.components, importedTable.typeIdMap);
  const idMap = new Map<string, string>();
  const components: WebviewComponentModel[] = imported.components.map((component) => {
    const nextComponentId = nextImportedId("component");
    idMap.set(component.id, nextComponentId);
    return { ...component, id: nextComponentId };
  });
  // Nó de topologia tem seu próprio espaço de id, remapeado à parte (mesmo motivo de `components`
  // acima -- não pode colidir com um nó já existente no projeto atual).
  const nodeIdMap = new Map<string, string>();
  const nodes = imported.topology.nodes.map((node) => {
    const nextNodeId = nextImportedId("junction");
    nodeIdMap.set(node.id, nextNodeId);
    return { ...node, id: nextNodeId };
  });
  const remapImportedEndpoint = (endpoint: WebviewWireModel["from"]): WebviewWireModel["from"] | undefined => {
    if (endpoint.kind === "node") {
      const nextNodeId = nodeIdMap.get(endpoint.nodeId);
      return nextNodeId ? nodeEndpoint(nextNodeId) : undefined;
    }
    const nextComponentId = idMap.get(endpoint.componentId);
    return nextComponentId ? portEndpoint(nextComponentId, endpoint.pinId) : undefined;
  };
  const wires: WebviewWireModel[] = imported.topology.conductors.flatMap((wire) => {
    const from = remapImportedEndpoint(wire.from);
    const to = remapImportedEndpoint(wire.to);
    if (!from || !to) return []; // fio apontando pra algo que o mapeamento acima não cobriu -- não deveria acontecer, mas não trava a importação por causa de 1 fio órfão
    return [{ ...wire, id: nextImportedId("wire"), from, to }];
  });
  if (components.length === 0) {
    vscode.window.showInformationMessage("O projeto selecionado não tem componentes para importar.");
    return;
  }

  state.schematicState = {
    ...state.schematicState,
    catalog: [...state.schematicState.catalog, ...imported.catalog.filter((entry) => !state.schematicState.catalog.some((existing) => existing.typeId === entry.typeId))],
    subsystems: importedTable.table,
    components: [...state.schematicState.components, ...components],
    topology: {
      ...state.schematicState.topology,
      nodes: [...state.schematicState.topology.nodes, ...nodes],
      conductors: [...state.schematicState.topology.conductors, ...wires],
    },
    selectedComponentIds: components.map((component) => component.id),
    selectedWireIds: wires.map((wire) => wire.id),
  };
  await syncDocumentSubsystems();
  await resolveProjectSubcircuitReferences(path.dirname(selected.fsPath));
  options.syncSchematicPanel();
  await rebuildCoreFromSchematicState();
  vscode.window.showInformationMessage(`${components.length} componente(s) importado(s) de ${path.basename(selected.fsPath)}.`);
  notifyLegacyPlantsEmbedded(legacyPlants.count, state.currentProjectFilePath);
}
