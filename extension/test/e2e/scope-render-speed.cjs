const assert = require("node:assert/strict");
const fs = require("node:fs");
const http = require("node:http");
const path = require("node:path");
const { chromium } = require("@playwright/test");

const extensionPath = path.resolve(__dirname, "../..");
const outputPath = path.resolve(extensionPath, "../docs/auditoria/execucao/r09-global-speed-live/scope-render-speed.json");
const rates = [1, 1.5, 2, 2.5, 3, 0];
const mime = { ".html": "text/html", ".js": "text/javascript", ".css": "text/css" };

const server = http.createServer((request, response) => {
  const pathname = decodeURIComponent(new URL(request.url, "http://127.0.0.1").pathname);
  const target = path.resolve(extensionPath, `.${pathname}`);
  if (target !== extensionPath && !target.startsWith(`${extensionPath}${path.sep}`)) {
    response.writeHead(403).end(); return;
  }
  if (pathname === "/") {
    response.writeHead(200, { "content-type": "text/html; charset=utf-8" });
    response.end('<!doctype html><meta charset="utf-8"><main id="app"></main><script type="module" src="/out-webview/scope/main.js"></script>');
    return;
  }
  if (!fs.existsSync(target) || !fs.statSync(target).isFile()) { response.writeHead(404).end(); return; }
  response.writeHead(200, { "content-type": `${mime[path.extname(target)] ?? "application/octet-stream"}; charset=utf-8` });
  fs.createReadStream(target).pipe(response);
});

(async () => {
  await new Promise((resolve) => server.listen(0, "127.0.0.1", resolve));
  const address = server.address();
  const browser = await chromium.launch({ headless: true });
  const page = await browser.newPage({ viewport: { width: 1200, height: 700 } });
  await page.addInitScript(() => {
    window.__scopeHostMessages = [];
    window.acquireVsCodeApi = () => ({ postMessage: (message) => window.__scopeHostMessages.push(message) });
  });
  try {
    await page.goto(`http://127.0.0.1:${address.port}/`, { waitUntil: "networkidle" });
    await page.waitForFunction(() => window.__scopeHostMessages?.some((message) => message.type === "ready"));
    const results = [];
    for (let round = 0; round < 3; round++) {
      const roundRates = [...rates.slice(round), ...rates.slice(0, round)];
      for (const rate of roundRates) {
      const captureId = `render-${round}-${rate}`;
      const generation = 100 + round * rates.length + rates.indexOf(rate);
      await page.evaluate(({ captureId, generation }) => window.postMessage({
        type: "init", captureId, title: "Global speed render", channels: [{ id: "ch0", label: "signal" }],
        params: { AxesScaling: "Manual", YLimits: "[-2, 2]", ShowGrid: true,
          DataLoggingDecimateData: false, DataLoggingLimitDataPoints: false },
      }, "*"), { captureId, generation });
      await page.evaluate(() => new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve))));
      await page.evaluate(() => {
        window.__scopeHostMessages.length = 0;
        window.__scopeDrawLatencies = [];
        const plot = document.querySelector("svg.plot");
        const observer = new MutationObserver(() => {
          if (window.__lastScopeBatchSentAt !== undefined)
            window.__scopeDrawLatencies.push(performance.now() - window.__lastScopeBatchSentAt);
        });
        observer.observe(plot, { attributes: true, childList: true, subtree: true, attributeFilter: ["d"] });
        window.__scopeRenderObserver = observer;
      });

      const samplesPerBatch = 5000;
      const batchCount = 20;
      const intervalMs = rate === 0 ? 0 : 50 / rate;
      const wallMs = await page.evaluate(async ({ captureId, generation, samplesPerBatch, batchCount, intervalMs }) => {
        const wallStart = performance.now();
        for (let batchIndex = 0; batchIndex < batchCount; batchIndex++) {
          const fromSeq = batchIndex * samplesPerBatch;
          const tNs = Array.from({ length: samplesPerBatch }, (_, index) => (fromSeq + index + 1) * 10_000);
          const columns = [tNs.map((_time, index) => {
            const sample = fromSeq + index;
            return Math.sin(sample * 0.071) + 0.2 * Math.sin(sample * 0.013);
          })];
          window.postMessage({ type: "delta", captureId, batchId: batchIndex + 1, generation,
            fromSeq, toSeq: fromSeq + samplesPerBatch, fromEventSeq: 0, nextEventSeq: 0,
            tNs, columns, events: [] }, "*");
          if (batchIndex + 1 === batchCount) window.__lastScopeBatchSentAt = performance.now();
          if (intervalMs > 0) await new Promise((resolve) => setTimeout(resolve, intervalMs));
        }
        if (intervalMs === 0) await new Promise((resolve) => requestAnimationFrame(resolve));
        return performance.now() - wallStart;
      }, { captureId, generation, samplesPerBatch, batchCount, intervalMs });
      await page.waitForFunction(() => document.querySelector(".status")?.textContent?.includes("100000 amostras"), null, { timeout: 10000 });
      const details = await page.evaluate(() => {
        const path = document.querySelector("svg.plot path");
        window.__scopeRenderObserver?.disconnect();
        return {
          status: document.querySelector(".status")?.textContent ?? "",
          acknowledged: window.__scopeHostMessages.filter((message) => message.type === "seriesProcessed").length,
          lastAck: window.__scopeHostMessages.filter((message) => message.type === "seriesProcessed").at(-1)?.toSeq ?? 0,
          pathCommands: (path?.getAttribute("d")?.match(/[ML]/g) ?? []).length,
          renderLatencyMs: window.__scopeDrawLatencies.at(-1) ?? null,
        };
      });
      assert.equal(details.acknowledged, batchCount, `${rate}x: every processed batch must be acknowledged`);
      assert.equal(details.lastAck, 100000, `${rate}x: final receipt covers all 100000 samples`);
      assert.ok(details.pathCommands >= 500, `${rate}x: real SVG plot was drawn (${details.pathCommands} commands)`);
      assert.ok(details.renderLatencyMs !== null && details.renderLatencyMs < 100,
        `${rate}x: final batch painted in the next few frames (${details.renderLatencyMs} ms)`);
      results.push({ round, requestedFactor: rate, virtualNs: 1_000_000_000, inputSampleHz: 100_000, wallMs,
        achievedFactor: 1_000 / wallMs, ...details });
      }
    }
    const medianByFactor = Object.fromEntries(rates.map((rate) => {
      const values = results.filter((run) => run.requestedFactor === rate).map((run) => run.achievedFactor).sort((a, b) => a - b);
      return [String(rate), values[Math.floor(values.length / 2)]];
    }));
    fs.mkdirSync(path.dirname(outputPath), { recursive: true });
    fs.writeFileSync(outputPath, `${JSON.stringify({ passed: true, renderer: "Scope webview + XYChart in Chromium",
      sampleCountPerRun: 100_000, sampleRateHz: 100_000, batchCountPerRun: 20,
      repetitionsPerFactor: 3, medianByFactor,
      cadence: "50 ms virtual batches paced at each requested factor; Livre unpaced",
      rates: results }, null, 2)}\n`);
    console.log(JSON.stringify(results, null, 2));
  } finally {
    await browser.close();
    await new Promise((resolve) => server.close(resolve));
  }
})().catch((error) => { console.error(error); process.exitCode = 1; });
