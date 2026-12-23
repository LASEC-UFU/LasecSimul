import * as fs from "fs/promises";
import * as path from "path";
import { validateCheckedMcuConfig } from "./checkedMcuProject";
import { validateCalculusLab } from "../ui/webview/lab/activity";
import { validateControlDesignProject } from "../ui/webview/controlDesigner/types";
import { validateIdentProject } from "../ident/identification";
import {
  LS_PROJ_SCHEMA_VERSION,
  HmiApplication,
  HmiPage,
  HmiPageElement,
  ProjectComponent,
  ProjectDocument,
  ProjectSubcircuitRef,
  ProjectDeviceRef,
  ProjectFpgaConfig,
  ProjectPlcConfig,
  ProjectTopology,
  ProjectTopologyEndpoint,
  ProjectWire,
  createEmptyProject,
} from "./ProjectTypes";
import { isIpdLineClass } from "../ui/webview/ipdLineStyle";
import { defaultHmiNavigationVisual } from "../ui/webview/model";
import { VISUAL_DOCUMENT_SCHEMA_VERSION, faceplateDocumentId, type VisualDocument } from "../ui/webview/visualDocument";
import { migrateLegacyOpAmpPowerPins } from "../catalog/legacyOpAmpPowerPinsMigration";
import { migrateLegacySignalTunnels } from "../catalog/legacySignalTunnelMigration";
import { migrateLegacyTankBlocks } from "../catalog/legacyTankMigration";
import { validateModelWorkspace } from "./modelWorkspace";
import { LEGACY_LIBRARY_EXPORTS } from "../migration/controlLibrary/legacyLibraryExports";
import { ControlMigrationReport, migrateControlDocument } from "../migration/controlLibrary/migrateDocument";
import { findSubsystemCycle, hoistEmbeddedSubsystems, isSubsystemTypeId, SubsystemDefinition } from "../ui/webview/subsystemModel";

function isObject(value: unknown): value is Record<string, unknown> {
  return typeof value === "object" && value !== null && !Array.isArray(value);
}

function asString(value: unknown): string | undefined {
  return typeof value === "string" ? value : undefined;
}

function asNumber(value: unknown): number | undefined {
  return typeof value === "number" && Number.isFinite(value) ? value : undefined;
}

function asBoolean(value: unknown): boolean | undefined {
  return typeof value === "boolean" ? value : undefined;
}

function asStringArray(value: unknown): string[] | undefined {
  if (!Array.isArray(value)) return undefined;
  const out = value.filter((v): v is string => typeof v === "string");
  return out.length > 0 ? out : undefined;
}

function validateSubcircuitRef(value: unknown): ProjectSubcircuitRef | undefined {
  if (!isObject(value)) return undefined;
  const path = asString(value.path);
  if (!path) return undefined;
  return {
    path,
    lastKnownTypeId: asString(value.lastKnownTypeId),
    lastKnownPinIds: asStringArray(value.lastKnownPinIds),
    ...(isObject(value.embedded) ? { embedded: value.embedded } : {}),
  };
}

function validateDeviceRef(value: unknown): ProjectDeviceRef | undefined {
  if (!isObject(value)) return undefined;
  const path = asString(value.path);
  if (!path) return undefined;
  return {
    path,
    lastKnownTypeId: asString(value.lastKnownTypeId),
    lastKnownPinIds: asStringArray(value.lastKnownPinIds),
    lastKnownMtimeMs: asNumber(value.lastKnownMtimeMs),
  };
}

function validateFpgaConfig(value: unknown): ProjectFpgaConfig | undefined {
  if (!isObject(value)) return undefined;
  const top = asString(value.top);
  const sources = asStringArray(value.sources);
  if (!top || !sources) return undefined; // sem top/sources não é uma config utilizável -- descarta
  const rawPorts = Array.isArray(value.ports) ? value.ports : [];
  const ports = rawPorts
    .filter(isObject)
    .map((p) => ({
      name: asString(p.name) ?? "",
      direction: p.direction === "out" ? ("out" as const) : ("in" as const),
      width: asNumber(p.width) ?? 1,
      downto: p.downto !== false,
      ...(asNumber(p.leftIndex) !== undefined ? { leftIndex: asNumber(p.leftIndex) } : {}),
      ...(asNumber(p.rightIndex) !== undefined ? { rightIndex: asNumber(p.rightIndex) } : {}),
    }))
    .filter((p) => p.name.length > 0);
  return {
    language: "vhdl",
    backend: "ghdl",
    standard: asString(value.standard) ?? "08",
    top,
    sources,
    ports,
  };
}

function validatePlcConfig(value: unknown): ProjectPlcConfig | undefined {
  if (!isObject(value)) return undefined;
  const exportedIo = Array.isArray(value.exportedIo) ? value.exportedIo.filter(isObject).map(io => ({
    ioId: asString(io.ioId) ?? "",
    name: asString(io.name) ?? "",
    direction: io.direction === "output" ? ("output" as const) : ("input" as const),
    iecType: asString(io.iecType) ?? "",
  })).filter(io => io.ioId && io.name && io.iecType) : undefined;
  return {
    iecProjectRef: asString(value.iecProjectRef),
    entryConfiguration: asString(value.entryConfiguration),
    artifactRef: asString(value.artifactRef),
    expectedArtifactHash: asString(value.expectedArtifactHash),
    exportedIoBindingVersion: asNumber(value.exportedIoBindingVersion),
    exportedIo,
  };
}

function validateComponent(component: unknown, index: number): ProjectComponent {
  if (!isObject(component)) throw new Error(`components[${index}] inválido`);
  const id = asString(component.id);
  const typeId = asString(component.typeId);
  if (!id) throw new Error(`components[${index}].id ausente`);
  if (!typeId) throw new Error(`components[${index}].typeId ausente`);
  const visual = isObject(component.visual) ? component.visual : undefined;
  return {
    id,
    typeId,
    properties: isObject(component.properties) ? component.properties : {},
    label: asString(component.label),
    showId: asBoolean(component.showId),
    showValue: asBoolean(component.showValue),
    showDialValue: asBoolean(component.showDialValue),
    valueLabelPropertyKey: asString(component.valueLabelPropertyKey),
    flipH: asBoolean(component.flipH),
    flipV: asBoolean(component.flipV),
    locked: asBoolean(component.locked),
    hiddenByUser: asBoolean(component.hiddenByUser),
    visual: visual
      ? {
          x: asNumber(visual.x),
          y: asNumber(visual.y),
          rotation: visual.rotation === 90 || visual.rotation === 180 || visual.rotation === 270
            ? visual.rotation
            : 0,
        }
      : undefined,
    subcircuitRef: validateSubcircuitRef(component.subcircuitRef),
    deviceRef: validateDeviceRef(component.deviceRef),
    fpga: validateFpgaConfig(component.fpga),
    plc: validatePlcConfig(component.plc),
    checkedMcu: validateCheckedMcuConfig(typeId, component.checkedMcu),
  };
}

export function validateHmiApplication(value: unknown): HmiApplication | undefined {
  if (value === undefined) return undefined;
  if (!isObject(value) || !Array.isArray(value.pages) || value.pages.length === 0) {
    throw new Error("hmiApplication precisa conter ao menos uma página");
  }
  const staleAfterMs = asNumber(value.staleAfterMs);
  if (value.staleAfterMs !== undefined && (staleAfterMs === undefined || staleAfterMs < 0)) {
    throw new Error("hmiApplication.staleAfterMs precisa ser um numero finito nao negativo");
  }
  const pageIds = new Set<string>();
  const elementIds = new Set<string>();
  const navigationIds = new Set<string>();
  const pages: HmiPage[] = value.pages.map((entry, pageIndex) => {
    if (!isObject(entry)) throw new Error(`hmiApplication.pages[${pageIndex}] inválida`);
    const id = asString(entry.id);
    const name = asString(entry.name);
    const width = asNumber(entry.width);
    const height = asNumber(entry.height);
    if (!id || !name || width === undefined || width <= 0 || height === undefined || height <= 0) {
      throw new Error(`hmiApplication.pages[${pageIndex}] precisa de id, name, width e height válidos`);
    }
    if (pageIds.has(id)) throw new Error(`hmiApplication contém página duplicada: ${id}`);
    pageIds.add(id);
    const elements: HmiPageElement[] = Array.isArray(entry.elements)
      ? entry.elements.map((element, elementIndex) => {
          const context = `hmiApplication.pages[${pageIndex}].elements[${elementIndex}]`;
          if (!isObject(element) || !isObject(element.visual)) throw new Error(`${context} inválido`);
          const elementId = asString(element.id);
          const componentId = asString(element.componentId);
          const typeId = asString(element.typeId);
          const x = asNumber(element.visual.x);
          const y = asNumber(element.visual.y);
          const elementWidth = asNumber(element.visual.width);
          const elementHeight = asNumber(element.visual.height);
          const rotation = element.visual.rotation;
          if (!elementId || (!componentId && !typeId) || x === undefined || y === undefined || elementWidth === undefined || elementWidth <= 0 || elementHeight === undefined || elementHeight <= 0) {
            throw new Error(`${context} precisa de id, componentId ou typeId e geometria válida`);
          }
          if (elementIds.has(elementId)) throw new Error(`hmiApplication contém elemento duplicado: ${elementId}`);
          elementIds.add(elementId);
          if (rotation !== undefined && rotation !== 0 && rotation !== 90 && rotation !== 180 && rotation !== 270) {
            throw new Error(`${context}.visual.rotation inválida`);
          }
          // Referências órfãs são preservadas para que excluir um componente no editor não torne
          // impossível reabrir/salvar o projeto HMI; o auditor poderá oferecer a relocalização.
          // Referências podem apontar a qualquer componente real do processo; a página apresenta
          // uma projeção independente dele. Elementos sem referência continuam restritos a graphics.*.
          if (!componentId && !typeId!.startsWith("graphics.")) throw new Error(`${context} só pode conter elementos gráficos`);
          return {
            id: elementId,
            ...(componentId ? { componentId } : {}),
            ...(typeId ? { typeId } : {}),
            ...(asString(element.label) ? { label: asString(element.label) } : {}),
            ...(isObject(element.properties) ? { properties: element.properties } : {}),
            visual: {
              x,
              y,
              width: elementWidth,
              height: elementHeight,
              rotation: rotation === 90 || rotation === 180 || rotation === 270 ? rotation : 0,
            },
          };
        })
      : [];
    const navigationObstacles = elements.map((element) => element.visual);
    const navigation = Array.isArray(entry.navigation)
      ? entry.navigation.map((item, itemIndex) => {
          const context = `hmiApplication.pages[${pageIndex}].navigation[${itemIndex}]`;
          if (!isObject(item)) throw new Error(`${context} inválido`);
          const navId = asString(item.id);
          const label = asString(item.label);
          const targetPageId = asString(item.targetPageId);
          if (!navId || !label || !targetPageId) throw new Error(`${context} precisa de id, label e targetPageId`);
          if (navigationIds.has(navId)) throw new Error(`hmiApplication contém navegação duplicada: ${navId}`);
          navigationIds.add(navId);
          let visual = defaultHmiNavigationVisual(width, height, navigationObstacles);
          if (item.visual !== undefined) {
            if (!isObject(item.visual)) throw new Error(`${context}.visual invalido`);
            const x = asNumber(item.visual.x);
            const y = asNumber(item.visual.y);
            const visualWidth = asNumber(item.visual.width);
            const visualHeight = asNumber(item.visual.height);
            if (x === undefined || y === undefined || visualWidth === undefined || visualWidth <= 0 || visualHeight === undefined || visualHeight <= 0) {
              throw new Error(`${context}.visual precisa de geometria valida`);
            }
            visual = { x, y, width: visualWidth, height: visualHeight };
          }
          navigationObstacles.push(visual);
          return { id: navId, label, targetPageId, visual };
        })
      : undefined;
    return { id, name, width, height, elements, ...(navigation ? { navigation } : {}) };
  });
  const startPageId = asString(value.startPageId);
  if (!startPageId || !pageIds.has(startPageId)) throw new Error("hmiApplication.startPageId referencia página inexistente");
  for (const page of pages) {
    for (const item of page.navigation ?? []) {
      if (!pageIds.has(item.targetPageId)) throw new Error(`navegação ${item.id} referencia página inexistente: ${item.targetPageId}`);
    }
  }
  const auditExceptions = value.auditExceptions === undefined ? undefined : (() => {
    if (!Array.isArray(value.auditExceptions)) throw new Error("hmiApplication.auditExceptions precisa ser uma lista");
    const ids = new Set<string>();
    return value.auditExceptions.map((raw, index) => {
      const context = `hmiApplication.auditExceptions[${index}]`;
      if (!isObject(raw)) throw new Error(`${context} invalida`);
      const id = asString(raw.id), findingKey = asString(raw.findingKey), ruleId = asString(raw.ruleId);
      const pageId = asString(raw.pageId), action = asString(raw.action), reviewer = asString(raw.reviewer);
      const reason = asString(raw.reason), recordedAt = asString(raw.recordedAt);
      const elementId = asString(raw.elementId);
      const expectedFindingKey = ruleId && pageId ? JSON.stringify([ruleId, pageId, elementId ?? ""]) : undefined;
      if (!id || ids.has(id) || !findingKey || findingKey !== expectedFindingKey || !ruleId || !pageId || !reviewer || !reviewer.trim() || !reason || !reason.trim()
          || !recordedAt || !Number.isFinite(Date.parse(recordedAt)) || (action !== "accepted" && action !== "revoked")) {
        throw new Error(`${context} contem campos obrigatorios invalidos ou id duplicado`);
      }
      ids.add(id);
      const expiresAt = raw.expiresAt === undefined ? undefined : asString(raw.expiresAt);
      if (expiresAt !== undefined && !Number.isFinite(Date.parse(expiresAt))) throw new Error(`${context}.expiresAt invalido`);
      if (action === "revoked" && expiresAt !== undefined) throw new Error(`${context}: revogacao nao aceita expiresAt`);
      return { id: id!, findingKey: findingKey!, ruleId: ruleId!, pageId: pageId!, ...(elementId ? { elementId } : {}), ...(asString(raw.componentId) ? { componentId: asString(raw.componentId)! } : {}), action: action as "accepted" | "revoked", reviewer: reviewer!.trim(), reason: reason!.trim(), recordedAt: recordedAt!, ...(expiresAt ? { expiresAt } : {}) };
    });
  })();
  const auditRuleProfile = value.auditRuleProfile === undefined ? undefined : (() => {
    const raw = value.auditRuleProfile;
    if (!isObject(raw) || raw.schemaVersion !== 1 || !Array.isArray(raw.disabledRuleIds)) throw new Error("hmiApplication.auditRuleProfile invalido");
    const name = asString(raw.name), version = asNumber(raw.version);
    if (!name?.trim() || version === undefined || !Number.isInteger(version) || version < 1
        || raw.disabledRuleIds.some((id) => typeof id !== "string" || !id.trim())
        || new Set(raw.disabledRuleIds).size !== raw.disabledRuleIds.length) {
      throw new Error("hmiApplication.auditRuleProfile precisa de nome, versao positiva e IDs unicos");
    }
    return { schemaVersion: 1 as const, name: name.trim(), version, disabledRuleIds: raw.disabledRuleIds as string[] };
  })();
  return { startPageId, pages, ...(staleAfterMs && staleAfterMs > 0 ? { staleAfterMs } : {}), ...(auditExceptions ? { auditExceptions } : {}), ...(auditRuleProfile ? { auditRuleProfile } : {}) };
}

/** Tabela de definições internas: cada item é um manifesto com `typeId` interno único e `name`.
 * Itens inválidos são recusados com a posição -- nunca descartados em silêncio. */
function validateSubsystems(value: unknown): SubsystemDefinition[] {
  if (value === undefined) return [];
  if (!Array.isArray(value)) throw new Error("subsystems precisa ser uma lista de definições");
  const seen = new Set<string>();
  return value.map((entry, index) => {
    if (!isObject(entry) || !isSubsystemTypeId(asString(entry.typeId)) || !asString(entry.name)) {
      throw new Error(`subsystems[${index}] precisa de typeId "subsystem.*" e name`);
    }
    const typeId = entry.typeId as string;
    if (seen.has(typeId)) throw new Error(`subsystems contém definição duplicada: ${typeId}`);
    seen.add(typeId);
    // Faceplate da definição (docs/62 §8): documento visual com id derivado do typeId.
    const faceplate = entry.faceplate === undefined ? undefined
      : validateVisualDocument(entry.faceplate, `subsystems[${index}].faceplate`, "faceplate", faceplateDocumentId(typeId));
    return {
      ...entry, typeId, name: entry.name as string, components: Array.isArray(entry.components) ? entry.components : [],
      ...(faceplate ? { faceplate } : {}),
    } as SubsystemDefinition;
  });
}

function validateWire(wire: unknown, index: number): ProjectWire {
  if (!isObject(wire)) throw new Error(`wires[${index}] inválido`);
  const id = asString(wire.id);
  const from = isObject(wire.from) ? wire.from : undefined;
  const to = isObject(wire.to) ? wire.to : undefined;
  if (!id) throw new Error(`wires[${index}].id ausente`);
  if (!from || !to) throw new Error(`wires[${index}] precisa de from/to`);
  const fromComponentId = asString(from.componentId);
  const fromPinId = asString(from.pinId);
  const toComponentId = asString(to.componentId);
  const toPinId = asString(to.pinId);
  if (!fromComponentId || !fromPinId || !toComponentId || !toPinId) {
    throw new Error(`wires[${index}] precisa de componentId/pinId em from/to`);
  }
  return {
    id,
    from: { componentId: fromComponentId, pinId: fromPinId },
    to: { componentId: toComponentId, pinId: toPinId },
  };
}

function asIntegrationMethod(value: unknown): "automatic" | "backwardEuler" | "trapezoidal" | "gear2" | undefined {
  return value === "automatic" || value === "backwardEuler" || value === "trapezoidal" || value === "gear2"
    ? value
    : undefined;
}

function validateTopologyEndpoint(value: unknown, context: string): ProjectTopologyEndpoint {
  if (!isObject(value)) throw new Error(`${context} inválido`);
  if (value.kind === "node") {
    const nodeId = asString(value.nodeId);
    if (!nodeId) throw new Error(`${context}.nodeId ausente`);
    return { kind: "node", nodeId };
  }
  if (value.kind === "port") {
    const componentId = asString(value.componentId);
    const pinId = asString(value.pinId);
    if (!componentId || !pinId) throw new Error(`${context} precisa de componentId/pinId`);
    return { kind: "port", componentId, pinId };
  }
  throw new Error(`${context}.kind inválido`);
}

function validateTopology(value: unknown, componentIds: ReadonlySet<string>): ProjectTopology {
  if (!isObject(value)) throw new Error("topology ausente/inválida");
  const nodes = Array.isArray(value.nodes) ? value.nodes.map((entry, index) => {
    if (!isObject(entry) || !isObject(entry.position)) throw new Error(`topology.nodes[${index}] inválido`);
    const id = asString(entry.id); const x = asNumber(entry.position.x); const y = asNumber(entry.position.y);
    if (!id || x === undefined || y === undefined) throw new Error(`topology.nodes[${index}] incompleto`);
    return { id, position: { x, y } };
  }) : [];
  const nodeIds = new Set(nodes.map((node) => node.id));
  if (nodeIds.size !== nodes.length) throw new Error("topology contém nós duplicados");
  const conductors = Array.isArray(value.conductors) ? value.conductors.map((entry, index) => {
    if (!isObject(entry)) throw new Error(`topology.conductors[${index}] inválido`);
    const id = asString(entry.id); if (!id) throw new Error(`topology.conductors[${index}].id ausente`);
    const from = validateTopologyEndpoint(entry.from, `topology.conductors[${index}].from`);
    const to = validateTopologyEndpoint(entry.to, `topology.conductors[${index}].to`);
    const vertices = Array.isArray(entry.vertices) ? entry.vertices.map((point, pointIndex) => {
      if (!isObject(point)) throw new Error(`topology.conductors[${index}].vertices[${pointIndex}] inválido`);
      const x = asNumber(point.x); const y = asNumber(point.y);
      if (x === undefined || y === undefined) throw new Error(`topology.conductors[${index}].vertices[${pointIndex}] inválido`);
      return { x, y };
    }) : [];
    for (const endpoint of [from, to]) {
      if (endpoint.kind === "node" && !nodeIds.has(endpoint.nodeId)) throw new Error(`conductor ${id} referencia nó inexistente`);
      if (endpoint.kind === "port" && !componentIds.has(endpoint.componentId)) throw new Error(`conductor ${id} referencia componente inexistente`);
    }
    return {
      id,
      from,
      to,
      vertices,
      hidden: entry.hidden === true,
      ...(isIpdLineClass(entry.lineClass) ? { lineClass: entry.lineClass } : {}),
    };
  }) : [];
  if (new Set(conductors.map((c) => c.id)).size !== conductors.length) throw new Error("topology contém condutores duplicados");
  return { revision: asNumber(value.revision) ?? 0, nodes, conductors };
}

/** Telas HMI (docs/62 §4): cabeçalho próprio + o MESMO validador de páginas/elementos da HMI. */
/** Um documento visual (tela ou Faceplate): cabeçalho, páginas pelas regras da HMI e apresentação. */
function validateVisualDocument(entry: unknown, label: string, kind: VisualDocument["kind"], forcedId?: string): VisualDocument {
  if (!isObject(entry)) throw new Error(`${label} inválido`);
  const id = forcedId ?? asString(entry.id);
  const title = asString(entry.title);
  if (!id || !title) throw new Error(`${label} precisa de id e title`);
  if (entry.kind !== undefined && entry.kind !== kind) throw new Error(`${label}.kind desconhecido: ${String(entry.kind)}`);
  if (entry.schemaVersion !== undefined && entry.schemaVersion !== VISUAL_DOCUMENT_SCHEMA_VERSION) {
    throw new Error(`${label} usa schemaVersion ${String(entry.schemaVersion)}; esperado ${VISUAL_DOCUMENT_SCHEMA_VERSION}`);
  }
  let application: HmiApplication;
  try {
    application = validateHmiApplication(entry)!;
  } catch (err) {
    throw new Error(`${label} (${title}): ${err instanceof Error ? err.message.replace(/^hmiApplication/, kind === "faceplate" ? "faceplate" : "tela") : String(err)}`);
  }
  const presentation = isObject(entry.presentation) ? entry.presentation : {};
  const fallbackContext = kind === "faceplate" ? "hmi" : "lab";
  const fullscreenContext = presentation.fullscreenContext === "hmi" || presentation.fullscreenContext === "keep" || presentation.fullscreenContext === "lab"
    ? presentation.fullscreenContext : fallbackContext;
  const defaultContext = presentation.defaultContext === "lab" || presentation.defaultContext === "hmi" ? presentation.defaultContext : undefined;
  const startInOperation = presentation.startInOperation === true ? true : undefined;
  return {
    ...application, schemaVersion: VISUAL_DOCUMENT_SCHEMA_VERSION, id, kind, title,
    presentation: { fullscreenContext, ...(defaultContext ? { defaultContext } : {}), ...(startInOperation ? { startInOperation } : {}) },
  };
}

export function validateVisualDocuments(value: unknown): VisualDocument[] | undefined {
  if (value === undefined) return undefined;
  if (!Array.isArray(value)) throw new Error("visualDocuments precisa ser uma lista de telas");
  const ids = new Set<string>();
  return value.map((entry, index) => {
    const doc = validateVisualDocument(entry, `visualDocuments[${index}]`, "screen");
    if (ids.has(doc.id)) throw new Error(`visualDocuments contém tela duplicada: ${doc.id}`);
    ids.add(doc.id);
    return doc;
  });
}

/** Projeção `wires` (formato antigo, só em memória) dos condutores da topologia. */
function wiresFromTopology(topology: ProjectTopology): ProjectWire[] {
  return topology.conductors.map((conductor) => ({
    id: conductor.id,
    from: conductor.from.kind === "port" ? conductor.from : { componentId: conductor.from.nodeId, pinId: "pin-1" },
    to: conductor.to.kind === "port" ? conductor.to : { componentId: conductor.to.nodeId, pinId: "pin-1" },
  }));
}

export class ProjectSerializer {
  async load(filePath: string): Promise<ProjectDocument> {
    return (await this.loadWithMigration(filePath)).project;
  }

  /**
   * Carrega e aplica a migração automática dos blocos legados `control.*` para a biblioteca
   * equivalente ao Simulink (docs/69), DEPOIS das migrações anteriores (o `control.tank` vira
   * `control.accumulator` antes). `controlMigration` só vem quando o documento mudou: quem abre
   * decide backup e regravação (`migration/controlLibrary/migrationFiles.ts`).
   */
  async loadWithMigration(filePath: string): Promise<{ project: ProjectDocument; controlMigration?: ControlMigrationReport }> {
    const project = await this.loadUnmigrated(filePath);
    const { document, report } = migrateControlDocument(project as unknown as Record<string, unknown>, { librarySnapshot: LEGACY_LIBRARY_EXPORTS });
    if (!report.changed) return { project };
    const migrated = document as unknown as ProjectDocument;
    migrated.wires = wiresFromTopology(migrated.topology);
    return { project: migrated, controlMigration: report };
  }

  private async loadUnmigrated(filePath: string): Promise<ProjectDocument> {
    const raw = await fs.readFile(filePath, "utf8");
    // Editores no Windows (ex.: PowerShell `Set-Content -Encoding UTF8`) gravam BOM; `JSON.parse`
    // recusa o U+FEFF inicial e o projeto não abria. O conteúdo em si não muda.
    const parsed = JSON.parse(raw.charCodeAt(0) === 0xfeff ? raw.slice(1) : raw) as unknown;
    if (!isObject(parsed)) throw new Error("Projeto inválido");
    if (parsed.schemaVersion !== LS_PROJ_SCHEMA_VERSION) {
      throw new Error(`schemaVersion incompatível: esperado ${LS_PROJ_SCHEMA_VERSION}, recebido ${String(parsed.schemaVersion)}`);
    }
    const validated = Array.isArray(parsed.components) ? parsed.components.map(validateComponent) : [];
    // Cópias incorporadas por instância (formato anterior) viram definições internas da tabela.
    const hoisted = hoistEmbeddedSubsystems(validated, validateSubsystems(parsed.subsystems));
    // Bloco `control.tank` (removido do Core) gravado no projeto ou dentro das definições internas.
    const components = migrateLegacyTankBlocks(hoisted.components).components;
    const subsystems: SubsystemDefinition[] = hoisted.table.map((definition) => ({
      ...definition,
      components: migrateLegacyTankBlocks((definition.components ?? []) as unknown as ProjectComponent[]).components,
    }));
    const cycle = findSubsystemCycle(subsystems);
    if (cycle) throw new Error(`Subsistemas com referência recursiva entre definições: ${cycle.join(" → ")}`);
    const componentIds = new Set(components.map((c) => c.id));
    const topology = validateTopology(parsed.topology, componentIds);
    const migrated = migrateLegacySignalTunnels(components, topology);
    const wires = wiresFromTopology(migrated.topology);
    return {
      schemaVersion: LS_PROJ_SCHEMA_VERSION,
      components: migrateLegacyOpAmpPowerPins(migrated.components, migrated.topology),
      wires,
      topology: migrated.topology,
      visual: isObject(parsed.visual)
        ? {
            wires: Array.isArray(parsed.visual.wires)
              ? (parsed.visual.wires as ProjectDocument["visual"]["wires"])
              : [],
            viewport: isObject(parsed.visual.viewport)
              ? {
                  x: asNumber(parsed.visual.viewport.x) ?? 0,
                  y: asNumber(parsed.visual.viewport.y) ?? 0,
                  zoom: asNumber(parsed.visual.viewport.zoom) ?? 1,
                }
              : { x: 0, y: 0, zoom: 1 },
            ...(parsed.visual.wireRoutes === "explicit" ? { wireRoutes: "explicit" as const } : {}),
          }
        : createEmptyProject().visual,
      simulationSettings: isObject(parsed.simulationSettings)
        ? {
            frequencyHz: asNumber(parsed.simulationSettings.frequencyHz),
            timeScale: asNumber(parsed.simulationSettings.timeScale),
            paused: typeof parsed.simulationSettings.paused === "boolean" ? parsed.simulationSettings.paused : undefined,
            integrationMethod: asIntegrationMethod(parsed.simulationSettings.integrationMethod),
            initialStepSeconds: asNumber(parsed.simulationSettings.initialStepSeconds),
            minimumStepSeconds: asNumber(parsed.simulationSettings.minimumStepSeconds),
            maximumStepSeconds: asNumber(parsed.simulationSettings.maximumStepSeconds),
            relativeTolerance: asNumber(parsed.simulationSettings.relativeTolerance),
            absoluteTolerance: asNumber(parsed.simulationSettings.absoluteTolerance),
            maximumNewtonIterations: asNumber(parsed.simulationSettings.maximumNewtonIterations),
            threadCount: asNumber(parsed.simulationSettings.threadCount),
            adaptiveTimeStep: asBoolean(parsed.simulationSettings.adaptiveTimeStep),
          }
        : {},
      hmiApplication: validateHmiApplication(parsed.hmiApplication),
      visualDocuments: validateVisualDocuments(parsed.visualDocuments),
      calculusLab: validateCalculusLab(parsed.calculusLab),
      controlDesignProject: validateControlDesignProject(parsed.controlDesignProject),
      identProject: validateIdentProject(parsed.identProject),
      modelWorkspace: validateModelWorkspace(parsed.modelWorkspace),
      ...(subsystems.length > 0 ? { subsystems } : {}),
      mcuFirmware: Array.isArray(parsed.mcuFirmware)
        ? parsed.mcuFirmware.filter(isObject).map((entry) => ({
            chipId: asString(entry.chipId) ?? "",
            firmwarePath: asString(entry.firmwarePath) ?? "",
            arguments: Array.isArray(entry.arguments) ? entry.arguments.filter((v): v is string => typeof v === "string") : undefined,
          })).filter((entry) => entry.chipId && entry.firmwarePath)
        : undefined,
    };
  }

  async save(filePath: string, project: ProjectDocument): Promise<void> {
    const normalized = {
      schemaVersion: LS_PROJ_SCHEMA_VERSION,
      components: project.components.map(component => ({ ...component,
        checkedMcu: validateCheckedMcuConfig(component.typeId, component.checkedMcu),
      })),
      topology: project.topology,
      visual: { viewport: project.visual.viewport, wireRoutes: "explicit" as const },
      simulationSettings: project.simulationSettings,
      visualDocuments: project.visualDocuments && project.visualDocuments.length > 0 ? validateVisualDocuments(project.visualDocuments) : undefined,
      hmiApplication: project.hmiApplication,
      calculusLab: validateCalculusLab(project.calculusLab),
      controlDesignProject: validateControlDesignProject(project.controlDesignProject),
      identProject: validateIdentProject(project.identProject),
      modelWorkspace: validateModelWorkspace(project.modelWorkspace),
      subsystems: project.subsystems && project.subsystems.length > 0 ? project.subsystems : undefined,
      mcuFirmware: project.mcuFirmware,
    };
    await fs.mkdir(path.dirname(filePath), { recursive: true });
    const temporary = `${filePath}.tmp-${process.pid}-${Date.now()}-${Math.random().toString(16).slice(2)}`;
    try {
      await fs.writeFile(temporary, `${JSON.stringify(normalized, null, 2)}\n`, { encoding: "utf8", flag: "wx" });
      await fs.rename(temporary, filePath);
    } finally {
      await fs.rm(temporary, { force: true }).catch(() => undefined);
    }
  }
}
