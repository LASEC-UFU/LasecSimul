import * as fs from "fs";
import * as path from "path";
import * as os from "os";
import { createTestRunner, assert } from "../ipc/testSupport/MockCoreServer";
import { ComponentManager, applyComponentPreferences, normalizeComponentPreferences } from "./componentManager";
import type { RegisteredSource } from "./UnifiedCatalog";
import type { WebviewComponentCatalogEntry } from "../ui/webview/model";

const entry = (typeId: string, extra: Partial<WebviewComponentCatalogEntry> = {}): WebviewComponentCatalogEntry => ({
  typeId, label: typeId, pinCount: 2, category: "Testes", defaultProperties: {}, ...extra,
});

(async () => {
  const { test, finish } = createTestRunner("componentManager");
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), "lasecsimul-component-manager-"));
  let fixtureId = 0;
  const fixture = () => {
    const root = path.join(temp, String(fixtureId++));
    const extension = path.join(root, "extension");
    const storage = path.join(root, "storage");
    const directory = path.join(extension, "bundled", "devices");
    fs.mkdirSync(directory, { recursive: true });
    const sources: RegisteredSource[] = [];
    const entries: WebviewComponentCatalogEntry[] = [];
    const add = (id: string, dependencies: string[] = [], binary?: string) => {
      const filePath = path.join(directory, `${id}.lsdevice`);
      fs.writeFileSync(filePath, JSON.stringify({ typeId: id, dependencies: dependencies.map((typeId) => ({ typeId })), ...(binary ? { nativeEntry: { "win32-x64": binary } } : {}) }));
      const source: RegisteredSource = { id: `source:${id}`, kind: "abi-device", filePath, removable: false };
      sources.push(source);
      entries.push(entry(id, { registeredSourceId: source.id }));
      return filePath;
    };
    return { extension, storage, directory, sources, entries, add,
      manager: () => { const m = new ComponentManager(extension, storage); m.inventory(sources, entries); return m; } };
  };
  try {
    await test("tipos internos ESP vêm ocultos, podem ser habilitados e não desaparecem do circuito", () => {
      const ids = ["espressif.esp32", "espressif.esp32s3", "subcircuits.esp32_wroom32", "subcircuits.esp32_devkitc_v4", "subcircuits.esp32_s3_devkitc_1"];
      const entries = ids.map((id) => entry(id));
      const defaults = applyComponentPreferences(entries, normalizeComponentPreferences(undefined));
      assert(defaults.filter((e) => !e.paletteHidden).length === 2, "apenas placas completas visíveis por padrão");
      const custom = applyComponentPreferences(entries, normalizeComponentPreferences({ sections: ["digital"], components: {
        "espressif.esp32": { visible: true, section: "digital", folderPath: ["Meus componentes", "ESP"] },
      } }));
      assert(custom[0]?.paletteHidden === false && custom[0]?.folderPath?.[1] === "ESP", "override de visibilidade e pasta aplicado");
      assert(custom.every((e) => !e.hidden), "ocultar não apaga instâncias");
      assert(custom[3]?.paletteHidden === true, "aba desabilitada oculta seus itens");
      assert(applyComponentPreferences(entries, normalizeComponentPreferences({ sections: [] })).every((e) => e.paletteHidden), "nenhuma aba selecionada é permitido");
    });
    await test("desinstala arquivos e reinstala os mesmos bytes offline, inclusive após reiniciar", () => {
      const f = fixture(); const file = f.add("custom.sensor", [], "sensor.dll");
      const binary = path.join(f.directory, "sensor.dll"); fs.writeFileSync(binary, Buffer.from([0, 1, 255, 20]));
      const original = fs.readFileSync(file); const m = f.manager();
      m.apply({ sections: ["analog"], components: { "custom.sensor": { installed: false } } });
      assert(!fs.existsSync(file) && !fs.existsSync(binary), "arquivos foram fisicamente removidos");
      const reopened = new ComponentManager(f.extension, f.storage);
      assert(reopened.archivedSource(f.sources[0]!)?.entry.typeId === "custom.sensor", "metadados disponíveis sem manifesto");
      reopened.apply({ sections: ["analog"], components: { "custom.sensor": { installed: true } } });
      assert(fs.readFileSync(file).equals(original), "manifesto restaurado sem alteração");
      assert(fs.readFileSync(binary).equals(Buffer.from([0, 1, 255, 20])), "binário restaurado");
    });
    await test("arquivos compartilhados permanecem até o último consumidor ser desinstalado", () => {
      const f = fixture(); const a = f.add("a", [], "shared.dll"); const b = f.add("b", [], "shared.dll");
      const shared = path.join(f.directory, "shared.dll"); fs.writeFileSync(shared, "binary"); const m = f.manager();
      m.apply({ components: { a: { installed: false } } });
      assert(!fs.existsSync(a) && fs.existsSync(b) && fs.existsSync(shared), "consumidor B preserva DLL compartilhada");
      m.apply({ components: { a: { installed: false }, b: { installed: false } } });
      assert(!fs.existsSync(shared), "último consumidor libera arquivo");
      const blobs = fs.readdirSync(path.join(f.storage, "component-manager", "cache", "blobs"));
      assert(blobs.length === 3, "cache mantém só uma cópia da DLL compartilhada e os dois manifestos");
      m.apply({ components: { a: { installed: true }, b: { installed: false } } });
      assert(fs.readFileSync(shared, "utf8") === "binary", "cache de A restaura biblioteca compartilhada");
    });
    await test("dependências transitivas e componentes em uso são preservados; núcleo só é ocultado", () => {
      const f = fixture(); f.add("board", ["adapter"]); f.add("adapter", ["peripheral"]); f.add("peripheral"); f.add("inuse"); const m = f.manager();
      const result = m.apply({ components: { adapter: { installed: false }, peripheral: { installed: false }, inuse: { installed: false }, "passive.resistor": { installed: false, visible: false } } }, new Set(["inuse"]));
      assert(result.retainedDependencies.length === 3, "todos os necessários foram mantidos");
      assert(m.preferences.components["passive.resistor"]?.installed === undefined && m.preferences.components["passive.resistor"]?.visible === false, "núcleo não pode ser desinstalado");
      assert(f.sources.every((s) => fs.existsSync(s.filePath)), "nenhum arquivo necessário removido");
    });
    await test("biblioteca carregada pelo Core exclui desinstalados e mantém caminhos absolutos", () => {
      const f = fixture(); f.add("a"); f.add("b"); const m = f.manager();
      const library = path.join(f.directory, "library.json"); fs.writeFileSync(library, JSON.stringify({ publisher: "test", trust: "first-party", devices: f.sources.map((s, i) => ({ typeId: i ? "b" : "a", manifest: path.basename(s.filePath) })) }));
      m.apply({ components: { a: { installed: false } } });
      const selected = JSON.parse(fs.readFileSync(m.filteredLibrary(library)!, "utf8"));
      assert(selected.devices.length === 1 && selected.devices[0].typeId === "b", "somente instalado é enviado ao Core");
      assert(selected.devices[0].manifest === f.sources[1]?.filePath, "caminho relativo foi resolvido corretamente");
      assert(selected.publisher === "test", "metadados de confiança mantidos");
      m.apply({ components: { a: { installed: false }, b: { installed: false } } });
      assert(m.filteredLibrary(library) === undefined, "biblioteca vazia não é carregada");
    });
    await test("DLL em uso é removida no próximo início sem perder a possibilidade de reinstalar", () => {
      const f = fixture(); f.add("locked", [], "locked.dll");
      const binary = path.join(f.directory, "locked.dll"); fs.writeFileSync(binary, "locked bytes"); const m = f.manager();
      const nativeFs = require("fs") as typeof fs;
      const unlink = nativeFs.unlinkSync;
      try {
        nativeFs.unlinkSync = ((file: fs.PathLike) => {
          if (String(file) === binary) { const error: NodeJS.ErrnoException = new Error("locked"); error.code = "EPERM"; throw error; }
          return unlink(file);
        }) as typeof fs.unlinkSync;
        const result = m.apply({ components: { locked: { installed: false } } });
        assert(result.pendingFiles === 1 && fs.existsSync(binary), "arquivo bloqueado foi agendado");
      } finally { nativeFs.unlinkSync = unlink; }
      const next = new ComponentManager(f.extension, f.storage);
      assert(!fs.existsSync(binary), "remoção concluiu no próximo início");
      next.apply({ components: { locked: { installed: true } } });
      assert(fs.readFileSync(binary, "utf8") === "locked bytes", "cache preservado para reinstalação");
    });
    await test("atualização da extensão preserva escolhas e usa o pacote da versão nova na reinstalação", () => {
      const f = fixture(); f.add("upgraded", [], "runtime.dll");
      fs.writeFileSync(path.join(f.directory, "runtime.dll"), "version 1"); const m = f.manager();
      m.apply({ components: { upgraded: { installed: false, visible: false } } });
      const updatedExtension = path.join(path.dirname(f.extension), "extension-v2");
      const updatedDirectory = path.join(updatedExtension, "bundled", "devices"); fs.mkdirSync(updatedDirectory, { recursive: true });
      const updatedManifest = path.join(updatedDirectory, "upgraded.lsdevice");
      fs.writeFileSync(updatedManifest, JSON.stringify({ typeId: "upgraded", nativeEntry: { "win32-x64": "runtime.dll" }, version: 2 }));
      const updatedBinary = path.join(updatedDirectory, "runtime.dll"); fs.writeFileSync(updatedBinary, "version 2");
      const next = new ComponentManager(updatedExtension, f.storage);
      assert(!fs.existsSync(updatedManifest) && !fs.existsSync(updatedBinary), "seleção de não instalar reaplicada na versão nova");
      next.apply({ components: { upgraded: { installed: true } } });
      assert(fs.readFileSync(updatedBinary, "utf8") === "version 2", "reinstalação usa os arquivos atualizados");
      assert(JSON.parse(fs.readFileSync(updatedManifest, "utf8")).version === 2, "manifesto da versão atual preservado");
    });
    await test("falha ao salvar desfaz a remoção dos arquivos e preserva as escolhas anteriores", () => {
      const f = fixture(); const file = f.add("rollback"); const m = f.manager();
      const nativeFs = require("fs") as typeof fs;
      const write = nativeFs.writeFileSync;
      let rejected = false;
      try {
        nativeFs.writeFileSync = ((target: fs.PathOrFileDescriptor, data: string | NodeJS.ArrayBufferView, options?: unknown) => {
          if (String(target).endsWith("index.json.tmp")) throw new Error("disk full");
          return write(target, data, options as never);
        }) as typeof fs.writeFileSync;
        try { m.apply({ components: { rollback: { installed: false } } }); } catch { rejected = true; }
      } finally { nativeFs.writeFileSync = write; }
      assert(rejected && fs.existsSync(file), "arquivo removido foi restaurado");
      assert(m.preferences.components.rollback?.installed !== false, "preferência anterior mantida");
    });
    await test("pastas inválidas são recusadas e arquivos fora da instalação nunca são removidos", () => {
      let rejected = false;
      try { normalizeComponentPreferences({ components: { a: { folderPath: [".."] } } }); } catch { rejected = true; }
      assert(rejected, "pasta inválida recusada");
      const f = fixture(); const external = path.join(temp, "source.lssubcircuit"); fs.writeFileSync(external, "{}");
      const m = f.manager(); m.inventory([{ id: "outside", kind: "subcircuit-file", filePath: external }], [entry("outside", { registeredSourceId: "outside" })]);
      m.apply({ components: { outside: { installed: false } } });
      assert(fs.existsSync(external) && !m.canUninstall("outside"), "arquivo fonte não foi removido");
    });
  } finally {
    // Test fixture root is created above and never supplied by external input.
    assert(path.dirname(path.resolve(temp)) === path.resolve(os.tmpdir()) && path.basename(temp).startsWith("lasecsimul-component-manager-"), "limpeza restrita à pasta temporária do teste");
    fs.rmSync(temp, { recursive: true, force: true });
  }
  const { failed } = finish(); process.exitCode = failed ? 1 : 0;
})();
