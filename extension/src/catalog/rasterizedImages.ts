import * as crypto from "crypto";
import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import type * as ResvgModule from "@resvg/resvg-js";

/**
 * Fotos vetorizadas (VTracer: milhares de curvas) viram PNG antes de chegar à Webview.
 *
 * O Chromium rasteriza uma imagem SVG de novo a cada escala, curva por curva: no zoom do esquemático,
 * as ~32 mil curvas das fotos do LD301/FY301/CLP eram redesenhadas a cada passo da roda, e com a
 * simulação rodando o símbolo é refeito a cada pacote de telemetria (docs/70 §4.1–§4.2). Um PNG no
 * tamanho nativo da foto tem o mesmo detalhe (as fotos vetorizadas vieram de PNGs desse tamanho) e
 * custa só uma reamostragem por quadro.
 *
 * O SVG continua sendo o arquivo-fonte. O PNG vem, nesta ordem, de:
 *  1. um irmão pré-gerado no empacotamento (`<arquivo>.svg.<chave>.raster.png`, ver
 *     `prebuildHeavySvgRasters` e `scripts/package-release.js`);
 *  2. o cache em disco (pasta temporária do usuário), chaveado pelo conteúdo;
 *  3. o `resvg` (já empacotado com a extensão), uma vez por conteúdo.
 * Qualquer falha devolve o SVG original: nunca piora o que já funcionava.
 */

/** Muda quando o tamanho/a regra do raster mudar -- invalida PNGs pré-gerados e o cache em disco. */
export const RASTER_FORMAT_VERSION = "r1";
/** Abaixo disto um SVG é um desenho comum, barato de rasterizar a cada escala. Foto vetorizada
 * pequena (ícone) também fica como está: o PNG sairia maior que o SVG. */
const HEAVY_SVG_MIN_BYTES = 192 * 1024;
const VTRACER_MIN_BYTES = 64 * 1024;
const HEAVY_SVG_MIN_PATHS = 400;
const RASTER_MIN_SIDE = 1024;
const RASTER_MAX_SIDE = 2048;

export interface ImageAssetData {
  mime: string;
  base64: string;
}

/** Foto vetorizada: o VTracer se identifica no cabeçalho; sem isso, um SVG grande com centenas de
 * caminhos é tratado do mesmo jeito (mesmo custo por escala no Chromium). */
export function isHeavySvg(text: string): boolean {
  const bytes = Buffer.byteLength(text, "utf8");
  if (bytes >= VTRACER_MIN_BYTES && /Generator:\s*visioncortex VTracer/i.test(text.slice(0, 512))) return true;
  if (bytes < HEAVY_SVG_MIN_BYTES) return false;
  let paths = 0;
  for (let index = text.indexOf("<path"); index >= 0; index = text.indexOf("<path", index + 5)) {
    if (++paths >= HEAVY_SVG_MIN_PATHS) return true;
  }
  return false;
}

function rootSvgTag(text: string): string {
  const start = text.indexOf("<svg");
  if (start < 0) return "";
  const end = text.indexOf(">", start);
  return end < 0 ? "" : text.slice(start, end + 1);
}

function lengthAttribute(tag: string, name: string): number | undefined {
  const match = new RegExp(`\\s${name}\\s*=\\s*["']\\s*([0-9.]+)\\s*(px)?\\s*["']`).exec(tag);
  const value = match ? Number(match[1]) : NaN;
  return Number.isFinite(value) && value > 0 ? value : undefined;
}

/** Tamanho nativo da foto (atributos `width`/`height`, senão o `viewBox`), levado a 1024..2048 px no
 * maior lado: nítido no tamanho em que o símbolo aparece e com folga para zoom. */
export function rasterSizeFor(text: string): { width: number; height: number } {
  const tag = rootSvgTag(text);
  let width = lengthAttribute(tag, "width");
  let height = lengthAttribute(tag, "height");
  if (width === undefined || height === undefined) {
    const viewBox = /\sviewBox\s*=\s*["']\s*[-0-9.]+[\s,]+[-0-9.]+[\s,]+([0-9.]+)[\s,]+([0-9.]+)\s*["']/.exec(tag);
    width = viewBox ? Number(viewBox[1]) : 1024;
    height = viewBox ? Number(viewBox[2]) : 1024;
  }
  const longest = Math.max(width, height, 1);
  const target = Math.min(RASTER_MAX_SIDE, Math.max(RASTER_MIN_SIDE, longest));
  const scale = target / longest;
  return { width: Math.max(1, Math.round(width * scale)), height: Math.max(1, Math.round(height * scale)) };
}

export function rasterKey(svgBytes: Buffer): string {
  return crypto.createHash("sha1").update(RASTER_FORMAT_VERSION).update(svgBytes).digest("hex");
}

/** Nome do PNG pré-gerado no empacotamento, ao lado do SVG (`ld301.svg` -> `ld301.svg.<chave>.raster.png`). */
export function prebuiltRasterPath(svgPath: string, key: string): string {
  return `${svgPath}.${key.slice(0, 16)}.raster.png`;
}

/** Miniatura que a paleta mostra no lugar do SVG pesado (`ld301.svg` -> `ld301.svg.palette.png`). Sem
 * chave de conteúdo: só existe na pasta de empacotamento, sempre montada do zero, e a paleta não pode
 * ler o SVG de 5 MB só para conferir. */
export function prebuiltPaletteIconPath(svgPath: string): string {
  return `${svgPath}.palette.png`;
}

/** O ícone da paleta tem 20 px; 64 px cobre telas em 200-300%. */
const PALETTE_ICON_SIDE = 64;

let rasterCacheDirectory = path.join(os.tmpdir(), `lasecsimul-raster-${RASTER_FORMAT_VERSION}`);

/** A extensão aponta para o `globalStorage` dela na ativação; testes usam uma pasta temporária. */
export function setRasterCacheDirectory(directory: string): void {
  rasterCacheDirectory = directory;
}

const memoryCache = new Map<string, Buffer | null>();
let resvgModule: typeof ResvgModule | null | undefined;

function loadResvg(): typeof ResvgModule | undefined {
  if (resvgModule === undefined) {
    try {
      // eslint-disable-next-line @typescript-eslint/no-var-requires
      resvgModule = require("@resvg/resvg-js") as typeof ResvgModule;
    } catch {
      resvgModule = null;
    }
  }
  return resvgModule ?? undefined;
}

/** Renderiza com o `resvg`. Fontes do sistema só quando há texto (carregá-las custa mais que a foto). */
export function renderSvgToPng(svgText: string, longestSide?: number): Buffer | undefined {
  const resvg = loadResvg();
  if (!resvg) return undefined;
  try {
    const size = rasterSizeFor(svgText);
    const fitTo = size.width >= size.height
      ? { mode: "width" as const, value: longestSide ?? size.width }
      : { mode: "height" as const, value: longestSide ?? size.height };
    const renderer = new resvg.Resvg(svgText, { fitTo, font: { loadSystemFonts: svgText.includes("<text") } });
    return Buffer.from(renderer.render().asPng());
  } catch {
    return undefined;
  }
}

function readCachedRaster(key: string, svgPath: string | undefined): Buffer | undefined {
  const candidates = [
    ...(svgPath ? [prebuiltRasterPath(svgPath, key)] : []),
    path.join(rasterCacheDirectory, `${key}.png`),
  ];
  for (const candidate of candidates) {
    try {
      if (fs.existsSync(candidate)) return fs.readFileSync(candidate);
    } catch {
      // Cache ilegível: segue para o próximo candidato e, por fim, renderiza de novo.
    }
  }
  return undefined;
}

function writeCachedRaster(key: string, png: Buffer): void {
  try {
    fs.mkdirSync(rasterCacheDirectory, { recursive: true });
    const target = path.join(rasterCacheDirectory, `${key}.png`);
    const temporary = `${target}.${process.pid}.tmp`;
    fs.writeFileSync(temporary, png);
    fs.renameSync(temporary, target);
  } catch {
    // Sem cache em disco o resultado continua valendo nesta sessão (cache em memória).
  }
}

/** PNG de um SVG pesado, ou `undefined` se o SVG for leve (fica como está) ou se a conversão falhar. */
export function heavySvgRaster(svgBytes: Buffer, svgPath?: string): Buffer | undefined {
  const text = svgBytes.toString("utf8");
  if (!isHeavySvg(text)) return undefined;
  const key = rasterKey(svgBytes);
  const remembered = memoryCache.get(key);
  if (remembered !== undefined) return remembered ?? undefined;
  let png = readCachedRaster(key, svgPath);
  if (!png) {
    png = renderSvgToPng(text);
    if (png) writeCachedRaster(key, png);
  }
  memoryCache.set(key, png ?? null);
  return png;
}

export function imageMimeForPath(filePath: string): string {
  const ext = path.extname(filePath).toLowerCase();
  if (ext === ".jpg" || ext === ".jpeg") return "image/jpeg";
  if (ext === ".svg") return "image/svg+xml";
  if (ext === ".webp") return "image/webp";
  if (ext === ".gif") return "image/gif";
  return "image/png";
}

/** Lê uma imagem de símbolo para embutir no catálogo: SVG pesado sai como PNG, o resto como está. */
export function readImageAsset(assetPath: string): ImageAssetData {
  const bytes = fs.readFileSync(assetPath);
  const mime = imageMimeForPath(assetPath);
  if (mime === "image/svg+xml") {
    const png = heavySvgRaster(bytes, assetPath);
    if (png) return { mime: "image/png", base64: png.toString("base64") };
  }
  return { mime, base64: bytes.toString("base64") };
}

export function readImageAssetDataUrl(assetPath: string): string {
  const asset = readImageAsset(assetPath);
  return `data:${asset.mime};base64,${asset.base64}`;
}

/** Mesma troca para imagem que já chegou embutida (projeto com a arte copiada para dentro). */
export function rasterizeImageData(mime: string | undefined, base64: string): ImageAssetData | undefined {
  if (mime !== "image/svg+xml" || base64.length < (VTRACER_MIN_BYTES * 4) / 3) return undefined;
  const png = heavySvgRaster(Buffer.from(base64, "base64"));
  return png ? { mime: "image/png", base64: png.toString("base64") } : undefined;
}

const SVG_DATA_URL = /data:image\/svg\+xml;base64,([A-Za-z0-9+/=]+)/g;

export function rasterizeHeavySvgDataUrl(href: string): string {
  if (!href.startsWith("data:image/svg+xml;base64,")) return href;
  const converted = rasterizeImageData("image/svg+xml", href.slice("data:image/svg+xml;base64,".length));
  return converted ? `data:${converted.mime};base64,${converted.base64}` : href;
}

/** Fotos embutidas dentro de um trecho SVG cru (forma `svg` de um símbolo, `symbolSvg` do catálogo). */
export function rasterizeHeavySvgDataUrlsInMarkup(markup: string): string {
  if (markup.length < (VTRACER_MIN_BYTES * 4) / 3 || !markup.includes("data:image/svg+xml;base64,")) return markup;
  return markup.replace(SVG_DATA_URL, (match) => rasterizeHeavySvgDataUrl(match));
}

/** Empacotamento: gera, ao lado de cada SVG pesado das pastas dadas, o PNG que `readImageAsset`
 * procura primeiro -- a instalação não paga a conversão. Devolve os arquivos gerados. */
export function prebuildHeavySvgRasters(directories: readonly string[]): string[] {
  return prebuildForHeavySvgs(directories, (svgPath, bytes) => prebuiltRasterPath(svgPath, rasterKey(bytes)));
}

/** Empacotamento: miniatura da paleta de cada SVG pesado (ver `prebuiltPaletteIconPath`). */
export function prebuildPaletteIcons(directories: readonly string[]): string[] {
  return prebuildForHeavySvgs(directories, prebuiltPaletteIconPath, PALETTE_ICON_SIDE);
}

function prebuildForHeavySvgs(
  directories: readonly string[],
  targetFor: (svgPath: string, bytes: Buffer) => string,
  longestSide?: number,
): string[] {
  const written: string[] = [];
  const visit = (directory: string): void => {
    if (!fs.existsSync(directory)) return;
    for (const entry of fs.readdirSync(directory, { withFileTypes: true })) {
      const full = path.join(directory, entry.name);
      if (entry.isDirectory()) {
        visit(full);
        continue;
      }
      if (!entry.isFile() || path.extname(entry.name).toLowerCase() !== ".svg") continue;
      const bytes = fs.readFileSync(full);
      if (!isHeavySvg(bytes.toString("utf8"))) continue;
      const target = targetFor(full, bytes);
      if (fs.existsSync(target)) continue;
      const png = renderSvgToPng(bytes.toString("utf8"), longestSide);
      if (!png) throw new Error(`não foi possível rasterizar ${full}`);
      fs.writeFileSync(target, png);
      written.push(target);
    }
  };
  for (const directory of directories) visit(directory);
  return written;
}
