import * as fs from "fs";
import * as path from "path";
import { prebuiltPaletteIconPath } from "../../catalog/rasterizedImages";
import type { WebviewComponentCatalogEntry } from "../webview/model";

/**
 * O que a paleta precisa de um item do catálogo: nome, pasta, ícone e estado. O item completo leva o
 * desenho do símbolo (fotos em base64), esquemas de propriedades e ajuda -- 11,6 MB que a paleta
 * recebia três vezes na abertura só para mostrar uma lista (6 s num notebook de 2 núcleos, docs/71).
 */
const PALETTE_FIELDS = [
  "typeId", "label", "category", "subcategory", "folderPath", "workspaceSection", "pinCount",
  "disabled", "disabledReason", "isRegistered", "registeredSourceId",
  "registeredSourceRemovable", "paletteActionCommand",
] as const satisfies readonly (keyof WebviewComponentCatalogEntry)[];

type PaletteFields = Pick<WebviewComponentCatalogEntry, (typeof PALETTE_FIELDS)[number]>;

/** O que vai para a Webview. */
export type PaletteEntry = PaletteFields & {
  iconLightUri: string;
  /** Só quando difere do claro: a Webview usa um pelo outro quando falta. */
  iconDarkUri?: string;
};

/** Item pronto para a paleta, ainda sem os endereços da Webview (que mudam a cada janela). */
export interface PaletteItem {
  fields: PaletteFields;
  /** Desenho embutido ou arquivos no disco. */
  icon: { svg: string } | PaletteIconFiles;
  /** Subsistema do projeto aberto: não vale para a próxima abertura. */
  projectLocal?: true;
}

export function paletteFieldsOf(entry: WebviewComponentCatalogEntry): PaletteFields {
  const light: Record<string, unknown> = {};
  for (const field of PALETTE_FIELDS) {
    if (entry[field] !== undefined) light[field] = entry[field];
  }
  return light as PaletteFields;
}

export function paletteItemsOf(extensionPath: string, catalog: readonly WebviewComponentCatalogEntry[]): PaletteItem[] {
  const icons = new PaletteIconFinder(extensionPath);
  return catalog
    .filter((entry) => !entry.hidden && !entry.paletteHidden)
    .map((entry) => ({
      fields: paletteFieldsOf(entry),
      icon: entry.iconSvgInline ? { svg: entry.iconSvgInline } : icons.find(entry),
      ...(entry.projectLocal ? { projectLocal: true as const } : {}),
    }));
}

export interface PaletteIconFiles {
  light: string;
  dark: string;
}

/**
 * Acha o arquivo de ícone de cada item listando cada pasta UMA vez. Antes eram até 4 `existsSync` por
 * item e por envio (milhares de acessos que o antivírus intercepta um a um).
 */
export class PaletteIconFinder {
  private readonly listings = new Map<string, Set<string>>();

  constructor(private readonly extensionPath: string) {}

  find(entry: Pick<WebviewComponentCatalogEntry, "icon" | "iconFilePath">): PaletteIconFiles {
    if (entry.iconFilePath) {
      const file = this.withPrebuiltIcon(entry.iconFilePath);
      return { light: file, dark: file };
    }
    const fileName = this.componentIconName(entry.icon);
    return {
      light: this.withPrebuiltIcon(path.join(this.componentsDirectory("light"), fileName)),
      dark: this.withPrebuiltIcon(path.join(this.componentsDirectory("dark"), fileName)),
    };
  }

  private componentsDirectory(theme: "light" | "dark"): string {
    return path.join(this.extensionPath, "media", "components", theme);
  }

  private componentIconName(icon: string | undefined): string {
    if (icon) {
      for (const extension of ["png", "svg"]) {
        const name = `${icon}.${extension}`;
        if (this.has(path.join(this.componentsDirectory("light"), name)) && this.has(path.join(this.componentsDirectory("dark"), name))) return name;
      }
    }
    return "generic-component.svg";
  }

  /** Foto vetorizada (até 5,6 MB) num quadrado de 20 px: usa a miniatura gerada no empacotamento. */
  private withPrebuiltIcon(file: string): string {
    if (path.extname(file).toLowerCase() !== ".svg") return file;
    const prebuilt = prebuiltPaletteIconPath(file);
    return this.has(prebuilt) ? prebuilt : file;
  }

  private has(file: string): boolean {
    // `icon` pode trazer subpasta: a listagem é sempre a da pasta onde o arquivo estaria.
    const directory = path.dirname(file);
    let names = this.listings.get(directory);
    if (!names) {
      try {
        names = new Set(fs.readdirSync(directory));
      } catch {
        names = new Set();
      }
      this.listings.set(directory, names);
    }
    return names.has(path.basename(file));
  }
}

const SNAPSHOT_FORMAT = 1;
const EXTENSION_PATH_MARK = "<extensao>";

/**
 * Última lista mostrada, guardada entre sessões: a paleta aparece com ela assim que o VS Code ativa a
 * extensão, e o catálogo (centenas de manifestos, das quatro abas) é lido depois, em segundo plano.
 * Vale também depois de atualizar a extensão -- os ícones são guardados relativos à pasta dela --,
 * porque a lista verdadeira substitui esta em seguida.
 */
export class PaletteSnapshotStore {
  private saved: string | undefined;

  constructor(private readonly file: string, private readonly extensionPath: string) {}

  read(language: string): PaletteItem[] | undefined {
    try {
      const text = fs.readFileSync(this.file, "utf8");
      const snapshot = JSON.parse(text) as { format?: unknown; language?: unknown; items?: unknown };
      if (snapshot.format !== SNAPSHOT_FORMAT || snapshot.language !== language || !Array.isArray(snapshot.items) || snapshot.items.length === 0) return undefined;
      this.saved = text;
      return (snapshot.items as PaletteItem[]).map((item) => ({ fields: item.fields, icon: this.mapIcon(item.icon, (file) => this.expand(file)) }));
    } catch {
      return undefined; // primeira abertura, ou arquivo ilegível: a lista vem do catálogo
    }
  }

  async save(language: string, items: readonly PaletteItem[]): Promise<void> {
    const kept = items.filter((item) => !item.projectLocal).map((item) => ({ fields: item.fields, icon: this.mapIcon(item.icon, (file) => this.contract(file)) }));
    const text = JSON.stringify({ format: SNAPSHOT_FORMAT, language, items: kept });
    if (text === this.saved) return;
    this.saved = text;
    const temporary = `${this.file}.${process.pid}.tmp`;
    try {
      await fs.promises.mkdir(path.dirname(this.file), { recursive: true });
      await fs.promises.writeFile(temporary, text, "utf8");
      await fs.promises.rename(temporary, this.file);
    } catch {
      // Sem a lista guardada, a próxima abertura só espera o catálogo.
      await fs.promises.rm(temporary, { force: true }).catch(() => undefined);
    }
  }

  private mapIcon(icon: PaletteItem["icon"], map: (file: string) => string): PaletteItem["icon"] {
    return "svg" in icon ? icon : { light: map(icon.light), dark: map(icon.dark) };
  }

  private contract(file: string): string {
    return file.startsWith(this.extensionPath + path.sep) ? EXTENSION_PATH_MARK + file.slice(this.extensionPath.length) : file;
  }

  private expand(file: string): string {
    return file.startsWith(EXTENSION_PATH_MARK) ? this.extensionPath + file.slice(EXTENSION_PATH_MARK.length) : file;
  }
}
