import * as path from "path";
import assert from "assert";
import type * as HelpModule from "./ComponentHelpPanel";

const Module = require("module") as { _load: (request: string, parent: NodeModule | null, isMain: boolean) => unknown };
const load = Module._load;
let count = 0;
let reveals = 0;
let dispose: (() => void) | undefined;
let html = "";
let options: { enableScripts?: boolean; localResourceRoots?: Array<{ fsPath: string }> } | undefined;
Module._load = function (request, parent, isMain): unknown {
  if (request === "vscode") return {
    Uri: { joinPath: (base: { fsPath: string }, ...parts: string[]) => ({ fsPath: path.join(base.fsPath, ...parts) }) },
    ViewColumn: { Active: 1 },
    window: { createWebviewPanel: (_type: string, _title: string, _column: number, config: typeof options) => {
      count++; options = config;
      return { reveal: () => { reveals++; }, onDidDispose: (handler: () => void) => { dispose = handler; },
        webview: { cspSource: "https://local.help", asWebviewUri: (uri: { fsPath: string }) => `https://local.help/${encodeURIComponent(uri.fsPath)}`,
          set html(value: string) { html = value; } } };
    } },
  };
  return load.apply(this, [request, parent, isMain]);
};
const { openComponentManagerHelp } = require("./ComponentHelpPanel") as typeof HelpModule;
Module._load = load;
const root = path.resolve(__dirname, "../../../..");
openComponentManagerHelp({ fsPath: root } as never);
assert.strictEqual(count, 1);
assert.strictEqual(options?.enableScripts, false);
assert.strictEqual(options?.localResourceRoots?.[0]?.fsPath, path.join(root, "media", "help", "component-manager"));
assert.strictEqual((html.match(/src="https:\/\/local\.help\//g) ?? []).length, 7, "todas as capturas usam os recursos locais da webview");
assert(html.includes("Content-Security-Policy") && html.includes("default-src 'none'"));
assert(!html.includes('<script'), "o guia offline dispensa scripts");
openComponentManagerHelp({ fsPath: root } as never);
assert.strictEqual(count, 1);
assert.strictEqual(reveals, 1, "abrir novamente reutiliza a aba");
dispose?.();
openComponentManagerHelp({ fsPath: root } as never);
assert.strictEqual(count, 2, "é possível reabrir após fechar");
console.log("Component Help: offline assets, restricted resources, panel reuse and reopen passed.");
