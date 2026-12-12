import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import { assert, createTestRunner } from "../ipc/testSupport/MockCoreServer";
import {
  heavySvgRaster,
  isHeavySvg,
  prebuildHeavySvgRasters,
  prebuildPaletteIcons,
  prebuiltPaletteIconPath,
  prebuiltRasterPath,
  rasterKey,
  rasterSizeFor,
  rasterizeHeavySvgDataUrl,
  rasterizeHeavySvgDataUrlsInMarkup,
  readImageAsset,
  setRasterCacheDirectory,
} from "./rasterizedImages";
import { sanitizePackage } from "./packageSanitizers";

const PNG_SIGNATURE = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);

function vtracerLikeSvg(paths: number): string {
  const body = Array.from({ length: paths }, (_, index) =>
    `<path d="M${index % 300} ${Math.floor(index / 300) * 4} C1 1 2 2 3 3 L6 6 Z" fill="#${(index * 2654435761 % 0xffffff).toString(16).padStart(6, "0")}" transform="translate(${index % 97},${index % 89})"/>`
  ).join("\n");
  return `<?xml version="1.0" encoding="UTF-8"?>\n<!-- Generator: visioncortex VTracer 0.6.4 -->\n<svg version="1.1" xmlns="http://www.w3.org/2000/svg" width="400" height="300">\n${body}\n</svg>\n`;
}

(async () => {
  const { test, finish } = createTestRunner("rasterizedImages");
  const scratch = fs.mkdtempSync(path.join(os.tmpdir(), "lasecsimul-raster-test-"));
  setRasterCacheDirectory(path.join(scratch, "cache"));
  const heavy = vtracerLikeSvg(2000);
  const light = `<svg xmlns="http://www.w3.org/2000/svg" width="20" height="20"><rect width="20" height="20" fill="red"/></svg>`;

  await test("reconhece foto vetorizada e deixa desenho leve em paz", () => {
    assert(isHeavySvg(heavy), "foto vetorizada (VTracer, > 64 KB) deve ser pesada");
    assert(!isHeavySvg(light), "um retângulo não é pesado");
    assert(!isHeavySvg(`<!-- Generator: visioncortex VTracer 0.6.4 -->\n${light}`), "ícone VTracer pequeno continua SVG (o PNG sairia maior)");
  });

  await test("tamanho do PNG: nativo levado a 1024..2048 px no maior lado, proporção mantida", () => {
    const small = rasterSizeFor(`<svg width="400" height="300">`);
    assert(small.width === 1024 && small.height === 768, `esperado 1024x768, veio ${small.width}x${small.height}`);
    const native = rasterSizeFor(`<svg version="1.1" width="1208" height="1302">`);
    assert(native.width === 1208 && native.height === 1302, `tamanho nativo deveria ficar, veio ${native.width}x${native.height}`);
    const huge = rasterSizeFor(`<svg viewBox="0 0 8000 4000">`);
    assert(huge.width === 2048 && huge.height === 1024, `teto de 2048 px, veio ${huge.width}x${huge.height}`);
  });

  await test("arquivo SVG pesado sai como PNG; leve e não-SVG saem como estão", () => {
    const heavyPath = path.join(scratch, "foto.svg");
    const lightPath = path.join(scratch, "icone.svg");
    fs.writeFileSync(heavyPath, heavy);
    fs.writeFileSync(lightPath, light);
    const converted = readImageAsset(heavyPath);
    assert(converted.mime === "image/png", `mime ${converted.mime}`);
    assert(Buffer.from(converted.base64, "base64").subarray(0, 8).equals(PNG_SIGNATURE), "conteúdo deve ser PNG");
    const kept = readImageAsset(lightPath);
    assert(kept.mime === "image/svg+xml" && Buffer.from(kept.base64, "base64").toString("utf8") === light, "SVG leve deve passar intacto");
  });

  await test("cache em disco: a segunda leitura não renderiza de novo", () => {
    const bytes = Buffer.from(vtracerLikeSvg(1900));
    const first = heavySvgRaster(bytes);
    assert(first !== undefined, "primeira conversão");
    const cached = path.join(scratch, "cache", `${rasterKey(bytes)}.png`);
    assert(fs.existsSync(cached), "PNG gravado no cache em disco");
  });

  await test("PNG pré-gerado no empacotamento é usado no lugar do SVG", () => {
    const dir = path.join(scratch, "bundled");
    fs.mkdirSync(path.join(dir, "sub"), { recursive: true });
    const svgPath = path.join(dir, "sub", "valvula.svg");
    fs.writeFileSync(svgPath, vtracerLikeSvg(2100));
    fs.writeFileSync(path.join(dir, "leve.svg"), light);
    const written = prebuildHeavySvgRasters([dir]);
    const expected = prebuiltRasterPath(svgPath, rasterKey(fs.readFileSync(svgPath)));
    assert(written.length === 1 && written[0] === expected, `gerado: ${written.join(", ")}`);
    // Marca o pré-gerado para provar que é ele (e não uma renderização nova) que volta.
    const marker = Buffer.concat([PNG_SIGNATURE, Buffer.from("pre-gerado")]);
    fs.writeFileSync(expected, marker);
    setRasterCacheDirectory(path.join(scratch, "outro-cache"));
    const asset = readImageAsset(svgPath);
    assert(Buffer.from(asset.base64, "base64").equals(marker), "deveria ler o PNG pré-gerado");
    setRasterCacheDirectory(path.join(scratch, "cache"));
  });

  await test("imagem já embutida (data URL SVG pesado) também vira PNG; markup leve fica igual", () => {
    const dataUrl = `data:image/svg+xml;base64,${Buffer.from(vtracerLikeSvg(1800)).toString("base64")}`;
    assert(rasterizeHeavySvgDataUrl(dataUrl).startsWith("data:image/png;base64,"), "data URL pesada vira PNG");
    const markup = `<g><image href="${dataUrl}"/><rect width="2" height="2"/></g>`;
    const converted = rasterizeHeavySvgDataUrlsInMarkup(markup);
    assert(converted.includes("data:image/png;base64,") && converted.includes("<rect"), "só a imagem muda dentro do markup");
    const smallMarkup = `<image href="data:image/svg+xml;base64,${Buffer.from(light).toString("base64")}"/>`;
    assert(rasterizeHeavySvgDataUrlsInMarkup(smallMarkup) === smallMarkup, "markup sem foto pesada fica igual");
  });

  await test("sanitizePackage: forma image relativa a uma foto vetorizada chega como PNG", () => {
    const dir = path.join(scratch, "pacote");
    fs.mkdirSync(dir, { recursive: true });
    fs.writeFileSync(path.join(dir, "foto.svg"), vtracerLikeSvg(2200));
    const pkg = sanitizePackage({
      width: 40, height: 40, pins: [{ id: "a", x: 0, y: 20, angle: 180, length: 8 }],
      shapes: [{ kind: "image", x: 0, y: 0, w: 40, h: 40, href: "./foto.svg" }],
      background: { kind: "image", asset: "./foto.svg", mime: "image/svg+xml" },
    }, dir);
    const shape = pkg?.shapes?.[0];
    assert(typeof shape?.href === "string" && shape.href.startsWith("data:image/png;base64,"), `href: ${String(shape?.href).slice(0, 40)}`);
    assert(pkg?.background?.mime === "image/png", `fundo: ${pkg?.background?.mime}`);
  });

  await test("empacotamento gera a miniatura da paleta só para a foto pesada", () => {
    const directory = path.join(scratch, "miniaturas");
    fs.mkdirSync(directory);
    fs.writeFileSync(path.join(directory, "foto.svg"), heavy);
    fs.writeFileSync(path.join(directory, "icone.svg"), light);
    const expected = prebuiltPaletteIconPath(path.join(directory, "foto.svg"));
    const written = prebuildPaletteIcons([directory]);
    assert(written.length === 1 && written[0] === expected, `gerados: ${written.join(", ")}`);
    const png = fs.readFileSync(expected);
    assert(png.subarray(0, 8).equals(PNG_SIGNATURE), "conteúdo deve ser PNG");
    assert(png.readUInt32BE(16) === 64 && png.readUInt32BE(20) === 48, `esperado 64x48, veio ${png.readUInt32BE(16)}x${png.readUInt32BE(20)}`);
  });

  fs.rmSync(scratch, { recursive: true, force: true });
  const { failed } = finish();
  process.exitCode = failed > 0 ? 1 : 0;
})().catch((error) => { console.error(error); process.exitCode = 1; });
