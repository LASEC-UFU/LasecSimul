#!/usr/bin/env node
"use strict";

// Small deterministic cross-repository fixture for the offline Lab activity path.
const fs = require("fs");
const path = require("path");
const { PNG } = require("pngjs");
const { Resvg } = require("@resvg/resvg-js");
const { defaultActivities, isProcessActivity } = require("../out/ui/webview/lab/activity");
const { labActivityPage } = require("../out/ui/webview/labPages");
const { buildCalculusLabDashboardRuntime } = require("../out/dashboard/CalculusLabDashboardRuntime");
const { exportDashboardPackage } = require("../out/dashboard/DashboardPackageExporter");
const extensionRoot = path.resolve(__dirname, "..");
const destination = process.argv[2] || path.resolve(extensionRoot, "..", "..", "LasecSlideFlow", "integration_test", "fixtures");

async function main() {
  const activities = defaultActivities().filter((activity) => !isProcessActivity(activity));
  const pages = activities.map((activity, index) => labActivityPage(activity, `fixture-${index}`));
  const document = {
    schemaVersion: 1,
    id: "calculus-lab-static-fixture",
    kind: "screen",
    title: "Laboratório de Cálculo",
    presentation: { fullscreenContext: "lab", defaultContext: "lab", startInOperation: true },
    startPageId: pages[0].id,
    pages,
  };
  const runtime = buildCalculusLabDashboardRuntime(extensionRoot, activities);
  const png = new Resvg('<svg xmlns="http://www.w3.org/2000/svg" width="960" height="540"><rect width="100%" height="100%" fill="#101820"/><text x="48" y="100" fill="#fff" font-size="42">Laboratório de Cálculo</text><text x="48" y="160" fill="#cbd5e1" font-size="24">Funções · Limites · Eixo</text></svg>').render().asPng();
  const transparent = new PNG({ width: 1, height: 1 });
  transparent.data.fill(0);
  const manifest = JSON.parse(fs.readFileSync(path.join(extensionRoot, "package.json"), "utf8"));
  const archive = await exportDashboardPackage({
    name: document.title,
    description: "Fixture para testar as atividades matemáticas estáticas do Laboratório no PowerPoint.",
    authoringToolVersion: manifest.version,
    packageId: "calculus-lab-static-fixture-v1",
    runtimeMode: "offline-interactive",
    visualDocument: document,
    simulationProject: {},
    coreModel: { components: [], wires: [], workspace: [], simulationConfig: {} },
    runtimeJs: runtime.runtimeJs,
    runtimeCss: runtime.runtimeCss,
    assets: runtime.assets,
    previewPng: png.length ? png : PNG.sync.write(transparent),
    policy: { parameters: {}, outputs: {}, capabilities: [] },
    validateSimulationSnapshot: () => undefined,
    validateVisualDocument: (candidate) => { if (candidate.id !== document.id) throw new Error("Unexpected fixture document."); },
  });
  fs.mkdirSync(destination, { recursive: true });
  const output = path.join(destination, "calculus-lab-static.lazecdashboard");
  fs.writeFileSync(output, archive);
  process.stdout.write(`Wrote ${output} (${archive.length} bytes) with ${activities.length} offline activities.\n`);
}

main().catch((error) => {
  process.stderr.write(`${error instanceof Error ? error.stack : String(error)}\n`);
  process.exitCode = 1;
});
