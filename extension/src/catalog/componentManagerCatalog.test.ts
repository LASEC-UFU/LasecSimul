import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import { createTestRunner, assert } from "../ipc/testSupport/MockCoreServer";
import { initializeComponentManager } from "./componentManager";
import type * as Commands from "./catalogCommands";
import type * as State from "../state";
import type { WebviewComponentCatalogEntry } from "../ui/webview/model";

const Module = require("module") as { _load: (request: string, parent: NodeModule | null, isMain: boolean) => unknown };
const originalLoad = Module._load;
Module._load = function (request, parent, isMain): unknown {
  if (request === "vscode") return { env: { language: "pt-BR" }, workspace: { getConfiguration: () => ({ get: () => "system" }) } };
  return originalLoad.apply(this, [request, parent, isMain]);
};
const { readLibraryCatalog, mergeLibraryCatalog, refreshUnifiedCatalogState } = require("./catalogCommands") as typeof Commands;
const { state } = require("../state") as typeof State;
Module._load = originalLoad;

(async () => {
  const { test, finish } = createTestRunner("componentManager + catalog");
  const root = fs.mkdtempSync(path.join(os.tmpdir(), "lasecsimul-manager-catalog-"));
  const extensionPath = path.join(root, "extension");
  const directory = path.join(extensionPath, "bundled", "subcircuits");
  fs.mkdirSync(directory, { recursive: true });
  const schema = path.join(extensionPath, "bundled", "project", "schema");
  fs.mkdirSync(schema, { recursive: true });
  fs.writeFileSync(path.join(schema, "component-catalog.json"), JSON.stringify({ schemaVersion: 1, items: [], deviceLibraries: ["bundled/subcircuits/library.json"] }));
  const typeId = "subcircuits.optional_sensor";
  const manifest = path.join(directory, "optional.lssubcircuit");
  fs.writeFileSync(manifest, JSON.stringify({ schemaVersion: 3, typeId, name: "Sensor opcional", components: [], topology: { revision: 0, nodes: [], conductors: [] },
    interface: [{ pinId: "P1", label: "P1", internalTunnel: "P1" }], exposedComponents: [], folderPath: ["Sensores"] }));
  const libraryPath = path.join(directory, "library.json");
  fs.writeFileSync(libraryPath, JSON.stringify({ schemaVersion: 1, subcircuits: [{ typeId, manifest: "optional.lssubcircuit" }] }));
  state.extensionContext = { extensionPath } as never;
  try {
    await test("descoberta, desinstalação, reinício e reinstalação usam o mesmo typeId", async () => {
      const storage = path.join(root, "storage");
      const manager = initializeComponentManager(extensionPath, storage);
      const first = readLibraryCatalog(extensionPath);
      assert(mergeLibraryCatalog(extensionPath, first).some((e) => e.typeId === typeId && !e.disabled), "tipo inicial foi descoberto");
      manager.apply({ components: { [typeId]: { installed: false } } });
      assert(!fs.existsSync(manifest), "manifesto foi removido");
      initializeComponentManager(extensionPath, storage);
      const reopened = readLibraryCatalog(extensionPath);
      const item = mergeLibraryCatalog(extensionPath, reopened).find((e) => e.typeId === typeId);
      assert(item?.disabled === true && item.paletteHidden === true, "tipo desinstalado preserva ID e metadados sem aparecer na paleta");
      assert(!reopened.resolved.some((r) => r.entry.typeId.startsWith("registered.error.")), "ausência esperada não vira erro de manifesto");
      const requests: string[] = [];
      let effective: WebviewComponentCatalogEntry[] = [];
      await refreshUnifiedCatalogState(true, {
        loadConfiguredDeviceLibraries: async (_root, selected) => { requests.push(...selected.map((r) => r.absolutePath)); return new Map(); },
        setEffectiveCatalog: (entries) => { effective = entries; },
      });
      assert(requests.length === 0, "biblioteca sem itens instalados não foi enviada ao Core");
      const restoredManager = initializeComponentManager(extensionPath, storage);
      restoredManager.apply({ components: { [typeId]: { installed: true, visible: true, section: "misc", folderPath: ["Meus sensores", "Temperatura"] } } });
      await refreshUnifiedCatalogState(true, {
        loadConfiguredDeviceLibraries: async (_root, selected) => { requests.push(...selected.map((r) => r.absolutePath)); return new Map(); },
        setEffectiveCatalog: (entries) => { effective = entries; },
      });
      const restored = effective.find((e) => e.typeId === typeId);
      assert(restored?.disabled === false && !restored.paletteHidden, "tipo reinstalado volta habilitado");
      assert(restored?.workspaceSection === "misc" && restored.folderPath?.join("/") === "Meus sensores/Temperatura", "destino personalizado persistido");
      assert(requests.includes(libraryPath), "biblioteca original volta ao Core após reinstalar");
    });
  } finally {
    state.extensionContext = undefined;
    assert(path.dirname(path.resolve(root)) === path.resolve(os.tmpdir()) && path.basename(root).startsWith("lasecsimul-manager-catalog-"), "limpeza limitada ao teste");
    fs.rmSync(root, { recursive: true, force: true });
  }
  const { failed } = finish(); process.exitCode = failed ? 1 : 0;
})();
