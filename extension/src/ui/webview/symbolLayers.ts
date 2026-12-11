/**
 * Desenho por camadas dos símbolos (docs/70, etapa 2).
 *
 * Cada `.component` desenha hoje um `<svg>` inteiro (fotos, padrões, textos, centenas de curvas), e o
 * Chromium refaz a rasterização e o layout dos textos desse SVG a cada passo de zoom. Aqui o corpo de
 * cada símbolo é separado em duas partes:
 *
 *  - **fixa**: tudo o que não mudou durante a simulação. Vira um PNG num `<img>` atrás do `<svg>` (e,
 *    raramente, um segundo por cima), desenhado no degrau de escala do zoom atual. Durante a roda o
 *    navegador só escala esse bitmap; quando o zoom assenta, os símbolos visíveis são redesenhados no
 *    degrau novo, um por vez, fora do gesto;
 *  - **viva**: o que a telemetria mudou (texto de LCD, ponteiro, cor de LED...) e o que recebe mouse ou
 *    teclado. Continua no `<svg>` como antes; os nós fixos ficam lá com `display: none` -- o `<svg>`
 *    continua sendo a fonte da verdade e a camada de interação (pinos, seleção, áreas clicáveis).
 *
 * O que é "vivo" é aprendido: um nó cujo conteúdo muda entre duas atualizações vindas da telemetria
 * passa a ser vivo para sempre (`liveKeys`). Edição do usuário (render normal) não conta.
 *
 * O PNG é guardado pelo CONTEÚDO fixo (+ degrau): componentes iguais (oito fontes do mesmo tipo) e
 * elementos recriados por `render()` reaproveitam o mesmo bitmap sem redesenhar.
 */
import { originalImageUrl } from "./imageUrls.js";

export interface SymbolLayerHost {
  /** Zoom atual do esquemático (`state.viewport.zoom`). */
  zoom(): number;
  /** Retângulo visível do canvas na tela (para priorizar o que está à vista). */
  visibleRect(): DOMRect | undefined;
  /** Gesto em curso (zoom, pan, arrasto): nenhum redesenho de bitmap até ele acabar. */
  busy(): boolean;
}

const RESOURCE_TAGS = new Set([
  "defs", "clippath", "mask", "pattern", "marker", "symbol", "lineargradient", "radialgradient", "filter",
  "style", "title", "desc", "metadata", "script",
]);
const LEAF_TAGS = new Set(["path", "rect", "circle", "ellipse", "line", "polyline", "polygon", "text", "image", "use", "foreignobject"]);
const CONTAINER_TAGS = new Set(["g", "a", "svg", "switch"]);
/** Recebem mouse/teclado ou são alterados direto no DOM por `main.ts`: nunca entram no bitmap. */
const LIVE_SELECTOR = [
  "foreignObject", "a", "[tabindex]", "[data-runtime-surface]", "[data-live]",
  // Toda área de clique (`*-hit-zone`, `*-hit`, interações de viewspec): `main.ts` as acha por classe.
  '[class*="hit-zone"]', '[class*="-hit"]', '[class*="viewspec-interaction-"]',
  ".encoder-hit-zone", ".encoder-indicator", ".encoder-indicator-halo", ".viewspec-hit-zone", ".viewspec-interaction-dragAngular",
  ".serial-toggle-hit-zone", ".meter-channel-input", ".meter-expand-button", ".meter-panel-button", ".toggle-hit-zone",
  ".dc-motor-rotor", ".joystick-hit-zone", ".touch-indicator", ".slider-thumb-hit", ".math-parameter-thumb",
].join(",");
const GEOMETRY_ATTRIBUTES = ["x", "y", "x1", "y1", "x2", "y2", "cx", "cy", "r", "rx", "ry", "width", "height", "d", "points"];
/** Propriedades copiadas do estilo computado para o bitmap (o SVG desenhado como imagem não vê o CSS
 * da Webview nem `var(--...)`). */
const STYLE_PROPERTIES = [
  "fill", "fill-opacity", "fill-rule", "stroke", "stroke-width", "stroke-opacity", "stroke-dasharray", "stroke-dashoffset",
  "stroke-linecap", "stroke-linejoin", "stroke-miterlimit", "opacity", "visibility", "color", "font-family", "font-size",
  "font-weight", "font-style", "font-variant", "letter-spacing", "word-spacing", "text-anchor", "dominant-baseline",
  "alignment-baseline", "baseline-shift", "text-decoration-line", "white-space", "stop-color", "stop-opacity",
  "clip-path", "clip-rule", "mask", "filter", "paint-order", "vector-effect", "shape-rendering", "image-rendering",
  "mix-blend-mode", "marker-start", "marker-mid", "marker-end", "flood-color", "flood-opacity", "lighting-color",
];
const MAX_SIDE = 4096;
const MAX_PIXELS = 8_000_000;
/** PNGs guardados (bytes comprimidos); acima disso os símbolos fora da tela voltam ao SVG. */
const PNG_BYTE_BUDGET = 96 * 1024 * 1024;
/** PNGs sem nenhum componente usando, guardados para quando o mesmo conteúdo voltar. */
const UNUSED_PNG_LIMIT = 96;

interface Leaf {
  element: Element;
  key: string;
  content: string;
  forcedLive: boolean;
}

interface Region { x: number; y: number; width: number; height: number }

/** PNG(s) prontos de um conteúdo fixo num degrau de escala, compartilhados entre `.component`s. */
interface SharedBitmap {
  key: string;
  signature: string;
  scale: number;
  region: Region;
  /** Posição no `.component` (px CSS). */
  placement: Region;
  /** Por índice entre os nós FIXOS (na ordem do documento): true = camada de cima. */
  above: boolean[];
  belowUrl?: string;
  topUrl?: string;
  width: number;
  height: number;
  bytes: number;
  refs: number;
  lastUsed: number;
}

/** O bitmap aplicado a um `.component`. `ready`: imagens decodificadas -- só então os nós fixos saem
 * do SVG (sem um quadro vazio entre um e outro). */
interface Bitmap {
  signature: string;
  scale: number;
  shared: SharedBitmap;
  below?: HTMLImageElement;
  top?: HTMLImageElement;
  ready: boolean;
}

interface Analysis {
  body: SVGGElement;
  leaves: Leaf[];
  live: boolean[];
  signature: string;
}

interface LayerState {
  componentId: string;
  previous?: Map<string, string>;
  liveKeys: Set<string>;
  /** Muda demais (gráfico, traço de osciloscópio): sem camada fixa. */
  fullyLive: boolean;
  /** Sem como desenhar como imagem (referência externa): fica em SVG. */
  unsupported: boolean;
  analysis?: Analysis;
  bitmap?: Bitmap;
}

let host: SymbolLayerHost | undefined;
let enabled = true;
const states = new Map<HTMLElement, LayerState>();
const queue = new Set<HTMLElement>();
let pumpTimer: ReturnType<typeof setTimeout> | undefined;
let snapshotInFlight = false;
const sharedBitmaps = new Map<string, SharedBitmap>();
const stats = { snapshots: 0, snapshotMs: 0, failures: 0, applied: 0, reused: 0 };

export function configureSymbolLayers(next: SymbolLayerHost): void {
  host = next;
}

export function symbolLayersEnabled(): boolean {
  return enabled;
}

/** Liga/desliga (bancada de medição, diagnóstico). Desligar volta todo símbolo ao SVG inteiro. */
export function setSymbolLayersEnabled(next: boolean): void {
  if (enabled === next) return;
  enabled = next;
  if (!enabled) {
    for (const [el, state] of states) dropBitmap(el, state);
    states.clear();
    queue.clear();
    for (const entry of [...sharedBitmaps.values()]) revokeShared(entry);
  }
}

export function symbolLayerStats(): { layered: number; fullyLive: number; pixels: number; pngBytes: number; shared: number; snapshots: number; snapshotMs: number; reused: number; failures: number; pending: number } {
  let layered = 0;
  let fullyLive = 0;
  for (const state of states.values()) {
    if (state.bitmap) layered += 1;
    if (state.fullyLive) fullyLive += 1;
  }
  let pixels = 0;
  let pngBytes = 0;
  for (const entry of sharedBitmaps.values()) {
    pixels += entry.width * entry.height * ((entry.belowUrl ? 1 : 0) + (entry.topUrl ? 1 : 0));
    pngBytes += entry.bytes;
  }
  return {
    layered, fullyLive, pixels, pngBytes, shared: sharedBitmaps.size, snapshots: stats.snapshots, snapshotMs: Math.round(stats.snapshotMs),
    reused: stats.reused, failures: stats.failures, pending: queue.size + (snapshotInFlight ? 1 : 0),
  };
}

function tagOf(element: Element): string {
  return element.localName.toLowerCase();
}

function openTag(element: Element): string {
  let out = `<${element.localName}`;
  for (const attribute of Array.from(element.attributes)) out += ` ${attribute.name}="${attribute.value}"`;
  return `${out}>`;
}

/** Nós desenháveis do corpo, na ordem de pintura. `key` identifica o "lugar" do nó entre atualizações
 * (geometria, sem conteúdo nem `transform`), `content` tudo o que muda a pintura dele. */
function collectLeaves(body: SVGGElement, withContent = true): Leaf[] {
  const leaves: Leaf[] = [];
  const seen = new Map<string, number>();
  const walk = (parent: Element, pathKey: string, ancestry: string, forced: boolean): void => {
    let textIndex = 0;
    for (const child of Array.from(parent.children)) {
      const tag = tagOf(child);
      if (RESOURCE_TAGS.has(tag)) continue;
      const childForced = forced || child.matches(LIVE_SELECTOR);
      if (CONTAINER_TAGS.has(tag) && !childForced) {
        const id = child.getAttribute("class") ?? "";
        walk(child, `${pathKey}/${tag}.${id}`, withContent ? ancestry + openTag(child) : "", false);
        continue;
      }
      let geometry: string;
      if (tag === "text") {
        geometry = `#${textIndex}`;
        textIndex += 1;
      } else {
        geometry = GEOMETRY_ATTRIBUTES.map((name) => child.getAttribute(name) ?? "").join(",");
      }
      const base = `${pathKey}/${tag}.${child.getAttribute("class") ?? ""}[${geometry}]`;
      const occurrence = seen.get(base) ?? 0;
      seen.set(base, occurrence + 1);
      leaves.push({
        element: child,
        key: `${base}#${occurrence}`,
        content: withContent ? ancestry + child.outerHTML : "",
        forcedLive: childForced || !LEAF_TAGS.has(tag),
      });
    }
  };
  walk(body, "", "", false);
  return leaves;
}

function worthLayering(body: SVGGElement, leaves: readonly Leaf[]): boolean {
  if (leaves.length >= 12) return true;
  if (body.querySelector("image, pattern")) return true;
  // Um texto SVG já vale: cada um é refeito (layout) a cada passo de zoom -- túneis, rótulos.
  return leaves.some((leaf) => tagOf(leaf.element) === "text");
}

/** Degraus de 2^(1/8) (~9%), arredondando para o mais próximo: o bitmap fica no máximo ~4% fora da
 * escala da tela (reduzir 15-40%, como em degraus de √2, deixava fios e textos visivelmente macios),
 * e um ajuste mínimo de zoom não redesenha nada. */
function scaleBucket(scale: number): number {
  const steps = Math.round(Math.log2(Math.max(scale, 0.0625)) * 8);
  return Math.pow(2, steps / 8);
}

function desiredScale(): number {
  const zoom = host?.zoom() ?? 1;
  return scaleBucket(Math.max(0.05, zoom) * (window.devicePixelRatio || 1));
}

function isVisible(el: HTMLElement): boolean {
  const view = host?.visibleRect();
  if (!view) return true;
  const rect = el.getBoundingClientRect();
  const marginX = view.width * 0.25;
  const marginY = view.height * 0.25;
  return rect.right >= view.left - marginX && rect.left <= view.right + marginX && rect.bottom >= view.top - marginY && rect.top <= view.bottom + marginY;
}

function symbolParts(el: HTMLElement): { svg: SVGSVGElement; body: SVGGElement } | undefined {
  const svg = el.querySelector<SVGSVGElement>(":scope > svg.component__symbol");
  const body = svg?.querySelector<SVGGElement>(":scope > g.component__symbol-body");
  return svg && body ? { svg, body } : undefined;
}

function sharedKey(signature: string, scale: number): string {
  return `${scale}\u0003${signature}`;
}

/** O degrau pedido ou, enquanto ele não sai, qualquer outro do mesmo conteúdo. */
function findShared(signature: string, scale: number): SharedBitmap | undefined {
  const exact = sharedBitmaps.get(sharedKey(signature, scale));
  if (exact) return exact;
  let best: SharedBitmap | undefined;
  for (const entry of sharedBitmaps.values()) {
    if (entry.signature !== signature) continue;
    if (!best || Math.abs(Math.log(entry.scale / scale)) < Math.abs(Math.log(best.scale / scale))) best = entry;
  }
  return best;
}

function revokeShared(entry: SharedBitmap): void {
  if (entry.belowUrl) URL.revokeObjectURL(entry.belowUrl);
  if (entry.topUrl) URL.revokeObjectURL(entry.topUrl);
  sharedBitmaps.delete(entry.key);
}

/** PNGs que ninguém usa: guarda os mais recentes (o mesmo conteúdo costuma voltar). */
function trimSharedBitmaps(): void {
  const unused = [...sharedBitmaps.values()].filter((entry) => entry.refs <= 0).sort((a, b) => b.lastUsed - a.lastUsed);
  for (const entry of unused.slice(UNUSED_PNG_LIMIT)) revokeShared(entry);
}

/** Tira as imagens do `.component` (o PNG fica guardado). Os nós fixos voltam ao SVG. */
function releaseBitmap(el: HTMLElement | undefined, state: LayerState): void {
  const bitmap = state.bitmap;
  if (!bitmap) return;
  bitmap.below?.remove();
  bitmap.top?.remove();
  bitmap.shared.refs -= 1;
  bitmap.shared.lastUsed = performance.now();
  state.bitmap = undefined;
  el?.querySelectorAll("[data-layer-static]").forEach((node) => node.removeAttribute("data-layer-static"));
  trimSharedBitmaps();
}

function dropBitmap(el: HTMLElement, state: LayerState): void {
  releaseBitmap(el, state);
}

function layerImage(url: string, entry: SharedBitmap): HTMLImageElement {
  const image = new Image(entry.width, entry.height);
  image.className = "component__static-layer";
  image.alt = "";
  image.draggable = false;
  image.decoding = "sync";
  image.setAttribute("aria-hidden", "true");
  image.style.left = `${entry.placement.x}px`;
  image.style.top = `${entry.placement.y}px`;
  image.style.width = `${entry.placement.width}px`;
  image.style.height = `${entry.placement.height}px`;
  image.src = url;
  return image;
}

/** Põe o PNG compartilhado no `.component`. Os nós fixos saem do SVG quando as imagens estão
 * decodificadas -- até lá o SVG inteiro continua por cima, idêntico. */
function attachBitmap(el: HTMLElement, state: LayerState, analysis: Analysis, entry: SharedBitmap): void {
  const parts = symbolParts(el);
  if (!parts) return;
  releaseBitmap(el, state);
  const below = entry.belowUrl ? layerImage(entry.belowUrl, entry) : undefined;
  const top = entry.topUrl ? layerImage(entry.topUrl, entry) : undefined;
  if (below) el.insertBefore(below, parts.svg);
  if (top) parts.svg.after(top);
  entry.refs += 1;
  entry.lastUsed = performance.now();
  const bitmap: Bitmap = { signature: analysis.signature, scale: entry.scale, shared: entry, below, top, ready: false };
  state.bitmap = bitmap;
  const decodes = [below, top].filter((image): image is HTMLImageElement => Boolean(image)).map((image) => image.decode().catch(() => undefined));
  void Promise.all(decodes).then(() => {
    if (state.bitmap !== bitmap) return;
    bitmap.ready = true;
    // O símbolo pode ter sido remontado (telemetria) enquanto decodificava: vale a análise atual.
    if (state.analysis?.signature === bitmap.signature && symbolParts(el)?.body === state.analysis.body) hideStaticLeaves(state.analysis);
  });
}

/** Esconde no `<svg>` os nós que o bitmap já desenha. */
function hideStaticLeaves(analysis: Analysis): void {
  analysis.leaves.forEach((leaf, index) => {
    if (!analysis.live[index]) leaf.element.setAttribute("data-layer-static", "");
  });
}

/**
 * Chamado por `updateComponentElement` depois de montar o `<svg>` do símbolo. `frameKey`: o que fora do
 * corpo muda a pintura dele (classes do componente, caixa, transform). `fromTelemetry`: atualização
 * vinda da simulação -- só ela ensina o que é vivo.
 */
export function layerComponentSymbol(el: HTMLElement, componentId: string, frameKey: string, fromTelemetry: boolean): void {
  if (!enabled || !host) return;
  const parts = symbolParts(el);
  let state = states.get(el);
  if (!parts) {
    if (state) { releaseBitmap(el, state); states.delete(el); }
    return;
  }
  if (!state || state.componentId !== componentId) {
    if (state) dropBitmap(el, state);
    state = { componentId, liveKeys: new Set(), fullyLive: false, unsupported: false };
    states.set(el, state);
  }
  if (state.fullyLive || state.unsupported) {
    releaseBitmap(el, state);
    return;
  }
  const leaves = collectLeaves(parts.body);
  if (!worthLayering(parts.body, leaves)) {
    releaseBitmap(el, state);
    state.analysis = undefined;
    return;
  }
  const current = new Map<string, string>();
  for (const leaf of leaves) current.set(leaf.key, leaf.content);
  if (fromTelemetry && state.previous) {
    for (const [key, content] of current) if (state.previous.get(key) !== content) state.liveKeys.add(key);
    for (const key of state.previous.keys()) if (!current.has(key)) state.liveKeys.add(key);
    if (state.liveKeys.size > Math.max(48, leaves.length * 0.6)) {
      state.fullyLive = true;
      state.previous = undefined;
      state.analysis = undefined;
      releaseBitmap(el, state);
      return;
    }
  }
  state.previous = current;
  const live = leaves.map((leaf) => leaf.forcedLive || state!.liveKeys.has(leaf.key));
  let signature = `${frameKey}\u0002`;
  leaves.forEach((leaf, index) => { signature += live[index] ? "\u0001L" : `\u0001${leaf.content}`; });
  const analysis: Analysis = { body: parts.body, leaves, live, signature };
  state.analysis = analysis;
  const scale = desiredScale();
  if (state.bitmap && state.bitmap.signature === signature) {
    if (state.bitmap.ready) hideStaticLeaves(analysis);
    stats.applied += 1;
    if (state.bitmap.scale !== scale && isVisible(el)) enqueue(el);
    return;
  }
  // Bitmap de outro conteúdo: sai já (mostraria desenho velho). Se o mesmo conteúdo já tem PNG
  // (componente igual, elemento recriado), entra na hora; senão o SVG inteiro fica até o novo.
  releaseBitmap(el, state);
  const known = findShared(signature, scale);
  if (known) {
    stats.reused += 1;
    attachBitmap(el, state, analysis, known);
    if (known.scale !== scale && isVisible(el)) enqueue(el);
    return;
  }
  enqueue(el);
}

function enqueue(el: HTMLElement): void {
  queue.add(el);
  schedulePump(60);
}

function schedulePump(delayMs: number): void {
  if (pumpTimer !== undefined) return;
  pumpTimer = setTimeout(() => {
    pumpTimer = undefined;
    void pump();
  }, delayMs);
}

/** Um símbolo por vez, sempre fora de gesto; os visíveis primeiro. */
async function pump(): Promise<void> {
  if (snapshotInFlight || queue.size === 0) return;
  if (!enabled || host?.busy()) {
    schedulePump(150);
    return;
  }
  let next: HTMLElement | undefined;
  for (const el of queue) {
    if (!el.isConnected || !states.has(el)) { queue.delete(el); continue; }
    if (isVisible(el)) { next = el; break; }
    next ??= el;
  }
  if (!next) return;
  queue.delete(next);
  snapshotInFlight = true;
  try {
    await snapshot(next);
  } finally {
    snapshotInFlight = false;
  }
  if (queue.size > 0) schedulePump(0);
}

/** Retângulo (unidades do `viewBox`) que cobre o desenho fixo -- o `<svg>` tem `overflow: visible`, e
 * há símbolo que desenha fora da própria caixa. */
function staticRegion(svg: SVGSVGElement, analysis: Analysis): Region {
  const box = svg.viewBox.baseVal;
  const frame = svg.getBoundingClientRect();
  let minX = box.x;
  let minY = box.y;
  let maxX = box.x + box.width;
  let maxY = box.y + box.height;
  if (frame.width > 0 && frame.height > 0 && box.width > 0 && box.height > 0) {
    const sx = box.width / frame.width;
    const sy = box.height / frame.height;
    analysis.leaves.forEach((leaf, index) => {
      if (analysis.live[index]) return;
      const rect = leaf.element.getBoundingClientRect();
      if (rect.width === 0 && rect.height === 0) return;
      minX = Math.min(minX, box.x + (rect.left - frame.left) * sx);
      minY = Math.min(minY, box.y + (rect.top - frame.top) * sy);
      maxX = Math.max(maxX, box.x + (rect.right - frame.left) * sx);
      maxY = Math.max(maxY, box.y + (rect.bottom - frame.top) * sy);
    });
  }
  // Traço e sombra ficam fora da caixa geométrica; e nada muito longe da caixa do componente.
  const pad = Math.max(2, Math.max(box.width, box.height) * 0.02);
  minX = Math.max(minX - pad, box.x - box.width * 0.5);
  minY = Math.max(minY - pad, box.y - box.height * 0.5);
  maxX = Math.min(maxX + pad, box.x + box.width * 1.5);
  maxY = Math.min(maxY + pad, box.y + box.height * 1.5);
  return { x: minX, y: minY, width: maxX - minX, height: maxY - minY };
}

/** Nós fixos que vêm DEPOIS de um vivo e o cobrem vão para a camada de cima (ordem de pintura). */
function staticAboveFlags(analysis: Analysis): boolean[] {
  const above: boolean[] = [];
  let liveUnion: DOMRect | undefined;
  analysis.leaves.forEach((leaf, index) => {
    if (analysis.live[index]) {
      const rect = leaf.element.getBoundingClientRect();
      if (rect.width > 0 || rect.height > 0) {
        liveUnion = liveUnion
          ? new DOMRect(Math.min(liveUnion.left, rect.left), Math.min(liveUnion.top, rect.top),
            Math.max(liveUnion.right, rect.right) - Math.min(liveUnion.left, rect.left),
            Math.max(liveUnion.bottom, rect.bottom) - Math.min(liveUnion.top, rect.top))
          : rect;
      } else {
        // Nó vivo escondido agora (estado que some e volta): sem caixa, vale o corpo inteiro.
        liveUnion = analysis.body.getBoundingClientRect();
      }
      return;
    }
    if (!liveUnion) { above.push(false); return; }
    const rect = leaf.element.getBoundingClientRect();
    const pad = 2;
    above.push(rect.right + pad >= liveUnion.left && rect.left - pad <= liveUnion.right && rect.bottom + pad >= liveUnion.top && rect.top - pad <= liveUnion.bottom);
  });
  return above;
}

/** Copia o estilo computado para o clone: no corpo inteiro (herança) e em todo nó com classe ou
 * `style` -- o resto já carrega tudo nos próprios atributos de apresentação. */
function inlineComputedStyles(source: Element, clone: Element, isRoot: boolean): void {
  if (isRoot || source.hasAttribute("class") || source.hasAttribute("style")) {
    const computed = getComputedStyle(source);
    const target = clone as SVGElement;
    for (const property of STYLE_PROPERTIES) {
      const value = computed.getPropertyValue(property);
      if (value) target.style.setProperty(property, value);
    }
    if (!source.hasAttribute("data-layer-static") && computed.display === "none") target.style.setProperty("display", "none");
  }
  const sourceChildren = source.children;
  const cloneChildren = clone.children;
  for (let index = 0; index < sourceChildren.length && index < cloneChildren.length; index += 1) {
    inlineComputedStyles(sourceChildren[index]!, cloneChildren[index]!, false);
  }
}

const HREF_ATTRIBUTES = ["href", "xlink:href"];

/** Imagens `blob:` (ver imageUrls.ts) voltam a `data:`: um SVG desenhado como imagem não carrega `blob:`. */
function restoreImageUrls(root: Element): boolean {
  let ok = true;
  root.querySelectorAll("image, feImage").forEach((image) => {
    for (const name of HREF_ATTRIBUTES) {
      const value = image.getAttribute(name);
      if (!value || !value.startsWith("blob:")) continue;
      const original = originalImageUrl(value);
      if (original.startsWith("blob:")) ok = false;
      else image.setAttribute(name, original);
    }
  });
  return ok;
}

/** `url(#id)`/`href="#id"` apontando para fora do corpo (definições globais da página) vão junto. */
function externalDefinitions(root: Element): string {
  const ids = new Set<string>();
  const local = new Set<string>();
  root.querySelectorAll("[id]").forEach((node) => local.add(node.id));
  const scan = (text: string | null): void => {
    if (!text) return;
    for (const match of text.matchAll(/url\(\s*["']?#([^"')\s]+)["']?\s*\)/g)) ids.add(match[1]!);
  };
  const nodes = [root, ...Array.from(root.querySelectorAll("*"))];
  for (const node of nodes) {
    for (const attribute of Array.from(node.attributes)) {
      scan(attribute.value);
      if ((attribute.name === "href" || attribute.name === "xlink:href") && attribute.value.startsWith("#")) ids.add(attribute.value.slice(1));
    }
  }
  let defs = "";
  for (const id of ids) {
    if (local.has(id)) continue;
    const definition = document.getElementById(id);
    if (definition) defs += new XMLSerializer().serializeToString(definition);
  }
  return defs ? `<defs>${defs}</defs>` : "";
}

/**
 * SVG -> PNG (`blob:`), exibido num `<img>`. Um `<canvas>` na página seria mais direto, mas o Chromium
 * compõe cada canvas numa camada própria: o esquemático inteiro perdia a suavização de subpixel do
 * texto e ficava levemente borrado (medido em 2026-12-10). Um `<img>` é pintado como as fotos em PNG,
 * junto do resto.
 */
async function rasterizeToPng(svgText: string, width: number, height: number): Promise<{ url: string; bytes: number } | undefined> {
  const source = URL.createObjectURL(new Blob([svgText], { type: "image/svg+xml" }));
  try {
    const image = new Image();
    image.src = source;
    await image.decode();
    const canvas = document.createElement("canvas");
    canvas.width = width;
    canvas.height = height;
    const context = canvas.getContext("2d");
    if (!context) return undefined;
    context.drawImage(image, 0, 0, width, height);
    const blob = await new Promise<Blob | null>((resolve) => canvas.toBlob(resolve, "image/png"));
    return blob ? { url: URL.createObjectURL(blob), bytes: blob.size } : undefined;
  } catch {
    return undefined;
  } finally {
    URL.revokeObjectURL(source);
  }
}

async function snapshot(el: HTMLElement): Promise<void> {
  const state = states.get(el);
  const analysis = state?.analysis;
  const parts = symbolParts(el);
  if (!state || !analysis || !parts || parts.body !== analysis.body || state.fullyLive || state.unsupported) return;
  const scale = desiredScale();
  if (state.bitmap && state.bitmap.signature === analysis.signature && state.bitmap.scale === scale) return;
  const ready = sharedBitmaps.get(sharedKey(analysis.signature, scale));
  if (ready) {
    // Outro componente igual já desenhou este degrau enquanto este esperava na fila.
    attachBitmap(el, state, analysis, ready);
    stats.reused += 1;
    return;
  }
  const started = performance.now();
  // Região e camadas: medidas com o SVG inteiro visível (sem bitmap aplicado) ou herdadas de um PNG
  // do mesmo conteúdo em outro degrau.
  const reuse = findShared(analysis.signature, scale);
  const region = reuse?.region ?? staticRegion(parts.svg, analysis);
  const above = reuse?.above ?? staticAboveFlags(analysis);
  let effectiveScale = scale;
  effectiveScale = Math.min(effectiveScale, MAX_SIDE / region.width, MAX_SIDE / region.height, Math.sqrt(MAX_PIXELS / (region.width * region.height)));
  if (effectiveScale < scale * 0.7) {
    // Zoom muito alto para este símbolo: o SVG inteiro fica mais nítido (e só ele está à vista).
    dropBitmap(el, state);
    return;
  }
  const width = Math.max(1, Math.ceil(region.width * effectiveScale));
  const height = Math.max(1, Math.ceil(region.height * effectiveScale));

  const styled = parts.body.cloneNode(true) as SVGGElement;
  inlineComputedStyles(parts.body, styled, true);
  const cloneLeaves = collectLeaves(styled, false);
  if (cloneLeaves.length !== analysis.leaves.length) return;
  cloneLeaves.forEach((leaf, index) => leaf.element.setAttribute("data-li", String(index)));
  if (!restoreImageUrls(styled)) {
    state.unsupported = true;
    dropBitmap(el, state);
    return;
  }
  const extraDefs = externalDefinitions(styled);
  const box = parts.svg.viewBox.baseVal;
  const staticIndexOf = new Map<number, number>();
  let staticCount = 0;
  analysis.live.forEach((isLive, index) => { if (!isLive) staticIndexOf.set(index, staticCount++); });
  const layerDocument = (wantAbove: boolean): string | undefined => {
    const copy = styled.cloneNode(true) as SVGGElement;
    let kept = 0;
    copy.querySelectorAll("[data-li]").forEach((node) => {
      const index = Number(node.getAttribute("data-li"));
      const staticIndex = staticIndexOf.get(index);
      if (staticIndex === undefined || Boolean(above[staticIndex]) !== wantAbove) node.remove();
      else { node.removeAttribute("data-li"); node.removeAttribute("data-layer-static"); kept += 1; }
    });
    if (kept === 0) return undefined;
    copy.querySelectorAll("[data-layer-static]").forEach((node) => node.removeAttribute("data-layer-static"));
    const markup = new XMLSerializer().serializeToString(copy);
    return `<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="${width}" height="${height}" ` +
      `viewBox="${region.x} ${region.y} ${region.width} ${region.height}" preserveAspectRatio="none">${extraDefs}${markup}</svg>`;
  };
  // Posição do bitmap no `.component`: 1 unidade do `viewBox` = 1 px CSS (a caixa do `div` é o `viewBox`).
  const placement: Region = { x: region.x - box.x, y: region.y - box.y, width: region.width, height: region.height };
  const belowDocument = layerDocument(false);
  const topDocument = layerDocument(true);
  const [below, top] = await Promise.all([
    belowDocument ? rasterizeToPng(belowDocument, width, height) : Promise.resolve(undefined),
    topDocument ? rasterizeToPng(topDocument, width, height) : Promise.resolve(undefined),
  ]);
  if ((belowDocument && !below) || (topDocument && !top)) {
    if (below) URL.revokeObjectURL(below.url);
    if (top) URL.revokeObjectURL(top.url);
    stats.failures += 1;
    state.unsupported = true;
    dropBitmap(el, state);
    return;
  }
  const entry: SharedBitmap = {
    key: sharedKey(analysis.signature, scale), signature: analysis.signature, scale, region, placement, above,
    belowUrl: below?.url, topUrl: top?.url, width, height, bytes: (below?.bytes ?? 0) + (top?.bytes ?? 0), refs: 0, lastUsed: performance.now(),
  };
  const previous = sharedBitmaps.get(entry.key);
  if (previous && previous.refs <= 0) revokeShared(previous);
  sharedBitmaps.set(entry.key, entry);
  stats.snapshots += 1;
  stats.snapshotMs += performance.now() - started;
  // O símbolo mudou enquanto o bitmap era desenhado: o PNG fica guardado e o atual volta para a fila.
  if (!el.isConnected || states.get(el) !== state || state.analysis?.signature !== analysis.signature || !symbolParts(el)) {
    if (el.isConnected && states.get(el) === state) enqueue(el);
    trimSharedBitmaps();
    return;
  }
  attachBitmap(el, state, state.analysis, entry);
  // Componentes iguais à espera do mesmo conteúdo usam este PNG já.
  for (const [other, otherState] of states) {
    if (other === el || !queue.has(other) || otherState.analysis?.signature !== analysis.signature) continue;
    if (otherState.bitmap?.shared === entry) continue;
    queue.delete(other);
    attachBitmap(other, otherState, otherState.analysis, entry);
    stats.reused += 1;
  }
  enforceByteBudget();
}

/** Componentes que saíram da página: devolvem o PNG ao cache. */
function pruneDisconnected(): void {
  for (const [el, state] of states) {
    if (el.isConnected) continue;
    releaseBitmap(undefined, state);
    states.delete(el);
    queue.delete(el);
  }
}

/** Muitos PNGs grandes guardados (zoom alto, depois de passear pelo esquema): primeiro saem os sem
 * uso, depois os de símbolos fora da tela, que voltam ao SVG (fora da tela ele não custa nada) e
 * viram bitmap de novo quando aparecerem. */
function enforceByteBudget(): void {
  pruneDisconnected();
  let total = 0;
  for (const entry of sharedBitmaps.values()) total += entry.bytes;
  if (total <= PNG_BYTE_BUDGET) return;
  for (const entry of [...sharedBitmaps.values()].filter((item) => item.refs <= 0).sort((a, b) => a.lastUsed - b.lastUsed)) {
    if (total <= PNG_BYTE_BUDGET) return;
    total -= entry.bytes;
    revokeShared(entry);
  }
  const offscreen = [...states].filter(([el, state]) => state.bitmap && !isVisible(el))
    .sort((a, b) => (b[1].bitmap?.shared.bytes ?? 0) - (a[1].bitmap?.shared.bytes ?? 0));
  for (const [el, state] of offscreen) {
    if (total <= PNG_BYTE_BUDGET) return;
    const entry = state.bitmap!.shared;
    releaseBitmap(el, state);
    if (entry.refs <= 0) { total -= entry.bytes; revokeShared(entry); }
  }
}

/** Zoom ou pan assentou: símbolos à vista com bitmap de outro degrau (ou sem bitmap) são redesenhados. */
export function refreshSymbolLayersAfterViewportChange(): void {
  if (!enabled) return;
  const scale = desiredScale();
  pruneDisconnected();
  for (const [el, state] of states) {
    if (!state.analysis || state.fullyLive || state.unsupported) continue;
    if (state.bitmap?.signature === state.analysis.signature && state.bitmap.scale === scale) continue;
    if (isVisible(el)) queue.add(el);
  }
  if (queue.size > 0) schedulePump(0);
}

/** Tema trocado (cores e fontes vêm do CSS): todo bitmap é refeito. */
export function invalidateAllSymbolLayers(): void {
  for (const [el, state] of states) {
    dropBitmap(el, state);
    if (state.analysis && el.isConnected) queue.add(el);
  }
  // O PNG guardado leva as cores do tema antigo (o conteúdo é o mesmo, o estilo computado não).
  for (const entry of [...sharedBitmaps.values()]) revokeShared(entry);
  if (queue.size > 0) schedulePump(60);
}
