import * as fs from "fs";
import * as path from "path";
import * as crypto from "crypto";
import { gzipSync, gunzipSync } from "zlib";
import type { RegisteredSource } from "./UnifiedCatalog";
import type { WebviewComponentCatalogEntry } from "../ui/webview/model";
import { WORKSPACE_SECTION_ORDER, WorkspaceSection, workspaceSectionForCatalogEntry } from "../ui/webview/workspace";
import { manifestDependencyPaths } from "./externalComponents";

export const DEFAULT_HIDDEN_COMPONENTS = new Set(["espressif.esp32", "espressif.esp32s3", "subcircuits.esp32_wroom32"]);
export interface ComponentChoice { visible?: boolean; installed?: boolean; section?: WorkspaceSection; folderPath?: string[] }
export interface ComponentPreferences { sections: WorkspaceSection[]; components: Record<string, ComponentChoice> }
export interface ComponentPackage {
  source: RegisteredSource;
  entry: WebviewComponentCatalogEntry;
  files: string[];
  dependencies: string[];
  manifestMtimeMs?: number;
}
interface ManagerData { version: 1; preferences: ComponentPreferences; packages: Record<string, ComponentPackage>; pendingRemoval?: string[]; extensionPath?: string }
interface ArchivedFile { path: string; blob?: string; data?: string }

export function normalizeComponentPreferences(value: unknown): ComponentPreferences {
  const raw = value && typeof value === "object" ? value as Partial<ComponentPreferences> : {};
  const sections = Array.isArray(raw.sections) ? WORKSPACE_SECTION_ORDER.filter((s) => raw.sections!.includes(s)) : [...WORKSPACE_SECTION_ORDER];
  const components: Record<string, ComponentChoice> = Object.create(null);
  if (raw.components && typeof raw.components === "object") for (const [id, choice] of Object.entries(raw.components)) {
    if (!choice || typeof choice !== "object") continue;
    const folderPath = Array.isArray(choice.folderPath) ? choice.folderPath.filter((s): s is string => typeof s === "string").map((s) => s.trim()).filter(Boolean) : undefined;
    if (folderPath?.some((s) => s === "." || s === ".." || /[\\/\x00-\x1f]/.test(s))) throw new Error("Nome de pasta inválido.");
    components[id] = {
      ...(typeof choice.visible === "boolean" ? { visible: choice.visible } : {}),
      ...(typeof choice.installed === "boolean" ? { installed: choice.installed } : {}),
      ...(WORKSPACE_SECTION_ORDER.includes(choice.section as WorkspaceSection) ? { section: choice.section } : {}),
      ...(folderPath?.length ? { folderPath } : {}),
    };
  }
  return { sections, components };
}

export function applyComponentPreferences(entries: WebviewComponentCatalogEntry[], preferences: ComponentPreferences): WebviewComponentCatalogEntry[] {
  return entries.map((entry) => {
    const choice = preferences.components[entry.typeId];
    const section = choice?.section ?? workspaceSectionForCatalogEntry(entry);
    const folderPath = choice?.folderPath ?? entry.folderPath;
    // Only palette visibility changes: hiding a type must never erase an existing circuit.
    const visible = choice?.visible ?? !(entry.paletteHidden || DEFAULT_HIDDEN_COMPONENTS.has(entry.typeId));
    return { ...entry, workspaceSection: section, folderPath,
      ...(folderPath?.length ? { category: folderPath[0]!, subcategory: folderPath[1] } : {}),
      paletteHidden: !visible || !preferences.sections.includes(section) || choice?.installed === false,
    };
  });
}

function inside(root: string, file: string): boolean {
  const relative = path.relative(path.resolve(root), path.resolve(file));
  return Boolean(relative) && relative !== ".." && !relative.startsWith(`..${path.sep}`) && !path.isAbsolute(relative);
}
function digest(value: string): string { return crypto.createHash("sha256").update(value).digest("hex"); }

/** Optional files can be restored offline from a compressed local package cache. */
export class ComponentManager {
  private data: ManagerData;
  private readonly indexPath: string;
  constructor(readonly extensionPath: string, readonly storagePath: string) {
    this.indexPath = path.join(storagePath, "component-manager", "index.json");
    let upgraded = false;
    if (fs.existsSync(this.indexPath)) {
      const saved = JSON.parse(fs.readFileSync(this.indexPath, "utf8")) as ManagerData;
      if (saved.version !== 1 || !saved.packages) throw new Error("Formato do gerenciador de componentes inválido.");
      this.data = { ...saved, preferences: normalizeComponentPreferences(saved.preferences) };
      // Extension upgrades change the versioned installation folder. Package archives still
      // refer to the previous version, so rebase only paths inside that installation.
      if (saved.extensionPath && saved.extensionPath !== extensionPath) {
        upgraded = true;
        const rebase = (file: string) => inside(saved.extensionPath!, file) ? path.join(extensionPath, path.relative(saved.extensionPath!, file)) : file;
        for (const pkg of Object.values(this.data.packages)) {
          pkg.source.filePath = rebase(pkg.source.filePath);
          pkg.files = pkg.files.map(rebase);
          if (pkg.source.libraryPath) pkg.source.libraryPath = rebase(pkg.source.libraryPath);
          // Sources supplied by libraries derive their ID from the absolute manifest path.
          pkg.source.id = pkg.source.id.replace(saved.extensionPath, extensionPath);
          pkg.entry.registeredSourceId = pkg.source.id;
        }
        this.data.pendingRemoval = this.data.pendingRemoval?.map(rebase);
        for (const id of Object.keys(this.data.packages)) {
          const archive = this.archivePath(id);
          if (!fs.existsSync(archive)) continue;
          const files = JSON.parse(gunzipSync(fs.readFileSync(archive)).toString("utf8")) as ArchivedFile[];
          fs.writeFileSync(archive, gzipSync(JSON.stringify(files.map((f) => ({ ...f, path: rebase(f.path) })))));
        }
      }
    } else this.data = { version: 1, preferences: normalizeComponentPreferences(undefined), packages: {} };
    this.data.extensionPath = extensionPath;
    if (this.data.pendingRemoval?.length) {
      const keep = new Set(Object.entries(this.data.packages).filter(([id]) => this.preferences.components[id]?.installed !== false).flatMap(([, p]) => p.files));
      this.data.pendingRemoval = this.data.pendingRemoval.filter((file) => {
        if (keep.has(file) || !this.managedFile(file) || !fs.existsSync(file)) return false;
        try { fs.unlinkSync(file); return false; } catch { return true; }
      });
      this.save();
    }
    if (upgraded) this.apply(this.preferences);
  }
  get preferences(): ComponentPreferences { return this.data.preferences; }
  get packages(): Readonly<Record<string, ComponentPackage>> { return this.data.packages; }
  private save(): void {
    fs.mkdirSync(path.dirname(this.indexPath), { recursive: true });
    fs.writeFileSync(`${this.indexPath}.tmp`, JSON.stringify(this.data), "utf8");
    fs.renameSync(`${this.indexPath}.tmp`, this.indexPath);
  }
  private managedFile(file: string): boolean {
    return inside(path.join(this.extensionPath, "bundled"), file) || inside(path.join(this.storagePath, "Externos"), file);
  }
  inventory(sources: RegisteredSource[], entries: WebviewComponentCatalogEntry[]): void {
    const bySource = new Map(entries.filter((e) => e.registeredSourceId).map((e) => [e.registeredSourceId!, e]));
    let changed = false;
    for (const source of sources) {
      const entry = bySource.get(source.id);
      const file = path.resolve(this.extensionPath, source.filePath);
      if (!entry || !fs.existsSync(file) || entry.typeId.startsWith("registered.error.")) continue;
      const manifestMtimeMs = fs.statSync(file).mtimeMs;
      const previous = this.data.packages[entry.typeId];
      if (previous?.source.filePath === file && previous.manifestMtimeMs === manifestMtimeMs && previous.entry.label === entry.label) continue;
      let json: Record<string, unknown>;
      try { json = JSON.parse(fs.readFileSync(file, "utf8").replace(/^\uFEFF/, "")) as Record<string, unknown>; } catch { continue; }
      const dependencies = new Set<string>();
      for (const component of Array.isArray(json.components) ? json.components : []) {
        if (component && typeof component.typeId === "string") dependencies.add(component.typeId);
      }
      for (const dep of Array.isArray(json.dependencies) ? json.dependencies : []) {
        if (typeof dep === "string") dependencies.add(dep);
        else if (dep && typeof dep.typeId === "string") dependencies.add(dep.typeId);
      }
      const assets = manifestDependencyPaths(file, json).filter((f) => fs.existsSync(f) && fs.statSync(f).isFile());
      // Keep lightweight discovery metadata even when the optional manifest is uninstalled.
      const { package: _package, logicSymbolPackage: _logic, boardPackage: _board, iconSvgInline: _icon, symbolSvg: _svg, ...metadata } = entry;
      this.data.packages[entry.typeId] = { source: { ...source, filePath: file }, entry: metadata,
        files: [...new Set([file, ...assets])], dependencies: [...dependencies], manifestMtimeMs };
      changed = true;
    }
    if (changed) this.save();
  }
  archivedSource(source: RegisteredSource): ComponentPackage | undefined {
    return Object.values(this.data.packages).find((p) => p.source.id === source.id && this.preferences.components[p.entry.typeId]?.installed === false);
  }
  canUninstall(typeId: string): boolean {
    const pkg = this.data.packages[typeId];
    return Boolean(pkg && this.managedFile(pkg.source.filePath));
  }
  private archivePath(typeId: string): string { return path.join(path.dirname(this.indexPath), "cache", `${digest(typeId)}.json.gz`); }
  private blobPath(hash: string): string {
    if (!/^[a-f0-9]{64}$/.test(hash)) throw new Error("Arquivo de cache inválido.");
    return path.join(path.dirname(this.indexPath), "cache", "blobs", `${hash}.gz`);
  }
  private restore(typeId: string): void {
    const archive = this.archivePath(typeId);
    if (!fs.existsSync(archive)) throw new Error(`Pacote de reinstalação ausente: ${typeId}`);
    const files = JSON.parse(gunzipSync(fs.readFileSync(archive)).toString("utf8")) as ArchivedFile[];
    for (const file of files) {
      if (!this.managedFile(file.path)) throw new Error("Caminho de pacote fora da instalação.");
      // A shared file may already have been restored by another package.
      if (fs.existsSync(file.path)) continue;
      const bytes = file.blob ? gunzipSync(fs.readFileSync(this.blobPath(file.blob))) : Buffer.from(file.data ?? "", "base64");
      if (file.blob && crypto.createHash("sha256").update(bytes).digest("hex") !== file.blob) throw new Error("Pacote de reinstalação corrompido.");
      fs.mkdirSync(path.dirname(file.path), { recursive: true });
      fs.writeFileSync(file.path, bytes);
    }
  }
  apply(value: unknown, inUse: ReadonlySet<string> = new Set()): { retainedDependencies: string[]; pendingFiles: number } {
    const next = normalizeComponentPreferences(value);
    const retainedDependencies: string[] = [];
    // Core-native types have no separate package, so they can only be hidden.
    for (const [id, choice] of Object.entries(next.components)) if (!this.canUninstall(id)) delete choice.installed;
    // Keep transitive dependencies of installed packages and components in the open circuit.
    const required = [...inUse, ...Object.keys(this.data.packages).filter((id) => next.components[id]?.installed !== false)];
    const visited = new Set<string>();
    while (required.length) {
      const id = required.pop()!;
      if (visited.has(id)) continue;
      visited.add(id);
      if (next.components[id]?.installed === false) {
        next.components[id] = { ...next.components[id], installed: true };
        retainedDependencies.push(id);
      }
      required.push(...(this.data.packages[id]?.dependencies ?? []));
    }
    const uninstall = Object.keys(this.data.packages).filter((id) => next.components[id]?.installed === false &&
      (this.preferences.components[id]?.installed !== false ||
        (fs.existsSync(this.data.packages[id]!.source.filePath) && !this.data.pendingRemoval?.includes(this.data.packages[id]!.source.filePath))));
    const install = Object.keys(this.data.packages).filter((id) => next.components[id]?.installed !== false && this.preferences.components[id]?.installed === false);
    const removed: string[] = [];
    const previous = this.data.preferences;
    const pending = new Set(this.data.pendingRemoval ?? []);
    try {
      for (const id of install) this.restore(id);
      // Archive every file before removing any; shared binaries are retained while still needed.
      for (const id of uninstall) {
        const files = this.data.packages[id]!.files.filter((f) => this.managedFile(f) && fs.existsSync(f));
        const archive = this.archivePath(id);
        fs.mkdirSync(path.dirname(archive), { recursive: true });
        const previousFiles = fs.existsSync(archive) ? JSON.parse(gunzipSync(fs.readFileSync(archive)).toString("utf8")) as ArchivedFile[] : [];
        const archived = new Map(previousFiles.map((file) => [file.path, file]));
        for (const file of files) {
          const bytes = fs.readFileSync(file);
          const blob = crypto.createHash("sha256").update(bytes).digest("hex");
          const destination = this.blobPath(blob);
          if (!fs.existsSync(destination)) {
            fs.mkdirSync(path.dirname(destination), { recursive: true });
            fs.writeFileSync(destination, gzipSync(bytes));
          }
          archived.set(file, { path: file, blob });
        }
        fs.writeFileSync(archive, gzipSync(JSON.stringify([...archived.values()])));
      }
      const keep = new Set(Object.entries(this.data.packages).filter(([id]) => next.components[id]?.installed !== false).flatMap(([, p]) => p.files));
      for (const id of uninstall) for (const file of this.data.packages[id]!.files) {
        if (!keep.has(file) && this.managedFile(file) && fs.existsSync(file)) {
          try { fs.unlinkSync(file); removed.push(id); }
          catch (err) {
            if (["EPERM", "EBUSY", "EACCES"].includes((err as NodeJS.ErrnoException).code ?? "")) pending.add(file);
            else throw err;
          }
        }
      }
      this.data.pendingRemoval = [...pending].filter((f) => !keep.has(f) && fs.existsSync(f));
      this.data.preferences = next;
      this.save();
    } catch (err) {
      this.data.preferences = previous;
      for (const id of new Set(removed)) this.restore(id);
      throw new Error(`Não foi possível alterar a instalação. Feche a simulação e tente novamente. ${err instanceof Error ? err.message : String(err)}`);
    }
    return { retainedDependencies, pendingFiles: this.data.pendingRemoval?.length ?? 0 };
  }
  filteredLibrary(libraryPath: string): string | undefined {
    if (!Object.values(this.preferences.components).some((c) => c.installed === false)) return libraryPath;
    const json = JSON.parse(fs.readFileSync(libraryPath, "utf8")) as Record<string, unknown>;
    const removed = new Set(Object.values(this.data.packages).filter((p) => this.preferences.components[p.entry.typeId]?.installed === false).map((p) => path.resolve(p.source.filePath)));
    let count = 0;
    for (const key of ["devices", "mcus", "subcircuits"]) if (Array.isArray(json[key])) {
      json[key] = (json[key] as Array<Record<string, unknown>>).filter((entry) => typeof entry.manifest === "string" && !removed.has(path.resolve(path.dirname(libraryPath), entry.manifest)))
        .map((entry) => ({ ...entry, manifest: path.resolve(path.dirname(libraryPath), entry.manifest as string) }));
      count += (json[key] as unknown[]).length;
    }
    if (!count) return undefined;
    const output = path.join(path.dirname(this.indexPath), "libraries", digest(libraryPath), "library.json");
    fs.mkdirSync(path.dirname(output), { recursive: true });
    fs.writeFileSync(output, JSON.stringify(json));
    return output;
  }
}

let activeManager: ComponentManager | undefined;
export function initializeComponentManager(extensionPath: string, storagePath: string): ComponentManager {
  activeManager = new ComponentManager(extensionPath, storagePath);
  return activeManager;
}
export function componentManager(): ComponentManager | undefined { return activeManager; }
export function componentPreferences(): ComponentPreferences { return activeManager?.preferences ?? normalizeComponentPreferences(undefined); }
