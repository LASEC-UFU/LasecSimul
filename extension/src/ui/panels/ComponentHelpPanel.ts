import * as fs from "fs";
import * as vscode from "vscode";

let panel: vscode.WebviewPanel | undefined;

/** The illustrated guide ships with the extension so settings help also works offline. */
export function openComponentManagerHelp(extensionUri: vscode.Uri): void {
  if (panel) { panel.reveal(); return; }
  const directory = vscode.Uri.joinPath(extensionUri, "media", "help", "component-manager");
  const file = vscode.Uri.joinPath(directory, "index.html");
  const html = fs.readFileSync(file.fsPath, "utf8");
  const view = vscode.window.createWebviewPanel("lasecsimul.componentHelp", "Ajuda — Componentes e instalação", vscode.ViewColumn.Active,
    { enableScripts: false, localResourceRoots: [directory] });
  panel = view;
  view.onDidDispose(() => { panel = undefined; });
  const csp = `<meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src ${view.webview.cspSource} data:; style-src 'unsafe-inline';">`;
  view.webview.html = html.replace("</head>", `${csp}</head>`)
    .replace(/src="([a-z0-9-]+\.png)"/g, (_match, name: string) => `src="${view.webview.asWebviewUri(vscode.Uri.joinPath(directory, name))}"`);
}
