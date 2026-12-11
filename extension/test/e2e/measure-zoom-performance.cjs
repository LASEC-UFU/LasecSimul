// Mede o zoom do esquemático (roda do mouse) no VS Code real -- com a simulação parada e rodando -- e
// separa onde o tempo vai (script, estilo, layout, pintura, rasterização, composição) a partir de um
// trace do Chromium. Também mede o custo da simulação SEM gesto nenhum ("ocioso"), que é o pano de
// fundo contra o qual o zoom disputa a thread principal.
//
//   node test/e2e/measure-zoom-performance.cjs <rótulo> --fixture=<.lsproj> [--gpu=off|hardware|warp]
//        [--variants=baseline,willChange,noTelemetry,both] [--run-seconds=15] [--no-run] [--keep-trace]
//
// `--gpu=warp` reproduz o que o VS Code faz numa sessão RDP sem placa de vídeo (bancadas do
// laboratório): D3D11 por software. Variantes são experimentos injetados na página, sem mudar o
// código: `willChange` promove `.canvas-content` a camada própria (o compositor escala a imagem já
// rasterizada) e `noTelemetry` descarta as mensagens de telemetria durante o gesto (o que um
// "congelar atualizações durante o zoom" faria). Grava test/e2e/artifacts/zoom-performance/<rótulo>/.
// A entrada é por CDP (não toma o mouse do usuário), mas a janela de teste aparece na sessão.
const fs = require("fs");
const path = require("path");
const { execFileSync } = require("child_process");
const { launch, sleep } = require("./wire-lab.cjs");

const argv = process.argv.slice(2);
const label = argv.find((arg) => !arg.startsWith("--")) || "run";
const option = (name, fallback) => {
  const found = argv.find((arg) => arg.startsWith(`--${name}=`));
  return found ? found.slice(name.length + 3) : fallback;
};
const flag = (name) => argv.includes(`--${name}`);
const fixture = path.resolve(option("fixture", ""));
if (!fs.existsSync(fixture)) throw new Error(`--fixture não encontrado: ${fixture}`);
const gpuMode = option("gpu", "off");
const variants = option("variants", "baseline,willChange,noTelemetry,both").split(",").filter(Boolean);
const runSeconds = Number(option("run-seconds", "15"));
const shouldRun = !flag("no-run");
const keepTrace = flag("keep-trace");
// `--cpus=N` prende o VS Code de teste (e o que ele abrir depois) em N núcleos físicos distintos --
// aproximação de um notebook antigo. Os filhos herdam a afinidade do processo pai no Windows.
const cpus = Number(option("cpus", "0"));
// `--gesture=bursts`: rajadas curtas de roda com pausas de 450 ms entre elas -- o jeito comum de dar
// zoom, e o que dispara a gravação do enquadramento a cada pausa (custo que o gesto contínuo esconde).
const gestureKind = option("gesture", "continuous");
const outDir = path.resolve(__dirname, "artifacts/zoom-performance", label);
fs.mkdirSync(outDir, { recursive: true });

const TELEMETRY_TYPES = [
  "componentReadout", "componentVisualState", "wireVoltages", "boardOverlayReadouts", "instrumentHistory",
  "plantSeries", "plantParameters", "screenStates", "simulationRate", "mcuRealTimeRatio",
];
const TRACE_CATEGORIES = [
  "devtools.timeline", "disabled-by-default-devtools.timeline", "disabled-by-default-devtools.timeline.frame",
  "toplevel", "blink.user_timing", "cc", "viz", "gpu", "benchmark", "input", "latencyInfo",
  ...(process.env.ZOOMLAB_EXTRA_CATEGORIES || "").split(",").filter(Boolean),
];
const WILL_CHANGE = ".canvas-content { will-change: transform !important; }";
/** Cada variante: CSS injetado e quais tipos de mensagem do Host são descartados durante a medição. */
const VARIANTS = {
  baseline: { css: "", block: [] },
  willChange: { css: WILL_CHANGE, block: [] },
  noTelemetry: { css: "", block: TELEMETRY_TYPES },
  both: { css: WILL_CHANGE, block: TELEMETRY_TYPES },
  // Custo isolado de cada fonte de redesenho.
  noWireColors: { css: "", block: ["wireVoltages"] },
  noBoardOverlay: { css: "", block: ["boardOverlayReadouts"] },
  noReadouts: { css: "", block: ["componentReadout"] },
  noVisualState: { css: "", block: ["componentVisualState", "instrumentHistory"] },
  // Diagnóstico de rasterização: esconde um tipo de conteúdo por vez para ver quanto ele custa.
  hideText: { css: ".canvas-content text, .canvas-content .component-floating-label { display: none !important; }", block: [] },
  hideImages: { css: ".canvas-content image, .canvas-content img { display: none !important; }", block: [] },
  hideWires: { css: ".wire-layer { display: none !important; }", block: [] },
  hideBoards: { css: '.component--board-overlay, .component[data-type-id^="subcircuits."], .component[data-type-id^="subsystem."] { display: none !important; }', block: [] },
  hideTunnels: { css: '.component[data-type-id="connectors.tunnel"] { display: none !important; }', block: [] },
  hideGroupBoxes: { css: '.component[data-type-id="graphics.group_box"] { display: none !important; }', block: [] },
  // Compositor escalando a imagem pronta, sem o relayout de texto que anula esse caminho.
  wcGeom: { css: `${WILL_CHANGE} .canvas-content text { text-rendering: geometricPrecision !important; }`, block: [] },
  wcNoText: { css: `${WILL_CHANGE} .canvas-content text, .canvas-content .component-floating-label { display: none !important; }`, block: [] },
  // Texto SVG sem ajuste de fonte à escala (hipótese para o relayout a cada passo de zoom).
  geomText: { css: ".canvas-content text { text-rendering: geometricPrecision !important; }", block: [] },
  // Bloco de subsistema (desenho grande) e preenchimento com <pattern> isolados.
  hideSubsystems: { css: '.component[data-type-id^="subsystem."] { display: none !important; }', block: [] },
  noPattern: { css: '.canvas-content [fill^="url(#"] { fill: #808000 !important; }', block: [] },
  // Fotos vetorizadas (SVG com milhares de curvas em data URL) trocadas por um bitmap PNG -- o que
  // seria pré-rasterizar as figuras no catálogo. `script` roda dentro da página (liga/desliga).
  bitmapImages: { css: "", block: [], script: "bitmapImages" },
  bitmapWc: { css: WILL_CHANGE, block: [], script: "bitmapImages" },
  bitmapWcGeom: { css: `${WILL_CHANGE} .canvas-content text { text-rendering: geometricPrecision !important; }`, block: [], script: "bitmapImages" },
  bitmapNoPattern: { css: '.canvas-content [fill^="url(#"] { fill: #808000 !important; }', block: [], script: "bitmapImages" },
  // Só a "camada transparente de interação": todos os elementos continuam lá (posições, eventos),
  // mas nada é pintado -- sem texto, sem imagem, preenchimento e traço transparentes. É o piso de uma
  // vista "bitmap por baixo + DOM invisível por cima para o mouse".
  hitLayerOnly: {
    css: ".canvas-content text, .canvas-content .component-floating-label, .canvas-content image { display: none !important; } " +
      ".canvas-content svg *:not(text) { fill: transparent !important; stroke: transparent !important; } " +
      ".canvas-content div { background: transparent !important; border-color: transparent !important; box-shadow: none !important; }",
    block: [],
  },
  // Teto do que sobra de texto SVG fora do bitmap: túneis e visores por cima das instâncias.
  noTunnelText: { css: '.component[data-type-id="connectors.tunnel"] text { display: none !important; }', block: [] },
  noOverlayText: { css: ".component--board-overlay text { display: none !important; }", block: [] },
  noLiveText: { css: ".canvas-content text { display: none !important; }", block: [] },
  // Sem o desenho por camadas (etapa 2): mede o mesmo build com todo símbolo em SVG inteiro.
  noLayers: { css: "", block: [], script: "noLayers" },
  // Mantém o <pattern>, mas o ladrilho vira um PNG (4x) desenhado uma vez.
  patternTile: { css: "", block: [], script: "patternTiles" },
};

function stats(values) {
  if (!values.length) return { n: 0 };
  const sorted = [...values].sort((a, b) => a - b);
  const at = (q) => sorted[Math.min(sorted.length - 1, Math.floor(q * sorted.length))];
  const sum = values.reduce((total, value) => total + value, 0);
  const r = (value) => Math.round(value * 100) / 100;
  return { n: values.length, mean: r(sum / values.length), p50: r(at(0.5)), p95: r(at(0.95)), max: r(sorted[sorted.length - 1]), sum: r(sum) };
}

/** Instrumentação dentro da Webview: quadros (rAF), tarefas longas, custo dos handlers de wheel e
 * das mensagens do Host (por tipo), e o bloqueio opcional da telemetria durante o gesto. */
async function instrument(frame) {
  await frame.evaluate(() => {
    if (window.__zoomLab) return;
    const lab = {
      recording: false, frames: [], lastFrame: 0, longTasks: [], wheel: [], wheelEvents: 0,
      messages: {}, messageCost: {}, blocked: 0, blockTypes: [],
    };
    window.__zoomLab = lab;
    const tick = (now) => {
      if (lab.recording && lab.lastFrame) lab.frames.push(now - lab.lastFrame);
      lab.lastFrame = now;
      requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
    try {
      new PerformanceObserver((list) => {
        if (!lab.recording) return;
        for (const entry of list.getEntries()) lab.longTasks.push(entry.duration);
      }).observe({ type: "longtask", buffered: false });
    } catch { /* longtask indisponível */ }
    // Custo de todos os handlers de um evento: da fase de captura até a 1ª tarefa depois do despacho.
    const costProbe = (record) => {
      const channel = new MessageChannel();
      let pending;
      channel.port1.onmessage = () => { if (pending) { record(pending.key, performance.now() - pending.start); pending = undefined; } };
      return (key) => {
        if (pending) return;
        pending = { key, start: performance.now() };
        channel.port2.postMessage(0);
      };
    };
    const wheelProbe = costProbe((_key, ms) => lab.wheel.push(ms));
    window.addEventListener("wheel", () => {
      if (!lab.recording) return;
      lab.wheelEvents += 1;
      wheelProbe("wheel");
    }, { capture: true, passive: true });
    const messageProbe = costProbe((key, ms) => { (lab.messageCost[key] = lab.messageCost[key] || []).push(ms); });
    // O handler da aplicação foi registrado antes deste e, no alvo (window), os listeners rodam na
    // ordem de registro -- `stopImmediatePropagation` aqui chegaria tarde. O frame externo da Webview
    // entrega cada mensagem chamando `postMessage` NESTA janela: sombrear `window.postMessage`
    // descarta a telemetria antes de o evento existir.
    const nativePostMessage = window.postMessage; // no Chromium fica na própria janela ([Global]), não no protótipo
    window.postMessage = function (message, ...rest) {
      if (lab.blockTypes.includes(message?.type)) {
        if (lab.recording) { lab.blocked += 1; lab.messages[message.type] = (lab.messages[message.type] || 0) + 1; }
        return undefined;
      }
      return nativePostMessage.call(window, message, ...rest);
    };
    window.addEventListener("message", (event) => {
      const type = event.data?.type;
      if (!type) return;
      if (lab.recording) lab.messages[type] = (lab.messages[type] || 0) + 1;
      if (lab.recording) messageProbe(type);
    }, { capture: true });
    // Troca cada <image> SVG (data URL) por um PNG do tamanho natural limitado a 512 px no maior lado.
    const originalHref = new Map();
    lab.scripts = {
      async bitmapImages(on) {
        const images = [...document.querySelectorAll(".canvas-content image")];
        if (!on) {
          for (const image of images) if (originalHref.has(image)) image.setAttribute("href", originalHref.get(image));
          originalHref.clear();
          return images.length;
        }
        const cache = new Map();
        for (const image of images) {
          const href = image.getAttribute("href") || image.getAttribute("xlink:href") || "";
          if (!href.startsWith("data:image/svg+xml")) continue;
          if (!cache.has(href)) {
            const source = new Image();
            await new Promise((resolve) => { source.onload = resolve; source.onerror = resolve; source.src = href; });
            const scale = Math.min(1, 512 / Math.max(source.naturalWidth || 1, source.naturalHeight || 1));
            const canvas = document.createElement("canvas");
            canvas.width = Math.max(1, Math.round((source.naturalWidth || 1) * scale));
            canvas.height = Math.max(1, Math.round((source.naturalHeight || 1) * scale));
            canvas.getContext("2d").drawImage(source, 0, 0, canvas.width, canvas.height);
            cache.set(href, canvas.toDataURL("image/png"));
          }
          originalHref.set(image, href);
          image.removeAttribute("xlink:href");
          image.setAttribute("href", cache.get(href));
        }
        return originalHref.size;
      },
    };
    const originalPattern = new Map();
    lab.scripts.patternTiles = async (on) => {
      const patterns = [...document.querySelectorAll(".canvas-content pattern")];
      if (!on) {
        for (const pattern of patterns) if (originalPattern.has(pattern)) pattern.innerHTML = originalPattern.get(pattern);
        originalPattern.clear();
        return patterns.length;
      }
      for (const pattern of patterns) {
        const width = Number(pattern.getAttribute("width")); const height = Number(pattern.getAttribute("height"));
        if (!(width > 0 && height > 0)) continue;
        const scale = 4;
        const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="${width * scale}" height="${height * scale}" viewBox="0 0 ${width} ${height}">${pattern.innerHTML}</svg>`;
        const source = new Image();
        await new Promise((resolve) => { source.onload = resolve; source.onerror = resolve; source.src = `data:image/svg+xml;charset=utf-8,${encodeURIComponent(svg)}`; });
        const canvas = document.createElement("canvas");
        canvas.width = width * scale; canvas.height = height * scale;
        canvas.getContext("2d").drawImage(source, 0, 0, canvas.width, canvas.height);
        originalPattern.set(pattern, pattern.innerHTML);
        pattern.innerHTML = `<image width="${width}" height="${height}" preserveAspectRatio="none" href="${canvas.toDataURL("image/png")}"/>`;
      }
      return originalPattern.size;
    };
    // Etapa 2 (symbolLayers.ts) desligada: todo símbolo volta ao SVG inteiro, como antes.
    lab.scripts.noLayers = async (on) => {
      const layers = window.__lasecSymbolLayers;
      if (!layers) return 0;
      layers.setEnabled(!on);
      return 1;
    };
    lab.activeScript = undefined;
    lab.start = () => {
      lab.frames = []; lab.longTasks = []; lab.wheel = []; lab.wheelEvents = 0; lab.messages = {}; lab.messageCost = {}; lab.blocked = 0;
      lab.lastFrame = 0; lab.recording = true;
      performance.mark("zoomlab:start");
    };
    lab.stop = () => {
      performance.mark("zoomlab:end");
      lab.recording = false;
      const content = document.querySelector(".canvas-content");
      const all = content ? content.querySelectorAll("*") : [];
      let svg = 0; let images = 0; let filters = 0;
      for (const element of all) {
        if (element instanceof SVGElement) svg += 1;
        if (element.tagName === "image" || element.tagName === "IMG") images += 1;
      }
      for (const element of all) {
        const style = getComputedStyle(element);
        if (style.filter && style.filter !== "none") filters += 1;
      }
      const transform = content ? new DOMMatrixReadOnly(getComputedStyle(content).transform) : undefined;
      return {
        frames: lab.frames, longTasks: lab.longTasks, wheel: lab.wheel, wheelEvents: lab.wheelEvents,
        messages: lab.messages, messageCost: lab.messageCost, blocked: lab.blocked,
        dom: { canvasElements: all.length, svgElements: svg, images, filtered: filters, components: document.querySelectorAll(".canvas-content > .component").length },
        zoom: transform?.a,
      };
    };
  });
}

async function applyVariant(frame, variant) {
  const spec = VARIANTS[variant];
  if (!spec) throw new Error(`variante desconhecida: ${variant}`);
  await frame.evaluate(async ([css, block, script]) => {
    const lab = window.__zoomLab;
    let style = document.getElementById("zoomlab-variant");
    if (!style) { style = document.createElement("style"); style.id = "zoomlab-variant"; document.head.appendChild(style); }
    style.textContent = css;
    lab.blockTypes = block;
    if (lab.activeScript && lab.activeScript !== script) await lab.scripts[lab.activeScript](false);
    if (script && lab.activeScript !== script) await lab.scripts[script](true);
    lab.activeScript = script;
  }, [spec.css, spec.block, spec.script]);
  if (spec.script) await sleep(1500); // o PNG novo precisa decodificar antes do gesto
}

async function startTrace(cdp) {
  await cdp.send("Tracing.start", {
    transferMode: "ReturnAsStream",
    traceConfig: { recordMode: "recordAsMuchAsPossible", includedCategories: TRACE_CATEGORIES },
  });
}

async function endTrace(cdp) {
  const complete = new Promise((resolve) => cdp.once("Tracing.tracingComplete", resolve));
  await cdp.send("Tracing.end");
  const { stream } = await complete;
  const chunks = [];
  for (;;) {
    const piece = await cdp.send("IO.read", { handle: stream, size: 4 << 20 });
    chunks.push(piece.base64Encoded ? Buffer.from(piece.data, "base64").toString("utf8") : piece.data);
    if (piece.eof) break;
  }
  await cdp.send("IO.close", { handle: stream });
  const text = chunks.join("");
  const parsed = JSON.parse(text);
  return { events: Array.isArray(parsed) ? parsed : parsed.traceEvents, text };
}

const MAIN_CATEGORIES = [
  ["gc", /GC|Sweep|Scaveng|Finaliz|cppgc|BlinkGC|ThreadState::/],
  ["style", /^(UpdateLayoutTree|RecalculateStyles|ParseAuthorStyleSheet|StyleRecalc|Document::updateStyle|StyleEngine)/],
  ["layout", /^(Layout|UpdateLayout|LocalFrameView::(layout|performLayout)|LayoutShift|IntersectionObserver)/],
  // Thread principal PARADA esperando o compositor aceitar o commit -- na prática, esperando a
  // rasterização do quadro anterior terminar.
  ["waitCompositor", /^LayerTreeHost::WaitForCommitCompletion/],
  ["paint", /^(PrePaint|Paint|PaintImage|Layerize|UpdateLayer|Decode|ImageDecode|PaintArtifactCompositor|CompositeLayers)/],
  ["commit", /^(Commit|ProxyMain::BeginMainFrame::commit|LayerTreeHost::FinishCommit|ProxyMain::BeginMainFrame$)/],
  ["parse", /^(ParseHTML|ParseFragment|HTMLDocumentParser)/],
  ["script", /^(FunctionCall|EvaluateScript|v8\.|V8\.|RunMicrotasks|TimerFire|FireAnimationFrame|EventDispatch|FireIdleCallback|HandlePostMessage|CompileScript|CompileCode|ScheduleStyleRecalculation)/],
];

/** Converte B/E em X e devolve os eventos com duração de cada thread, por `pid:tid`. */
function durationEventsByThread(events, from, to) {
  const byThread = new Map();
  const open = new Map();
  const push = (key, event) => { if (!byThread.has(key)) byThread.set(key, []); byThread.get(key).push(event); };
  for (const event of events) {
    const key = `${event.pid}:${event.tid}`;
    if (event.ph === "X" && typeof event.dur === "number") push(key, { name: event.name, ts: event.ts, dur: event.dur, args: event.args });
    else if (event.ph === "B") { if (!open.has(key)) open.set(key, []); open.get(key).push(event); }
    else if (event.ph === "E") {
      const begin = open.get(key)?.pop();
      if (begin) push(key, { name: begin.name, ts: begin.ts, dur: event.ts - begin.ts, args: begin.args });
    }
  }
  // Recorta à janela do gesto (eventos que cruzam a borda contam só a parte de dentro).
  for (const [key, list] of byThread) {
    const clipped = [];
    for (const event of list) {
      const start = Math.max(event.ts, from); const end = Math.min(event.ts + event.dur, to);
      if (end > start) clipped.push({ ...event, ts: start, dur: end - start });
    }
    byThread.set(key, clipped);
  }
  return byThread;
}

/** Tempo próprio (sem os filhos) por nome e tempo ocupado (união dos eventos de topo). */
function selfTimes(list) {
  const sorted = [...list].sort((a, b) => a.ts - b.ts || b.dur - a.dur);
  const stack = []; const nodes = []; let busy = 0;
  for (const event of sorted) {
    while (stack.length && stack[stack.length - 1].end <= event.ts) stack.pop();
    const node = { name: event.name, dur: event.dur, end: event.ts + event.dur, child: 0 };
    const parent = stack[stack.length - 1];
    if (parent && node.end <= parent.end + 1) parent.child += event.dur;
    else if (!parent) busy += event.dur;
    else { // sobreposição parcial (raro): trata como topo
      busy += event.dur;
    }
    stack.push(node); nodes.push(node);
  }
  const byName = new Map();
  for (const node of nodes) byName.set(node.name, (byName.get(node.name) || 0) + Math.max(0, node.dur - node.child));
  return { busy, byName };
}

function analyzeTrace(events) {
  const processNames = new Map(); const threadNames = new Map();
  for (const event of events) {
    if (event.ph !== "M") continue;
    if (event.name === "process_name") processNames.set(event.pid, event.args?.name);
    if (event.name === "thread_name") threadNames.set(`${event.pid}:${event.tid}`, event.args?.name);
  }
  // Janela do gesto: marcas `zoomlab:start`/`zoomlab:end` da própria página.
  const marks = events.filter((event) => event.name === "zoomlab:start" || event.name === "zoomlab:end");
  const startMark = marks.filter((event) => event.name === "zoomlab:start").pop();
  const endMark = marks.filter((event) => event.name === "zoomlab:end").pop();
  const from = startMark?.ts ?? Math.min(...events.filter((event) => event.ts).map((event) => event.ts));
  const to = endMark?.ts ?? Math.max(...events.filter((event) => event.ts).map((event) => event.ts + (event.dur || 0)));
  const windowMs = (to - from) / 1000;
  // Renderer da Webview: o processo cujos FunctionCall vêm do bundle do esquemático.
  const scriptHits = new Map();
  for (const event of events) {
    const url = event.args?.data?.url || event.args?.data?.scriptName || "";
    if (event.name === "FunctionCall" && /out-webview\/main\.js/.test(url)) scriptHits.set(event.pid, (scriptHits.get(event.pid) || 0) + 1);
  }
  const rendererPid = [...scriptHits.entries()].sort((a, b) => b[1] - a[1])[0]?.[0] ?? startMark?.pid;
  const byThread = durationEventsByThread(events, from, to);
  const threads = [];
  let main; const rasterTasks = [];
  for (const [key, list] of byThread) {
    const [pid] = key.split(":").map(Number);
    const threadName = threadNames.get(key) || "?";
    const processName = processNames.get(pid) || "?";
    const { busy, byName } = selfTimes(list);
    if (busy < 1000) continue; // < 1 ms na janela
    const isRenderer = pid === rendererPid;
    const isGpu = /GPU/i.test(processName);
    const isBrowser = /Browser/i.test(processName);
    if (!isRenderer && !isGpu && !isBrowser) continue;
    threads.push({ process: isRenderer ? "webview" : isGpu ? "gpu" : "browser", thread: threadName, busyMs: Math.round(busy / 100) / 10, busyPct: Math.round((busy / 1000 / windowMs) * 1000) / 10 });
    if (isRenderer && threadName === "CrRendererMain") main = byName;
    if (isRenderer) for (const event of list) if (event.name === "RasterTask") rasterTasks.push(event.dur / 1000);
  }
  threads.sort((a, b) => b.busyMs - a.busyMs);
  const mainBreakdown = {};
  const topSelf = [];
  if (main) {
    for (const [name, us] of main) {
      const category = MAIN_CATEGORIES.find(([, pattern]) => pattern.test(name))?.[0] ?? "other";
      mainBreakdown[category] = (mainBreakdown[category] || 0) + us / 1000;
      topSelf.push([name, us / 1000]);
    }
    for (const key of Object.keys(mainBreakdown)) mainBreakdown[key] = Math.round(mainBreakdown[key] * 10) / 10;
    topSelf.sort((a, b) => b[1] - a[1]);
  }
  // Quadros do compositor da Webview (PipelineReporter) e latência entrada->tela (EventLatency).
  const frameStates = {};
  const latencyOpen = new Map(); const latencies = [];
  for (const event of events) {
    if (event.pid !== rendererPid || event.ts < from || event.ts > to) continue;
    if (event.name === "PipelineReporter" && (event.ph === "b" || event.ph === "X")) {
      const state = event.args?.chrome_frame_reporter?.state ?? "?";
      frameStates[state] = (frameStates[state] || 0) + 1;
    }
    if (event.name === "EventLatency") {
      if (event.ph === "b") latencyOpen.set(event.id ?? event.id2?.local, event.ts);
      if (event.ph === "e") {
        const begin = latencyOpen.get(event.id ?? event.id2?.local);
        if (begin !== undefined) latencies.push((event.ts - begin) / 1000);
      }
    }
  }
  return {
    windowMs: Math.round(windowMs), rendererPid,
    mainThreadMs: mainBreakdown,
    mainTopSelf: topSelf.slice(0, 14).map(([name, ms]) => [name, Math.round(ms * 10) / 10]),
    rasterTasks: stats(rasterTasks),
    threads: threads.slice(0, 14),
    frameStates, eventLatencyMs: stats(latencies),
  };
}

async function wheelGesture(session, { cycles = 3, steps = 30, delta = 60, intervalMs = 16 } = {}) {
  const box = session.lab.canvasBox;
  const mouse = session.workbench.mouse;
  await mouse.move(Math.round(box.x + box.width * 0.45), Math.round(box.y + box.height * 0.5));
  await sleep(150);
  const acks = [];
  const started = Date.now();
  const budgetMs = cycles * 2 * steps * intervalMs * 6;
  for (let cycle = 0; cycle < cycles; cycle += 1) {
    for (const direction of [-1, 1]) {
      for (let step = 0; step < steps; step += 1) {
        if (Date.now() - started > budgetMs) throw new Error("gesto passou de 6x o tempo previsto (janela dormindo ou máquina saturada)");
        const t0 = performance.now();
        await mouse.wheel(0, direction * delta);
        const spent = performance.now() - t0;
        acks.push(spent);
        if (spent < intervalMs) await sleep(intervalMs - spent);
      }
    }
  }
  return { acks, gestureMs: Date.now() - started };
}

async function burstGesture(session, { bursts = 10, steps = 10, delta = 60, intervalMs = 16, pauseMs = 450 } = {}) {
  const box = session.lab.canvasBox;
  const mouse = session.workbench.mouse;
  await mouse.move(Math.round(box.x + box.width * 0.45), Math.round(box.y + box.height * 0.5));
  await sleep(150);
  const acks = [];
  const started = Date.now();
  for (let burst = 0; burst < bursts; burst += 1) {
    const direction = burst % 2 === 0 ? -1 : 1;
    for (let step = 0; step < steps; step += 1) {
      const t0 = performance.now();
      await mouse.wheel(0, direction * delta);
      const spent = performance.now() - t0;
      acks.push(spent);
      if (spent < intervalMs) await sleep(intervalMs - spent);
    }
    await sleep(pauseMs);
  }
  return { acks, gestureMs: Date.now() - started };
}

/** Tempo de CPU (ms) acumulado pelos processos do VS Code de teste, por tipo -- inclui o que o trace
 * não vê (threads do WARP no processo de GPU, Core, QEMU). */
function cpuSample(rootPid) {
  const json = execFileSync("powershell", ["-NoProfile", "-Command",
    "Get-CimInstance Win32_Process | Select-Object ProcessId,ParentProcessId,Name,CommandLine,UserModeTime,KernelModeTime | ConvertTo-Json -Compress"],
  { encoding: "utf8", maxBuffer: 64 << 20 });
  const all = JSON.parse(json);
  const children = new Map();
  for (const proc of all) { if (!children.has(proc.ParentProcessId)) children.set(proc.ParentProcessId, []); children.get(proc.ParentProcessId).push(proc); }
  const groups = {};
  const queue = all.filter((proc) => proc.ProcessId === rootPid);
  const seen = new Set();
  while (queue.length) {
    const proc = queue.shift();
    if (seen.has(proc.ProcessId)) continue;
    seen.add(proc.ProcessId);
    const line = proc.CommandLine || "";
    const kind = /lasecsimul-core/i.test(proc.Name) ? "core"
      : /qemu/i.test(proc.Name) ? "qemu"
        : /--type=renderer/.test(line) ? "renderers"
          : /--type=gpu-process/.test(line) ? "gpu"
            : /node\.mojom\.NodeService|extensionHost/.test(line) ? "extHost"
              : proc.ProcessId === rootPid ? "browser" : "other";
    groups[kind] = (groups[kind] || 0) + ((Number(proc.UserModeTime) || 0) + (Number(proc.KernelModeTime) || 0)) / 10000;
    queue.push(...(children.get(proc.ProcessId) || []));
  }
  return groups;
}

function cpuDelta(before, after, ms) {
  const out = {};
  let total = 0;
  for (const kind of Object.keys(after)) {
    const delta = (after[kind] || 0) - (before[kind] || 0);
    if (delta <= 0) continue;
    out[kind] = Math.round((delta / ms) * 100) / 100; // núcleos ocupados em média
    total += delta;
  }
  out.total = Math.round((total / ms) * 100) / 100;
  return out;
}

/** Espera os bitmaps da camada fixa ficarem prontos (sem isso o gesto mede a montagem deles). */
async function settleLayers(frame, limitMs = 20000) {
  const deadline = Date.now() + limitMs;
  let layers;
  while (Date.now() < deadline) {
    layers = await frame.evaluate(() => window.__lasecSymbolLayers?.stats?.());
    if (!layers || layers.pending === 0) break;
    await sleep(250);
  }
  return layers;
}

async function measure(session, cdp, phase, variant, { gesture = true, idleMs = 3000 } = {}) {
  const { frame } = session;
  await applyVariant(frame, variant);
  await sleep(600);
  const layersBefore = await settleLayers(frame);
  await startTrace(cdp);
  await sleep(200);
  const cpuBefore = cpuSample(session.pid);
  const cpuStarted = Date.now();
  await frame.evaluate(() => window.__zoomLab.start());
  const input = gesture ? await (gestureKind === "bursts" ? burstGesture(session) : wheelGesture(session)) : (await sleep(idleMs), { acks: [], gestureMs: idleMs });
  const page = await frame.evaluate(() => window.__zoomLab.stop());
  const layersAfter = await frame.evaluate(() => window.__lasecSymbolLayers?.stats?.());
  const cpuCores = cpuDelta(cpuBefore, cpuSample(session.pid), Date.now() - cpuStarted);
  await sleep(200);
  const { events, text } = await endTrace(cdp);
  await applyVariant(frame, "baseline");
  if (keepTrace) fs.writeFileSync(path.join(outDir, `trace-${phase}-${variant}.json`), text);
  const trace = analyzeTrace(events);
  const seconds = input.gestureMs / 1000;
  const messageCost = {};
  for (const [type, values] of Object.entries(page.messageCost)) messageCost[type] = stats(values);
  const result = {
    phase, variant, gesture, gestureMs: input.gestureMs,
    wheelAckMs: stats(input.acks),
    framesPerSecond: Math.round((page.frames.length / seconds) * 10) / 10,
    frameIntervalMs: stats(page.frames),
    slowFrames: page.frames.filter((ms) => ms > 50).length,
    longTasks: stats(page.longTasks),
    wheelHandlerMs: stats(page.wheel), wheelEvents: page.wheelEvents,
    messagesPerSecond: Object.fromEntries(Object.entries(page.messages).map(([type, count]) => [type, Math.round((count / seconds) * 10) / 10])),
    messageHandlerMs: messageCost, blockedMessages: page.blocked,
    dom: page.dom, zoomAtEnd: page.zoom, layersBefore, layersAfter,
    cpuCores,
    trace,
  };
  const main = trace.mainThreadMs;
  console.log(`[${phase}/${variant}] ${gesture ? "zoom" : "ocioso"} ${result.gestureMs} ms | tarefas longas ${result.longTasks.n} soma ${result.longTasks.sum ?? 0} max ${result.longTasks.max ?? "-"} ms | quadros ${result.framesPerSecond}/s p95 ${result.frameIntervalMs.p95} ms | wheel ack p50 ${result.wheelAckMs.p50 ?? "-"} p95 ${result.wheelAckMs.p95 ?? "-"} | ` +
    `camadas ${layersBefore ? `${layersBefore.layered} bitmaps ${Math.round(layersBefore.pixels / 1e6 * 10) / 10} MP, ${layersAfter?.snapshots ?? 0} desenhos ${layersAfter?.snapshotMs ?? 0} ms, falhas ${layersAfter?.failures ?? 0}` : "-"} | ` +
    `CPU ${JSON.stringify(cpuCores)} | main ${JSON.stringify(main)} | raster ${trace.rasterTasks.sum ?? 0} ms | entrada->tela p50 ${trace.eventLatencyMs.p50 ?? "-"} p95 ${trace.eventLatencyMs.p95 ?? "-"}`);
  return result;
}

/** Botão da barra do próprio esquemático (o F1 não chega à paleta com o foco no canvas). */
async function clickAppBar(frame, kind) {
  const button = frame.locator(`.appbar__button--${kind}`).first();
  await button.waitFor({ state: "visible", timeout: 15000 });
  await button.click();
}

/** Processos descendentes do VS Code de teste (Core, QEMU...) -- encerrados no fim se sobrarem. */
function descendantProcesses(rootPid) {
  const json = execFileSync("powershell", ["-NoProfile", "-Command",
    "Get-CimInstance Win32_Process | Select-Object ProcessId,ParentProcessId,Name | ConvertTo-Json -Compress"], { encoding: "utf8", maxBuffer: 64 << 20 });
  const all = JSON.parse(json);
  const children = new Map();
  for (const proc of all) { if (!children.has(proc.ParentProcessId)) children.set(proc.ParentProcessId, []); children.get(proc.ParentProcessId).push(proc); }
  const found = []; const queue = [rootPid];
  while (queue.length) {
    const pid = queue.shift();
    for (const child of children.get(pid) || []) { found.push(child); queue.push(child.ProcessId); }
  }
  return found;
}

(async () => {
  const session = await launch({ fixture, gpuMode, settings: { "lasecsimul.network.mode": "isolated" } });
  const report = { label, fixture, gpuMode, gestureKind, startedAt: new Date().toISOString(), measurements: [] };
  let descendants = [];
  try {
    const cdp = await session.browser.newBrowserCDPSession();
    const info = await cdp.send("SystemInfo.getInfo").catch(() => undefined);
    report.gpu = info ? { devices: info.gpu.devices.map((device) => `${device.vendorString || device.vendorId} ${device.deviceString || device.deviceId}`), featureStatus: info.gpu.featureStatus } : undefined;
    console.log(`GPU (${gpuMode}): ${JSON.stringify(report.gpu?.devices)} raster=${report.gpu?.featureStatus?.gpu_compositing}/${report.gpu?.featureStatus?.rasterization}`);
    if (cpus > 0) {
      let mask = 0;
      for (let core = 0; core < cpus; core += 1) mask += 2 ** (core * 2); // um thread por núcleo físico (SMT)
      const pids = [session.pid, ...descendantProcesses(session.pid).map((proc) => proc.ProcessId)];
      execFileSync("powershell", ["-NoProfile", "-Command",
        `foreach ($id in @(${pids.join(",")})) { try { (Get-Process -Id $id -ErrorAction Stop).ProcessorAffinity = ${mask} } catch {} }`]);
      report.cpus = cpus;
      console.log(`afinidade: ${cpus} núcleo(s), máscara 0x${mask.toString(16)}, ${pids.length} processos`);
    }
    await instrument(session.frame);
    await session.frame.evaluate(() => {
      window.__zoomLabStatus = "stopped";
      window.__zoomLabStatusLog = [];
      window.addEventListener("message", (event) => {
        if (event.data?.type !== "simulationStatus") return;
        if (window.__zoomLabStatus !== event.data.status) window.__zoomLabStatusLog.push([Math.round(performance.now()), event.data.status]);
        window.__zoomLabStatus = event.data.status;
      });
    });
    for (const variant of variants) report.measurements.push(await measure(session, cdp, "parado", variant));
    if (shouldRun) {
      await clickAppBar(session.frame, "start");
      const deadline = Date.now() + 60000;
      while (Date.now() < deadline && await session.frame.evaluate(() => window.__zoomLabStatus) !== "running") await sleep(250);
      report.runningConfirmed = await session.frame.evaluate(() => window.__zoomLabStatus) === "running";
      console.log(`simulação rodando: ${report.runningConfirmed}; aquecendo ${runSeconds} s`);
      await sleep(runSeconds * 1000);
      report.measurements.push(await measure(session, cdp, "rodando", "baseline", { gesture: false }));
      for (const variant of variants) report.measurements.push(await measure(session, cdp, "rodando", variant));
      report.measurements.push(await measure(session, cdp, "rodando", "baseline")); // repetição: deriva ao longo da execução
      await session.lab.shot(path.join(outDir, "rodando.png"));
      report.statusLog = await session.frame.evaluate(() => window.__zoomLabStatusLog);
      report.stillRunning = await session.frame.evaluate(() => window.__zoomLabStatus) === "running";
      if (!report.stillRunning) console.log(`ATENÇÃO: a simulação parou durante a medição: ${JSON.stringify(report.statusLog)}`);
      descendants = descendantProcesses(session.pid);
      if (report.stillRunning) { await clickAppBar(session.frame, "stop"); await sleep(3000); }
    } else {
      descendants = descendantProcesses(session.pid);
    }
  } finally {
    await session.close();
    await sleep(2500);
    const leftovers = [];
    for (const proc of descendants) {
      try { process.kill(proc.ProcessId, 0); leftovers.push(proc); process.kill(proc.ProcessId); } catch { /* já saiu */ }
    }
    if (leftovers.length) console.log(`encerrados ao fim: ${leftovers.map((proc) => `${proc.Name}#${proc.ProcessId}`).join(", ")}`);
    // Log da extensão (canal LasecSimul) espelhado nos logs deste perfil de teste.
    const logLines = [];
    const walk = (dir) => {
      for (const entry of fs.existsSync(dir) ? fs.readdirSync(dir, { withFileTypes: true }) : []) {
        const full = path.join(dir, entry.name);
        if (entry.isDirectory()) walk(full);
        else if (/LasecSimul/i.test(entry.name)) logLines.push(...fs.readFileSync(full, "utf8").split(/\r?\n/).filter(Boolean));
      }
    };
    walk(path.join(session.userData, "logs"));
    report.logTail = logLines.slice(-25);
    const file = path.join(outDir, "report.json");
    fs.writeFileSync(file, JSON.stringify(report, null, 2));
    console.log(`relatório: ${file}`);
  }
})().catch((error) => { console.error(error); process.exitCode = 1; });
