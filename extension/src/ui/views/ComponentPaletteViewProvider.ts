import { componentPreferences } from "../../catalog/componentManager";
import { WorkspaceSection } from "../webview/workspace";
import * as path from "path";
import * as vscode from "vscode";
import type { WebviewGeometry } from "../webview/visualDocument";
import { LasecSimulLanguage } from "../../language";
import { WebviewComponentCatalogEntry } from "../webview/model";
import { PaletteEntry, PaletteItem, paletteItemsOf, PaletteSnapshotStore } from "./paletteEntries";

interface PaletteHostState {
  catalog: PaletteEntry[];
  language: LasecSimulLanguage;
  enabledSections: WorkspaceSection[];
}

type PaletteWebviewMessage =
  | { type: "webviewReady" }
  | { type: "startPlacingComponent"; typeId: string }
  | { type: "runPaletteAction"; command: string }
  | { type: "removeRegistered"; sourceId: string }
  | { type: "windowGeometry"; geometry: WebviewGeometry };

const VIEW_REQUEST_GRACE_MS = 300;

export class ComponentPaletteViewProvider implements vscode.WebviewViewProvider {
  private view: vscode.WebviewView | undefined;
  /** Lista mostrada: a guardada da última sessão até o catálogo desta ser lido. */
  private items: PaletteItem[] | undefined;
  private readonly snapshots: PaletteSnapshotStore;
  /** Estado embutido no HTML atual e último estado que a Webview tem: nada é enviado de novo sem ter
   * mudado (reenviar redesenha a lista e fecha as pastas que o usuário abriu). */
  private htmlState = "";
  private sentState = "";
  private webviewReady = false;
  private localRoots = "";
  private readonly readyWaiters: Array<() => void> = [];

  constructor(
    private readonly extensionUri: vscode.Uri,
    snapshotFile: string,
    /** Lê o catálogo e chama `setCatalog`: só quando não há lista guardada para mostrar. */
    private readonly loadCatalog: () => void,
    private language: LasecSimulLanguage,
    private readonly onAddComponent: (typeId: string) => void,
    private readonly onRemoveRegistered: (item: { sourceId?: string }) => void | Promise<void>,
    private readonly onRunAction: (command: string) => void = () => undefined,
    private readonly onWindowGeometry: (geometry: WebviewGeometry) => void = () => undefined,
  ) {
    this.snapshots = new PaletteSnapshotStore(snapshotFile, extensionUri.fsPath);
    this.items = this.snapshots.read(language);
  }

  setCatalog(catalog: WebviewComponentCatalogEntry[]): void {
    this.items = paletteItemsOf(this.extensionUri.fsPath, catalog);
    void this.snapshots.save(this.language, this.items);
    this.updateWebviewOptions();
    void this.postState();
  }

  setLanguage(language: LasecSimulLanguage): void {
    this.language = language;
    void this.postState();
  }

  resolveWebviewView(webviewView: vscode.WebviewView): void | Thenable<void> {
    if (!this.items) this.loadCatalog();
    this.view = webviewView;
    this.webviewReady = false;
    this.localRoots = "";
    this.updateWebviewOptions();
    webviewView.webview.onDidReceiveMessage((message: PaletteWebviewMessage) => this.handleMessage(message));
    webviewView.webview.html = this.renderHtml(webviewView.webview);
  }

  /** Resolve quando a paleta visível terminou de desenhar. Trabalho pesado da ativação espera por
   * isto para não disputar os núcleos com a primeira imagem. O VS Code só pede a paleta logo depois
   * de a ativação devolver o controle: se não pedir nesse instante, ela não está à mostra. */
  async whenPainted(timeoutMs: number): Promise<void> {
    if (!this.view) await new Promise((resolve) => setTimeout(resolve, VIEW_REQUEST_GRACE_MS));
    if (!this.view?.visible || this.webviewReady) return;
    await new Promise<void>((resolve) => {
      const timer = setTimeout(resolve, timeoutMs);
      this.readyWaiters.push(() => { clearTimeout(timer); resolve(); });
    });
  }

  private updateWebviewOptions(): void {
    if (!this.view) return;
    const extensionPath = this.extensionUri.fsPath;
    const bundled = path.join(extensionPath, "bundled");
    const iconRoots = new Set<string>();
    const components = path.join(extensionPath, "media", "components");
    for (const { icon } of this.items ?? []) {
      if ("svg" in icon) continue;
      for (const directory of [path.dirname(icon.light), path.dirname(icon.dark)]) {
        if (!directory.startsWith(bundled + path.sep) && !directory.startsWith(components + path.sep)) iconRoots.add(directory);
      }
    }
    // Trocar `options` recarrega a Webview inteira: só quando as pastas mudam de verdade.
    const localRoots = JSON.stringify([...iconRoots].sort());
    if (localRoots === this.localRoots) return;
    this.localRoots = localRoots;
    this.view.webview.options = {
      enableScripts: true,
      localResourceRoots: [
        vscode.Uri.file(components),
        vscode.Uri.joinPath(this.extensionUri, "src", "ui", "palette"),
        vscode.Uri.joinPath(this.extensionUri, "out-webview"),
        vscode.Uri.file(bundled),
        ...[...iconRoots].map((root) => vscode.Uri.file(root)),
      ],
    };
  }

  private handleMessage(message: PaletteWebviewMessage): void {
    if (message.type === "webviewReady") {
      // A página (re)carregada tem o estado do HTML; só envia se ele já ficou velho.
      this.webviewReady = true;
      this.sentState = this.htmlState;
      void this.postState();
      for (const resolve of this.readyWaiters.splice(0)) resolve();
      return;
    }
    if (message.type === "startPlacingComponent") {
      this.onAddComponent(message.typeId);
      return;
    }
    if (message.type === "runPaletteAction") {
      if (["lasecsimul.openControlDesigner", "lasecsimul.openIdent", "lasecsimul.openHmi3d", "lasecsimul.insertCheckedAvr", "lasecsimul.insertCheckedSam3x", "lasecsimul.insertCheckedStm32F411"].includes(message.command)) this.onRunAction(message.command);
      return;
    }
    if (message.type === "windowGeometry") {
      this.onWindowGeometry(message.geometry);
      return;
    }
    if (message.type === "removeRegistered") {
      void this.onRemoveRegistered({ sourceId: message.sourceId });
      return;
    }
  }

  private postState(): Thenable<boolean> {
    // Antes do `webviewReady` não há quem receba: o aviso dela compara com o estado atual.
    if (!this.view || !this.webviewReady) return Promise.resolve(false);
    const state = this.currentState();
    const serialized = JSON.stringify(state);
    if (serialized === this.sentState) return Promise.resolve(true);
    this.sentState = serialized;
    return this.view.webview.postMessage({ type: "sync", state });
  }

  private currentState(): PaletteHostState {
    const action: WebviewComponentCatalogEntry = {
      typeId: "action.controlDesigner", label: "SisoTools", category: "Ferramentas",
      folderPath: ["Ferramentas"], workspaceSection: "control", icon: "control", pinCount: 0,
      iconSvgInline: '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7"><path d="M3 17h4l3-10 4 12 3-8h4"/><circle cx="10" cy="7" r="1.5" fill="currentColor"/></svg>',
      defaultProperties: {}, paletteActionCommand: "lasecsimul.openControlDesigner",
    };
    const identAction: WebviewComponentCatalogEntry = {
      typeId: "action.ident", label: "Ident", category: "Ferramentas",
      folderPath: ["Ferramentas"], workspaceSection: "control", icon: "control", pinCount: 0,
      iconSvgInline: '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7"><path d="M3 18h18M5 15l4-5 3 3 6-8"/><circle cx="18" cy="5" r="2"/></svg>',
      defaultProperties: {}, paletteActionCommand: "lasecsimul.openIdent",
    };
    const tools = componentPreferences().sections.includes("control") ? paletteItemsOf(this.extensionUri.fsPath, [action, identAction]) : [];
    const checked = componentPreferences().sections.includes("digital") ? paletteItemsOf(this.extensionUri.fsPath, [{
      typeId: "action.checkedAvr", label: "AVR experimental (GPIO 5 V)", category: "Microcontroladores",
      folderPath: ["Microcontroladores", "Experimental"], workspaceSection: "digital", pinCount: 0,
      defaultProperties: {}, paletteActionCommand: "lasecsimul.insertCheckedAvr",
    }, {
      typeId: "action.checkedSam3x", label: "SAM3X8E experimental (PIO 3,3 V)", category: "Microcontroladores",
      folderPath: ["Microcontroladores", "Experimental"], workspaceSection: "digital", pinCount: 0,
      defaultProperties: {}, paletteActionCommand: "lasecsimul.insertCheckedSam3x",
    }, {
      typeId: "action.checkedStm32F411", label: "STM32F411CE experimental (3,3 V)", category: "Microcontroladores",
      folderPath: ["Microcontroladores", "Experimental"], workspaceSection: "digital", pinCount: 0,
      defaultProperties: {}, paletteActionCommand: "lasecsimul.insertCheckedStm32F411",
    }]) : [];
    return {
      catalog: [...(this.items ?? []), ...tools, ...checked].map((item) => this.entryForWebview(item)),
      language: this.language,
      enabledSections: componentPreferences().sections,
    };
  }

  private renderHtml(webview: vscode.Webview): string {
    const nonce = String(Date.now());
    const scriptUri = webview.asWebviewUri(vscode.Uri.joinPath(this.extensionUri, "out-webview", "palette.js"));
    const styleUri = webview.asWebviewUri(vscode.Uri.joinPath(this.extensionUri, "src", "ui", "palette", "styles.css"));
    this.htmlState = JSON.stringify(this.currentState());
    this.sentState = this.htmlState;
    // `<` escapado: um rótulo com "</script>" não pode encerrar o bloco.
    const initialStateJson = this.htmlState.replace(/</g, "\\u003c");

    return `
      <!doctype html>
      <html lang="${this.language}">
        <head>
          <meta charset="UTF-8" />
          <meta name="viewport" content="width=device-width, initial-scale=1.0" />
          <meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src ${webview.cspSource} data:; style-src ${webview.cspSource} 'unsafe-inline'; script-src ${webview.cspSource} 'nonce-${nonce}';" />
          <link rel="stylesheet" href="${styleUri}" />
          <title>LasecSimul Palette</title>
        </head>
        <body>
          <main id="app"></main>
          <script nonce="${nonce}">window.__LASECSIMUL_PALETTE_STATE__ = ${initialStateJson};</script>
          <script type="module" nonce="${nonce}" src="${scriptUri}"></script>
        </body>
      </html>
    `;
  }

  private entryForWebview({ fields, icon }: PaletteItem): PaletteEntry {
    if ("svg" in icon) return { ...fields, iconLightUri: `data:image/svg+xml,${encodeURIComponent(icon.svg)}` };
    const uri = (file: string): string => {
      const fileUri = vscode.Uri.file(file);
      return (this.view?.webview.asWebviewUri(fileUri) ?? fileUri).toString();
    };
    return { ...fields, iconLightUri: uri(icon.light), ...(icon.dark !== icon.light ? { iconDarkUri: uri(icon.dark) } : {}) };
  }
}
