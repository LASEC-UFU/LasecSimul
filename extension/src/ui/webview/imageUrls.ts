/**
 * Imagens grandes dos símbolos (foto do LD301, do CLP, fundo de placa...) chegam do Host como
 * `data:` URL de centenas de KB. Cada atualização de um símbolo monta o SVG dele como texto e o joga
 * no `innerHTML`: com a simulação rodando, isso copiava e reprocessava a foto inteira a cada pacote de
 * telemetria. Aqui cada `data:` URL grande vira, uma vez, um `blob:` URL curto -- o texto do símbolo
 * fica pequeno e o navegador decodifica a imagem uma vez só (cache por URL). Ver docs/70.
 *
 * Só no navegador: em Node (testes de `componentSymbols`) as funções devolvem a entrada intacta.
 */

const MIN_COMPACT_LENGTH = 16 * 1024;
const blobUrlByDataUrl = new Map<string, string>();
const dataUrlByBlobUrl = new Map<string, string>();
const compactMarkupBySource = new Map<string, string>();

function browserBlobsAvailable(): boolean {
  return typeof (globalThis as { document?: unknown }).document !== "undefined" && typeof Blob !== "undefined" && typeof URL !== "undefined" && typeof URL.createObjectURL === "function";
}

function dataUrlToBlob(dataUrl: string): Blob | undefined {
  const comma = dataUrl.indexOf(",");
  if (comma < 0) return undefined;
  const header = dataUrl.slice(5, comma);
  const mime = header.split(";")[0] || "application/octet-stream";
  const payload = dataUrl.slice(comma + 1);
  if (header.endsWith(";base64")) {
    const binary = atob(payload);
    const bytes = new Uint8Array(binary.length);
    for (let index = 0; index < binary.length; index += 1) bytes[index] = binary.charCodeAt(index);
    return new Blob([bytes], { type: mime });
  }
  return new Blob([decodeURIComponent(payload)], { type: mime });
}

/** `data:` URL grande -> `blob:` URL (o mesmo para o mesmo conteúdo). Pequena ou fora do navegador: igual. */
export function compactImageUrl(url: string): string {
  if (url.length < MIN_COMPACT_LENGTH || !url.startsWith("data:image/") || !browserBlobsAvailable()) return url;
  const known = blobUrlByDataUrl.get(url);
  if (known) return known;
  try {
    const blob = dataUrlToBlob(url);
    if (!blob) return url;
    const blobUrl = URL.createObjectURL(blob);
    blobUrlByDataUrl.set(url, blobUrl);
    dataUrlByBlobUrl.set(blobUrl, url);
    return blobUrl;
  } catch {
    return url;
  }
}

/** Mesma troca para `mime` + base64 soltos (fundo de package, `graphics.image`). */
export function compactImageData(mime: string, base64: string): string {
  return compactImageUrl(`data:${mime};base64,${base64}`);
}

/** Troca as `data:` URLs grandes dentro de um trecho SVG pronto (forma `svg`, `symbolSvg`). */
export function compactImageUrlsInMarkup(markup: string): string {
  if (markup.length < MIN_COMPACT_LENGTH || !markup.includes("data:image/") || !browserBlobsAvailable()) return markup;
  const known = compactMarkupBySource.get(markup);
  if (known !== undefined) return known;
  const compact = markup.replace(/(href\s*=\s*["'])(data:image\/[^"']+)(["'])/g,
    (_match, open: string, url: string, close: string) => `${open}${compactImageUrl(url)}${close}`);
  compactMarkupBySource.set(markup, compact);
  return compact;
}

/** Uma imagem SVG desenhada num `canvas` (camada estática, `symbolLayers.ts`) não carrega `blob:`:
 * devolve a `data:` URL original de um `blob:` criado aqui. */
export function originalImageUrl(url: string): string {
  return dataUrlByBlobUrl.get(url) ?? url;
}
