import * as fs from "fs";
import * as path from "path";
import { McuSerialPortEntry, PackageDescriptor, PackageProvenance, PropertySchemaEntry, WebviewComponentCatalogEntry } from "../ui/webview/model";
import { defaultComponentCatalog } from "../ui/webview/catalog";
import { controlGraphCatalog } from "./controlGraphCatalog";
import { loadBlockLibrary } from "./blockLibraryLoader";
import { blockCatalogEntries } from "../ui/webview/blockLibrary/blockCatalog";
import { mathCatalog } from "./mathCatalog";
import { toolsCatalog } from "./toolsCatalog";
import { sanitizeMcuSerialPorts } from "./catalogMetadata";
import { sanitizePackage, simulidePaintHasRelativeImage } from "./packageSanitizers";
import { extensionRoot } from "../extensionRoot";
import { readImageAsset } from "./rasterizedImages";
import { CatalogWorkspaceSection } from "../ui/webview/workspace";

export type RegisteredSourceKind = "abi-device" | "mcu-adapter" | "subcircuit-file";

export interface RegisteredSource {
  id: string;
  kind: RegisteredSourceKind;
  filePath: string;
  libraryPath?: string;
  folderPath?: string[];
  removable?: boolean;
}

export interface UnifiedCatalogItem {
  typeId: string;
  label: string;
  pinCount: number;
  pinIds?: string[];
  defaultProperties?: Record<string, string | number | boolean>;
  icon?: string;
  iconFilePath?: string;
  symbolSvg?: string;
  package?: PackageDescriptor;
  provenance?: PackageProvenance;
  propertySchema?: PropertySchemaEntry[];
  help?: { description?: string; url?: string; file?: string };
  folderPath?: string[];
  workspaceSection?: CatalogWorkspaceSection;
  category?: string;
  subcategory?: string;
  hidden?: boolean;
  disabled?: boolean;
  disabledReason?: string;
  /** Igual ao `m_graphical` do SimulIDE real -- ver `model.ts::WebviewComponentCatalogEntry.
   * graphical` pro papel exato (visibilidade em Modo Placa). Sem isto aqui, o campo `"graphical":
   * true` já presente em `component-catalog.json` nunca chegava na Webview -- bug encontrado ao
   * implementar o overlay de Modo Placa no circuito principal. */
  graphical?: boolean;
  /** Ver `model.ts::WebviewComponentCatalogEntry.boardPackage` -- aparência específica do Modo
   * Placa, opcional, mesmo formato de `package`. */
  boardPackage?: PackageDescriptor;
  serialPorts?: McuSerialPortEntry[];
}

/** Tradução de um item do catálogo pra uma língua — subconjunto dos mesmos campos visíveis
 * (`label`/`folderPath`), mesmo princípio de `.lsdevice` (`lasecsimul.spec` seção 6.3,
 * ADR 0009): campo ausente cai pra `language`-base do arquivo, nunca string vazia. */
export interface UnifiedCatalogItemTranslation {
  label?: string;
  folderPath?: string[];
}

export interface UnifiedCatalogTranslation {
  items?: Record<string, UnifiedCatalogItemTranslation>;
}

interface UnifiedCatalogFile {
  schemaVersion: number;
  deviceLibraries?: string[];
  items: UnifiedCatalogItem[];
  registeredSources?: RegisteredSource[];
  /** Língua (BCP-47) em que `items[].label`/`folderPath` deste arquivo estão escritos —
   * obrigatório por contrato (RNF12 de `lasecsimul.spec`); ausente == "pt-BR" (compatibilidade
   * com catálogo anterior a esta rodada, que já era de fato escrito em português). */
  language?: string;
  /** Por língua adicional, tradução de cada item por `typeId` — ver `lasecsimul.spec` seção 6.3. */
  translations?: Record<string, UnifiedCatalogTranslation>;
}

export interface LoadedUnifiedCatalog {
  catalog: WebviewComponentCatalogEntry[];
  deviceLibraries: string[];
  registeredSources: RegisteredSource[];
  sourcePath: string;
}

const DEFAULT_DEVICE_LIBRARIES = ["../devices/library.json"];
const DEFAULT_CATALOG_FILE: UnifiedCatalogFile = {
  schemaVersion: 1,
  deviceLibraries: [...DEFAULT_DEVICE_LIBRARIES],
  items: defaultComponentCatalog.map((entry) => ({
    typeId: entry.typeId,
    label: entry.label,
    pinCount: entry.pinCount,
    pinIds: entry.pinIds,
    defaultProperties: entry.defaultProperties,
    icon: entry.icon,
    folderPath: entry.folderPath,
    workspaceSection: entry.workspaceSection,
    category: entry.category,
    subcategory: entry.subcategory,
    disabled: entry.disabled,
    disabledReason: entry.disabledReason,
    hidden: entry.hidden,
  })),
  registeredSources: [],
};

function sanitizeFolderPath(input: string[] | undefined): string[] {
  if (!Array.isArray(input)) return [];
  const out: string[] = [];
  for (const segment of input) {
    const normalized = String(segment).trim();
    if (normalized) out.push(normalized);
  }
  return out;
}

/** PC-16 (.spec/archive/legacy-v2/lasecsimul-native-devices.spec): `item` vem de JSON externo
 * (`component-catalog.json`/registro de device) só com o CONTAINER checado (`readUnifiedCatalogFile`
 * garante que `items` é array, nunca que cada `item.pinIds` de fato é `string[]`) -- sem isto, um
 * `pinIds` mal formado (ex: string em vez de array) passava direto pro tipo `WebviewComponentCatalogEntry`
 * e derrubava `extension.ts::pinsForTypeId` com `TypeError` ao criar um componente desse typeId. */
export function sanitizeStringArray(value: unknown): string[] | undefined {
  if (!Array.isArray(value)) return undefined;
  const strings = value.filter((entry): entry is string => typeof entry === "string");
  return strings.length > 0 ? strings : undefined;
}

function resolvePackageArtwork(descriptor: PackageDescriptor | undefined, assetBasePath: string | undefined): PackageDescriptor | undefined {
  if (!descriptor || !assetBasePath ||
      (!descriptor.shapes?.some((shape) => shape.kind === "image" && typeof shape.href === "string" && shape.href.startsWith(".")) &&
       !simulidePaintHasRelativeImage(descriptor.simulidePaint))) {
    return descriptor;
  }
  return sanitizePackage(descriptor, assetBasePath) ?? descriptor;
}

export function entryToWebview(item: UnifiedCatalogItem, assetBasePath?: string): WebviewComponentCatalogEntry {
  const folderPath = sanitizeFolderPath(item.folderPath);
  const category = folderPath[0] ?? item.category ?? "Outros";
  const subcategory = folderPath.length > 1 ? folderPath[1] : item.subcategory;
  // Palette icons alone are not schematic symbols.  These physical HART
  // devices ship SVG artwork, so use the same asset on the canvas instead of
  // silently falling back to the generic empty package rectangle.
  let symbolSvg = item.symbolSvg;
  // The PLC instance is a runtime component rather than a graphical package, but its canvas body
  // still uses the same supplied artwork as its palette icon. Keep the file out of the catalog
  // JSON and embed it only when constructing the webview entry.
  if (!symbolSvg && item.typeId === "plc.instance" && item.iconFilePath && assetBasePath) {
    try {
      const asset = path.resolve(assetBasePath, item.iconFilePath);
      // Foto vetorizada do CLP: vai como PNG (ver rasterizedImages.ts), não como SVG de 10 mil curvas.
      const image = readImageAsset(asset);
      symbolSvg = `<image x="0" y="0" width="100%" height="100%" preserveAspectRatio="xMidYMid meet" href="data:${image.mime};base64,${image.base64}"/>`;
    } catch {
      // Keep the generic fallback if the PLC artwork is absent from this installation.
    }
  }
  if (!symbolSvg && item.typeId.startsWith("protocol.hart.device.smar_") && item.icon) {
    try {
      const asset = path.join(extensionRoot(), "media", "components", "light", `${item.icon}.svg`);
      symbolSvg = fs.readFileSync(asset, "utf8").replace("<svg ", '<svg width="100%" height="100%" preserveAspectRatio="xMidYMid meet" ');
    } catch {
      // Keep the generic fallback if a packaged asset is genuinely absent.
    }
  }
  return {
    typeId: item.typeId,
    label: item.label,
    provenance: item.provenance,
    category,
    subcategory,
    folderPath,
    workspaceSection: item.workspaceSection,
    icon: item.icon,
    iconFilePath: item.iconFilePath && assetBasePath
      ? path.resolve(assetBasePath, item.iconFilePath)
      : item.iconFilePath,
    symbolSvg,
    package: resolvePackageArtwork(item.package, assetBasePath),
    boardPackage: resolvePackageArtwork(item.boardPackage, assetBasePath),
    propertySchema: item.propertySchema,
    help: item.help,
    pinCount: item.pinCount,
    pinIds: sanitizeStringArray(item.pinIds),
    defaultProperties: item.defaultProperties ?? {},
    hidden: item.hidden,
    disabled: item.disabled,
    disabledReason: item.disabledReason,
    graphical: item.graphical,
    serialPorts: sanitizeMcuSerialPorts(item.serialPorts),
  };
}

function normalizeUiLanguage(requestedLanguage: string | undefined): "pt-BR" | "en" | undefined {
  if (!requestedLanguage) return undefined;
  const normalized = requestedLanguage.toLowerCase();
  if (normalized.startsWith("pt")) return "pt-BR";
  if (normalized.startsWith("en")) return "en";
  return undefined;
}

/** Resolução por fallback (`lasecsimul.spec` seção 6.3.3, ADR 0009) — mesmo algoritmo do Core
 * (`resolvePropertySchemaForLanguage` em `CoreApplication.cpp`), implementado aqui em TS porque
 * `component-catalog.json` é lido direto pela Extension, sem o Core no meio. Língua pedida → língua-
 * base do arquivo → item sem tradução pra essa língua cai pra língua-base, nunca string vazia. */
export function resolveLocalizedItems(
  items: UnifiedCatalogItem[],
  requestedLanguage: string | undefined,
  baseLanguage: string,
  translations: Record<string, UnifiedCatalogTranslation> | undefined
): UnifiedCatalogItem[] {
  const normalizedRequested = normalizeUiLanguage(requestedLanguage);
  const normalizedBase = normalizeUiLanguage(baseLanguage) ?? "pt-BR";
  if (!normalizedRequested || normalizedRequested === normalizedBase || !translations) return items;
  const translation = translations[normalizedRequested];
  if (!translation?.items) return items;
  return items.map((item) => {
    const itemTranslation = translation.items?.[item.typeId];
    if (!itemTranslation) return item;
    return {
      ...item,
      label: itemTranslation.label ?? item.label,
      folderPath: itemTranslation.folderPath ?? item.folderPath,
    };
  });
}

function catalogPathCandidates(extensionPath: string): string[] {
  return [
    path.join(extensionPath, "..", "project", "schema", "component-catalog.json"),
    path.join(extensionPath, "bundled", "project", "schema", "component-catalog.json"),
  ];
}

function catalogPath(extensionPath: string): string {
  const candidates = catalogPathCandidates(extensionPath);
  return candidates.find((candidate) => fs.existsSync(candidate)) ?? path.join(extensionPath, "..", "project", "schema", "component-catalog.json");
}

function sanitizeRegisteredSources(input: unknown): RegisteredSource[] {
  if (!Array.isArray(input)) return [];
  const out: RegisteredSource[] = [];
  for (const value of input) {
    if (typeof value !== "object" || value === null) continue;
    const source = value as Partial<RegisteredSource>;
    if (typeof source.id !== "string" || !source.id.trim()) continue;
    if (source.kind !== "abi-device" && source.kind !== "mcu-adapter" && source.kind !== "subcircuit-file") continue;
    if (typeof source.filePath !== "string" || !source.filePath.trim()) continue;
    out.push({
      id: source.id,
      kind: source.kind,
      filePath: source.filePath,
      libraryPath: typeof source.libraryPath === "string" && source.libraryPath.trim() ? source.libraryPath : undefined,
      folderPath: sanitizeFolderPath(source.folderPath),
      removable: source.removable !== false,
    });
  }
  return out;
}

let unifiedCatalogFileCache: { sourcePath: string; mtimeMs: number; file: UnifiedCatalogFile } | undefined;

function readUnifiedCatalogFile(extensionPath: string): { sourcePath: string; file: UnifiedCatalogFile } {
  const sourcePath = catalogPath(extensionPath);
  try {
    const mtimeMs = fs.statSync(sourcePath).mtimeMs;
    if (unifiedCatalogFileCache?.sourcePath === sourcePath && unifiedCatalogFileCache.mtimeMs === mtimeMs) {
      return { sourcePath, file: unifiedCatalogFileCache.file };
    }
    const raw = fs.readFileSync(sourcePath, "utf8").replace(/^\uFEFF/, "");
    const parsed = JSON.parse(raw) as UnifiedCatalogFile;
    if (!Array.isArray(parsed.items)) throw new Error("items precisa ser um array");
    unifiedCatalogFileCache = { sourcePath, mtimeMs, file: parsed };
    return { sourcePath, file: parsed };
  } catch {
    return { sourcePath, file: DEFAULT_CATALOG_FILE };
  }
}

export function loadUnifiedCatalog(extensionPath: string, requestedLanguage?: string): LoadedUnifiedCatalog {
  const { sourcePath, file } = readUnifiedCatalogFile(extensionPath);
  const baseLanguage = typeof file.language === "string" && file.language.trim() ? file.language : "pt-BR";
  const resolvedItems = resolveLocalizedItems(file.items, requestedLanguage, baseLanguage, file.translations);
  const loadedCatalog = resolvedItems.map((item) => entryToWebview(item, path.dirname(sourcePath)));
  // TDPS and the bundled control-block subcircuits use these Core-native
  // SignalEngine primitives internally. They must be in the visual catalog
  // even though they are hidden from the placement palette.
  const known = new Set(loadedCatalog.map((entry) => entry.typeId));
  // Biblioteca de blocos equivalente ao Simulink (`sl.*`, docs/66): gerada da mesma especificação
  // que o Core embute (project/schema/block-library).
  const blockLibrary = blockCatalogEntries(loadBlockLibrary(extensionPath), requestedLanguage ?? baseLanguage);
  const catalog = [...loadedCatalog, ...[...controlGraphCatalog, ...toolsCatalog, ...mathCatalog, ...blockLibrary].filter((entry) => !known.has(entry.typeId))];
  const deviceLibraries = Array.isArray(file.deviceLibraries)
    ? file.deviceLibraries.filter((p): p is string => typeof p === "string" && p.trim().length > 0)
    : DEFAULT_DEVICE_LIBRARIES;
  const registeredSources = sanitizeRegisteredSources(file.registeredSources);

  return { catalog, deviceLibraries, registeredSources, sourcePath };
}

export function saveRegisteredSources(extensionPath: string, registeredSources: RegisteredSource[]): string {
  const { sourcePath, file } = readUnifiedCatalogFile(extensionPath);
  const output: UnifiedCatalogFile = {
    ...file,
    schemaVersion: typeof file.schemaVersion === "number" ? file.schemaVersion : 1,
    deviceLibraries: Array.isArray(file.deviceLibraries) ? file.deviceLibraries : [...DEFAULT_DEVICE_LIBRARIES],
    items: Array.isArray(file.items) ? file.items : DEFAULT_CATALOG_FILE.items,
    registeredSources,
  };

  fs.writeFileSync(sourcePath, `${JSON.stringify(output, null, 2)}\n`, "utf8");
  unifiedCatalogFileCache = undefined;
  return sourcePath;
}
