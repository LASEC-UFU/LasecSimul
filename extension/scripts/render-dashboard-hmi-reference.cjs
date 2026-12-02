#!/usr/bin/env node
"use strict";

// Renders the source HMI with the production LasecSimul Webview bundle for a
// side-by-side comparison against the exported SlideFlow dashboard runtime.
// No VS Code host or editor session is created; the regular HMI bundle receives
// the same VisualDocument, catalog, viewport, and deterministic readout frames.
const fs = require("fs");
const http = require("http");
const path = require("path");
const yauzl = require("yauzl");
const { chromium } = require("playwright");

const extensionRoot = path.resolve(__dirname, "..");
const slideFlowRoot = path.resolve(extensionRoot, "..", "..", "LasecSlideFlow");
const packagePath = path.resolve(process.argv[2] || path.join(slideFlowRoot, "integration_test", "fixtures", "lasecsimul-core-dashboard.lazecdashboard"));
const screenshotPath = path.resolve(process.argv[3] || path.join(slideFlowRoot, "build", "lasecsimul-hmi-reference.png"));
const dashboardScreenshotPath = screenshotPath.replace(/hmi-reference/i, "dashboard-reference");
const seriesPath = process.argv[4] ? path.resolve(process.argv[4]) : null;
const viewport = { width: 1582, height: 783 };

function readZipEntries(buffer) {
  return new Promise((resolve, reject) => {
    yauzl.fromBuffer(buffer, { lazyEntries: true, decodeStrings: true }, (openError, zip) => {
      if (openError || !zip) return reject(openError || new Error("Could not open dashboard package."));
      const entries = new Map();
      zip.on("error", reject);
      zip.on("entry", (entry) => {
        if (/\/$/.test(entry.fileName)) return zip.readEntry();
        zip.openReadStream(entry, (streamError, stream) => {
          if (streamError || !stream) return reject(streamError || new Error("Could not read package entry."));
          const chunks = [];
          stream.on("data", (chunk) => chunks.push(chunk));
          stream.on("error", reject);
          stream.on("end", () => {
            entries.set(entry.fileName, Buffer.concat(chunks));
            zip.readEntry();
          });
        });
      });
      zip.on("end", () => resolve(entries));
      zip.readEntry();
    });
  });
}

function staticFile(filePath, response) {
  fs.readFile(filePath, (error, bytes) => {
    if (error) { response.writeHead(404); response.end(); return; }
    const ext = path.extname(filePath).toLowerCase();
    const contentType = ext === ".js" ? "text/javascript; charset=utf-8"
      : ext === ".css" ? "text/css; charset=utf-8"
        : ext === ".svg" ? "image/svg+xml"
          : "application/octet-stream";
    response.writeHead(200, { "Content-Type": contentType, "Cache-Control": "no-store" });
    response.end(bytes);
  });
}

function unionClip(boxes, viewport, padding = 16) {
  const visible = boxes.filter((box) => box && Number.isFinite(box.x) && Number.isFinite(box.y)
    && Number.isFinite(box.width) && Number.isFinite(box.height) && box.width > 0 && box.height > 0);
  if (!visible.length) throw new Error("No visual elements were available for a comparison crop.");
  const left = Math.max(0, Math.floor(Math.min(...visible.map((box) => box.x)) - padding));
  const top = Math.max(0, Math.floor(Math.min(...visible.map((box) => box.y)) - padding));
  const right = Math.min(viewport.width, Math.ceil(Math.max(...visible.map((box) => box.x + box.width)) + padding));
  const bottom = Math.min(viewport.height, Math.ceil(Math.max(...visible.map((box) => box.y + box.height)) + padding));
  return { x: left, y: top, width: right - left, height: bottom - top };
}

async function main() {
  if (!fs.existsSync(packagePath)) throw new Error(`Dashboard package not found: ${packagePath}`);
  const entries = await readZipEntries(fs.readFileSync(packagePath));
  const visualBytes = entries.get("visual/document.json");
  const projectBytes = entries.get("simulation/model.lsproj");
  if (!visualBytes || !projectBytes) throw new Error("Dashboard package is missing its source HMI document or project snapshot.");
  const visualDocument = JSON.parse(visualBytes.toString("utf8"));
  const simulationProject = JSON.parse(projectBytes.toString("utf8"));
  const seriesDocument = seriesPath ? JSON.parse(fs.readFileSync(seriesPath, "utf8")) : null;
  const samples = seriesDocument?.values ?? Array.from({ length: 31 }, (_, index) => 5 + index * 0.1);
  const samplePeriodMs = Number(seriesDocument?.samplePeriodMs) || 100;
  if (!Array.isArray(samples) || samples.length < 2 || samples.some((value) => !Number.isFinite(value))) {
    throw new Error("The comparison series must contain at least two finite numeric readings.");
  }
  const { loadUnifiedCatalog } = require("../out/catalog/UnifiedCatalog");
  const { createInitialWebviewState } = require("../out/ui/webview/catalog");
  const catalog = loadUnifiedCatalog(extensionRoot, "pt-BR").catalog;
  const state = createInitialWebviewState(catalog);
  state.hmiApplication = visualDocument;
  state.components = (simulationProject.components || []).map((component) => ({
    id: component.id,
    typeId: component.typeId,
    label: component.label || component.id,
    x: component.visual?.x || 0,
    y: component.visual?.y || 0,
    rotation: component.visual?.rotation || 0,
    pins: [],
    properties: component.properties || {},
  }));
  state.topology = simulationProject.topology || { revision: 0, nodes: [], conductors: [] };
  state.viewport = { x: 0, y: 0, zoom: 1 };
  state.selectedComponentIds = [];
  state.selectedWireIds = [];

  const initialStateJson = JSON.stringify(state).replace(/</g, "\\u003c");
  const visualRoleJson = JSON.stringify({
    documentId: visualDocument.id,
    title: visualDocument.title,
    session: { pageId: visualDocument.startPageId, viewport: state.viewport, editing: false, context: "hmi" },
    window: { docking: "docked", window: "normal", canUndock: false, canFullscreen: false },
    history: { canUndo: false, canRedo: false },
  });
  const server = http.createServer((request, response) => {
    const pathname = new URL(request.url, "http://127.0.0.1").pathname;
    if (pathname === "/") {
      const html = `<!doctype html><html lang="pt-BR"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><link rel="stylesheet" href="/hmi.css"></head><body><main id="app"></main><script>window.acquireVsCodeApi=()=>({postMessage:()=>{},setState:()=>{},getState:()=>undefined});window.__LASECSIMUL_INITIAL_STATE__=${initialStateJson};window.__LASECSIMUL_VISUAL_ROLE__=${visualRoleJson};</script><script type="module" src="/out-webview/main.js"></script></body></html>`;
      response.writeHead(200, { "Content-Type": "text/html; charset=utf-8", "Cache-Control": "no-store" });
      response.end(html);
      return;
    }
    if (pathname.startsWith("/out-webview/")) {
      const relative = path.posix.normalize(pathname.slice("/out-webview/".length));
      const target = path.resolve(extensionRoot, "out-webview", relative);
      if (!target.startsWith(path.resolve(extensionRoot, "out-webview") + path.sep)) { response.writeHead(403); response.end(); return; }
      staticFile(target, response);
      return;
    }
    if (pathname.startsWith("/dashboard/")) {
      const packageEntry = path.posix.normalize(pathname.slice("/dashboard/".length));
      const bytes = entries.get(packageEntry);
      if (!bytes) { response.writeHead(404); response.end(); return; }
      const ext = path.posix.extname(packageEntry).toLowerCase();
      const contentType = ext === ".html" ? "text/html; charset=utf-8"
        : ext === ".js" ? "text/javascript; charset=utf-8"
          : ext === ".css" ? "text/css; charset=utf-8"
            : ext === ".png" ? "image/png" : "application/octet-stream";
      response.writeHead(200, { "Content-Type": contentType, "Cache-Control": "no-store" });
      response.end(bytes);
      return;
    }
    if (pathname === "/hmi.css") {
      staticFile(path.join(extensionRoot, "src", "ui", "webview", "styles.css"), response);
      return;
    }
    response.writeHead(404); response.end();
  });

  await new Promise((resolve, reject) => server.listen(0, "127.0.0.1", (error) => error ? reject(error) : resolve()));
  const browser = await chromium.launch({ headless: true });
  try {
    const page = await browser.newPage({ viewport, deviceScaleFactor: 1 });
    page.on("pageerror", (error) => process.stderr.write(`HMI Webview error: ${error.stack || error}\n`));
    page.on("console", (message) => { if (message.type() === "error") process.stderr.write(`HMI Webview console: ${message.text()}\n`); });
    const address = server.address();
    await page.goto(`http://127.0.0.1:${address.port}/`, { waitUntil: "networkidle" });
    await page.waitForSelector(".canvas-content", { timeout: 20_000 });
    await page.waitForFunction(() => document.body.classList.contains("visual-operate"), { timeout: 10_000 });

    // Both renderers receive the same samples at the same 100 ms interval.
    for (let index = 0; index < samples.length; index++) {
      const voltage = samples[index];
      await page.evaluate(({ voltage, timestamp }) => window.postMessage({
        version: 1,
        type: "componentReadout",
        readoutsByComponentId: { scope: voltage },
        transportStatus: "connected",
        sampleTimestampNs: timestamp,
      }, "*"), { voltage, timestamp: index * samplePeriodMs * 1_000_000 });
      await page.waitForTimeout(samplePeriodMs);
    }
    await page.waitForTimeout(35);
    fs.mkdirSync(path.dirname(screenshotPath), { recursive: true });
    const scene = page.locator(".canvas-content");
    const sceneBounds = await scene.boundingBox();
    const summary = await page.evaluate(() => ({
      title: document.querySelector(".visual-appbar")?.textContent?.trim() || document.title,
      mode: document.body.dataset.visualContext,
      operating: document.body.classList.contains("visual-operate"),
      displayText: document.querySelector('[data-component-id="display-voltage"]')?.textContent?.trim() || "",
      trendLabels: Array.from(document.querySelectorAll('[data-component-id="trend-voltage"] text')).map((element) => element.textContent?.trim() || ""),
      canvas: (() => {
        const box = document.querySelector(".canvas")?.getBoundingClientRect();
        return box ? { x: box.x, y: box.y, width: box.width, height: box.height } : null;
      })(),
      elements: Array.from(document.querySelectorAll(".canvas-content > *")).map((element) => ({
        id: element.getAttribute("data-component-id"),
        typeId: element.getAttribute("data-type-id"),
        bounds: (() => { const box = element.getBoundingClientRect(); return { x: box.x, y: box.y, width: box.width, height: box.height }; })(),
      })),
    }));
    const visualIds = new Set(visualDocument.pages.flatMap((visualPage) => visualPage.elements.map((element) => element.id)));
    const hmiBoxes = summary.elements.filter((element) => visualIds.has(element.id)).map((element) => element.bounds);
    const hmiClip = unionClip(hmiBoxes, viewport);
    await page.screenshot({ path: screenshotPath, clip: hmiClip, animations: "disabled" });
    // Compare the Dashboard against the actual HMI canvas viewport, after the
    // HMI app bar. Using the whole browser window made the two renderers fit
    // different available heights and produced a misleading scale mismatch.
    const dashboardViewport = { width: viewport.width, height: summary.canvas?.height || viewport.height };
    const dashboardPage = await browser.newPage({ viewport: dashboardViewport, deviceScaleFactor: 1 });
    await dashboardPage.addInitScript(({ samples: sequence, periodMs }) => {
      const started = performance.now();
      let lastSampleIndex = -1;
      (window).lazec = {
        getTelemetry: async () => {
          const index = Math.min(sequence.length - 1, Math.floor((performance.now() - started) / periodMs));
          const freshSamples = [];
          for (let sampleIndex = lastSampleIndex + 1; sampleIndex <= index; sampleIndex++) {
            freshSamples.push([sampleIndex * periodMs * 1_000_000, sequence[sampleIndex]]);
          }
          lastSampleIndex = Math.max(lastSampleIndex, index);
          return { output_1: sequence[index], _dashboardHistory: { output_1: [freshSamples] } };
        },
        setParameter: async () => undefined,
      };
    }, { samples, periodMs: samplePeriodMs });
    dashboardPage.on("pageerror", (error) => process.stderr.write(`Dashboard runtime error: ${error.stack || error}\n`));
    await dashboardPage.goto(`http://127.0.0.1:${address.port}/dashboard/index.html`, { waitUntil: "networkidle" });
    await dashboardPage.waitForSelector(".dashboard-stage", { timeout: 20_000 });
    await dashboardPage.waitForTimeout(samples.length * samplePeriodMs + 100);
    const dashboardStage = dashboardPage.locator(".dashboard-stage");
    const dashboardBounds = await dashboardStage.boundingBox();
    await dashboardStage.screenshot({ path: dashboardScreenshotPath, animations: "disabled" });
    const visualPage = visualDocument.pages.find((item) => item.id === visualDocument.startPageId);
    const dashboardVisuals = visualPage?.elements.map((element) => ({ id: element.id, ...element.visual })) || [];
    const dashboardSummary = await dashboardPage.evaluate((visuals) => ({
      readout: document.querySelector('[data-dashboard-readout="display-voltage"]')?.textContent || "",
      trendPoints: document.querySelector('[data-dashboard-trend="trend-voltage"]')?.getAttribute("points") || "",
      trendLabels: Array.from(document.querySelector('[data-dashboard-trend-layer]')?.querySelectorAll("text") || []).map((item) => item.textContent),
      visualBounds: (() => {
        const svg = document.querySelector(".dashboard-canvas");
        if (!svg) return [];
        const matrix = svg.getScreenCTM();
        return visuals.map((visual) => {
          const point = svg.createSVGPoint(); point.x = visual.x; point.y = visual.y;
          const origin = point.matrixTransform(matrix);
          const width = visual.binding?.trend && Number(visual.properties?.width) > 0 ? Math.min(visual.width, Number(visual.properties.width)) : visual.width;
          const height = visual.binding?.trend && Number(visual.properties?.height) > 0 ? Math.min(visual.height, Number(visual.properties.height)) : visual.height;
          return { x: origin.x, y: origin.y, width: width * Math.hypot(matrix.a, matrix.b), height: height * Math.hypot(matrix.c, matrix.d) };
        });
      })(),
    }), (() => {
      const runtimeSource = entries.get("runtime/dashboard-runtime.js").toString("utf8");
      const assignment = runtimeSource.split(/\r?\n/).find((line) => line.startsWith("const dashboard="));
      if (!assignment) throw new Error("Could not inspect the exported Dashboard runtime data.");
      const runtimeDashboard = JSON.parse(assignment.slice("const dashboard=".length, -1));
      return runtimeDashboard.pages.find((item) => item.id === runtimeDashboard.startPageId)?.visuals || [];
    })());
    const expectedReadout = `${Number(samples[samples.length - 1]).toFixed(2)} V`;
    if (!summary.displayText.includes(expectedReadout) || dashboardSummary.readout !== expectedReadout
      || !summary.trendLabels.includes("-30") || !dashboardSummary.trendLabels.includes("-30")
      || !dashboardSummary.trendPoints) {
      throw new Error(`The same-sample visual comparison did not render the expected readout/axes: ${JSON.stringify({ hmi: summary, dashboard: dashboardSummary })}`);
    }
    const dashboardClip = unionClip(dashboardSummary.visualBounds, viewport);
    await dashboardPage.screenshot({ path: dashboardScreenshotPath, clip: dashboardClip, animations: "disabled" });
    const report = { packagePath, seriesPath, seriesSource: seriesDocument?.source ?? "deterministic-synthetic", samples, samplePeriodMs, expectedReadout, screenshotPath, dashboardScreenshotPath, viewport, dashboardViewport, sceneBounds, hmiClip, dashboardBounds, dashboardClip, summary, dashboardSummary };
    fs.writeFileSync(screenshotPath.replace(/\.png$/i, ".json"), `${JSON.stringify(report, null, 2)}\n`);
    await dashboardPage.close();
    process.stdout.write(`${JSON.stringify(report, null, 2)}\n`);
  } finally {
    await browser.close();
    await new Promise((resolve) => server.close(resolve));
  }
}

main().catch((error) => {
  process.stderr.write(`${error instanceof Error ? error.stack : String(error)}\n`);
  process.exitCode = 1;
});
