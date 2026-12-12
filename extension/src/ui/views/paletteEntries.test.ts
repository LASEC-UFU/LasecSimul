import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import { assert, createTestRunner } from "../../ipc/testSupport/MockCoreServer";
import { loadUnifiedCatalog } from "../../catalog/UnifiedCatalog";
import { prebuiltPaletteIconPath } from "../../catalog/rasterizedImages";
import { extensionRoot } from "../../extensionRoot";
import { buildPaletteTree, PaletteRenderableEntry } from "../webview/paletteTree";
import type { WebviewComponentCatalogEntry } from "../webview/model";
import { paletteFieldsOf, PaletteIconFinder, paletteItemsOf, PaletteSnapshotStore } from "./paletteEntries";

(async () => {
  const { test, finish } = createTestRunner("paletteEntries");
  const catalog = loadUnifiedCatalog(extensionRoot(), "pt-BR").catalog;

  await test("a paleta monta a mesma lista só com os campos enviados", () => {
    const sent = JSON.parse(JSON.stringify(catalog.filter((entry) => !entry.hidden && !entry.paletteHidden).map(paletteFieldsOf))) as PaletteRenderableEntry[];
    for (const section of ["analog", "digital", "control", "misc"] as const) {
      const full = JSON.stringify(buildPaletteTree(catalog, "", section, "pt-BR"));
      assert(full.length > 2, `a seção ${section} deveria ter itens`);
      assert(JSON.stringify(buildPaletteTree(sent, "", section, "pt-BR")) === full, `a seção ${section} mudou`);
    }
    assert(JSON.stringify(buildPaletteTree(sent, "sensor", undefined, "en")) === JSON.stringify(buildPaletteTree(catalog, "sensor", undefined, "en")), "a busca mudou");
  });

  await test("o envio à paleta não leva o desenho dos símbolos", () => {
    const bytes = JSON.stringify(catalog.map(paletteFieldsOf)).length;
    assert(bytes < 400_000, `${bytes} bytes para ${catalog.length} itens`);
    assert(!JSON.stringify(paletteFieldsOf(catalog[0]!)).includes("package"), "o símbolo não deveria ir");
  });

  const scratch = fs.mkdtempSync(path.join(os.tmpdir(), "lasecsimul-palette-test-"));
  const components = (theme: string): string => path.join(scratch, "media", "components", theme);
  const write = (file: string): void => { fs.mkdirSync(path.dirname(file), { recursive: true }); fs.writeFileSync(file, "x"); };
  const entry = (fields: Partial<WebviewComponentCatalogEntry>): WebviewComponentCatalogEntry => fields as WebviewComponentCatalogEntry;
  for (const theme of ["light", "dark"]) {
    for (const name of ["generic-component.svg", "resistor.svg", "display.png", "display.svg", "tanque.svg"]) write(path.join(components(theme), name));
    write(prebuiltPaletteIconPath(path.join(components(theme), "tanque.svg")));
  }
  write(path.join(components("light"), "so-claro.svg"));
  const photo = path.join(scratch, "subcircuits", "ld301.svg");
  write(photo);

  await test("ícone: PNG antes de SVG, e o genérico quando falta um dos temas", () => {
    const finder = new PaletteIconFinder(scratch);
    const name = (icon: string | undefined): string => path.basename(finder.find(entry({ icon })).dark);
    assert(name("display") === "display.png", name("display"));
    assert(name("resistor") === "resistor.svg", name("resistor"));
    assert(name("so-claro") === "generic-component.svg", name("so-claro"));
    assert(name("nao-existe") === "generic-component.svg" && name(undefined) === "generic-component.svg", "sem ícone deveria cair no genérico");
    assert(finder.find(entry({ icon: "resistor" })).light === path.join(components("light"), "resistor.svg"), "tema claro");
  });

  await test("ícone: usa a miniatura do empacotamento quando ela existe", () => {
    assert(new PaletteIconFinder(scratch).find(entry({ icon: "tanque" })).light.endsWith("tanque.svg.palette.png"), "ícone do catálogo");
    assert(new PaletteIconFinder(scratch).find(entry({ iconFilePath: photo })).light === photo, "sem miniatura fica o SVG");
    write(prebuiltPaletteIconPath(photo));
    assert(new PaletteIconFinder(scratch).find(entry({ iconFilePath: photo })).light === prebuiltPaletteIconPath(photo), "foto com miniatura");
  });

  await test("a lista guardada volta igual, na pasta da versão nova e sem os subsistemas do projeto", async () => {
    const file = path.join(scratch, "global", "palette-snapshot.json");
    const items = paletteItemsOf(scratch, [
      entry({ typeId: "a", label: "A", category: "C", pinCount: 2, icon: "resistor" }),
      entry({ typeId: "b", label: "B", category: "C", pinCount: 0, iconSvgInline: "<svg/>" }),
      entry({ typeId: "c", label: "C", category: "C", pinCount: 0, iconFilePath: path.join(os.tmpdir(), "fora", "x.png") }),
      entry({ typeId: "oculto", label: "O", category: "C", pinCount: 0, hidden: true }),
    ]);
    const local = paletteItemsOf(scratch, [entry({ typeId: "subsistema", label: "S", category: "C", pinCount: 0, projectLocal: true })]);
    assert(items.length === 3, `itens ocultos não entram: ${items.length}`);
    const store = new PaletteSnapshotStore(file, scratch);
    assert(store.read("pt-BR") === undefined, "sem arquivo não há lista");
    await store.save("pt-BR", [...items, ...local]);
    assert(JSON.stringify(new PaletteSnapshotStore(file, scratch).read("pt-BR")) === JSON.stringify(items), "a lista mudou");
    assert(store.read("en") === undefined, "outra língua não serve");
    const updated = new PaletteSnapshotStore(file, path.join(scratch, "versao-nova")).read("pt-BR")!;
    const icon = updated[0]!.icon as { light: string };
    assert(icon.light === path.join(scratch, "versao-nova", "media", "components", "light", "resistor.svg"), icon.light);
    fs.writeFileSync(file, "{ truncado");
    assert(new PaletteSnapshotStore(file, scratch).read("pt-BR") === undefined, "arquivo ilegível não derruba a paleta");
  });

  fs.rmSync(scratch, { recursive: true, force: true });
  const { failed } = finish();
  process.exitCode = failed > 0 ? 1 : 0;
})().catch((error) => { console.error(error); process.exitCode = 1; });
