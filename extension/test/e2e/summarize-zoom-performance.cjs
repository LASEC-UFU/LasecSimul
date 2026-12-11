// Resume os relatórios de `measure-zoom-performance.cjs` numa tabela Markdown (uma linha por medição).
//   node test/e2e/summarize-zoom-performance.cjs <rótulo> [<rótulo> ...]
const fs = require("fs");
const path = require("path");

const root = path.resolve(__dirname, "artifacts/zoom-performance");
const labels = process.argv.slice(2);
const rows = [];
for (const label of labels) {
  const file = path.join(root, label, "report.json");
  if (!fs.existsSync(file)) { console.error(`sem relatório: ${file}`); continue; }
  const report = JSON.parse(fs.readFileSync(file, "utf8"));
  const seen = new Set();
  for (const m of report.measurements) {
    // A repetição final do baseline só mede deriva; fica fora da tabela.
    const key = `${m.phase}/${m.variant}/${m.gesture}`;
    if (seen.has(key)) continue;
    seen.add(key);
    const main = m.trace.mainThreadMs || {};
    const windowMs = m.trace.windowMs || m.gestureMs;
    const pct = (ms) => (ms === undefined ? "-" : `${Math.round((ms / windowMs) * 100)}%`);
    rows.push([
      label, report.cpus ? `${report.gpuMode}, ${report.cpus} núcleos` : report.gpuMode, m.phase, m.gesture ? m.variant : "ocioso (sem gesto)",
      m.gesture ? m.framesPerSecond : "-",
      m.gesture ? (m.trace.eventLatencyMs.p95 ?? "-") : "-",
      m.gesture ? (m.wheelAckMs.p95 ?? "-") : "-",
      pct((main.script || 0) + (main.parse || 0)), pct(main.layout), pct(main.waitCompositor),
      m.trace.rasterTasks.sum !== undefined ? Math.round(m.trace.rasterTasks.sum) : 0,
      m.cpuCores ? m.cpuCores.total : "-",
      m.cpuCores ? `${m.cpuCores.renderers ?? 0}/${m.cpuCores.gpu ?? 0}` : "-",
    ]);
  }
}
const header = ["cena", "GPU", "fase", "variante", "quadros/s", "roda→tela p95 (ms)", "ack da roda p95 (ms)",
  "thread principal: script+parse", "layout", "esperando raster", "raster (ms CPU)", "CPU total (núcleos)", "renderer/GPU (núcleos)"];
console.log(`| ${header.join(" | ")} |`);
console.log(`|${header.map(() => "---").join("|")}|`);
for (const row of rows) console.log(`| ${row.join(" | ")} |`);
