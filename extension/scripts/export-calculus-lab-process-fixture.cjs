#!/usr/bin/env node
"use strict";

// Cross-repository package for exercising a live Lab process activity in SlideFlow/PowerPoint.
const fs = require("fs");
const path = require("path");
const { Resvg } = require("@resvg/resvg-js");
const extensionRoot = path.resolve(__dirname, "..");
const repoRoot = path.resolve(extensionRoot, "..");
const destination = process.argv[2] || path.resolve(repoRoot, "..", "LasecSlideFlow", "integration_test", "fixtures");

const { defaultTankActivity, defaultFirstOrderActivity, defaultSensorActivity } = require("../out/ui/webview/lab/activity");
const { labActivityPage } = require("../out/ui/webview/labPages");
const { buildCalculusLabDashboardRuntime } = require("../out/dashboard/CalculusLabDashboardRuntime");
const { exportDashboardPackage } = require("../out/dashboard/DashboardPackageExporter");

async function main() {
  const project = JSON.parse(fs.readFileSync(path.join(repoRoot, "examples", "calculo", "laboratorio-calculo.lsproj"), "utf8"));
  const componentByType = new Map([
    ["tank", "tanque-lab"],
    ["firstOrder", "primeira-ordem-lab"],
    ["sensor", "sensor-lab"],
  ]);
  const definitions = project.subsystems.filter((item) => componentByType.has(item.origin?.typeId === "subcircuits.process.hydraulic_tank" ? "tank" : item.origin?.typeId === "subcircuits.process.first_order_lab" ? "firstOrder" : item.origin?.typeId === "subcircuits.process.sensor_4_20" ? "sensor" : ""));
  if (definitions.length !== 3) throw new Error("The example project must embed tank, first-order and sensor subsystems.");
  const activities = [
    { ...defaultTankActivity(), plantComponentId: componentByType.get("tank") },
    { ...defaultFirstOrderActivity(), plantComponentId: componentByType.get("firstOrder") },
    { ...defaultSensorActivity(), plantComponentId: componentByType.get("sensor") },
  ];
  const pages = activities.map((activity, index) => labActivityPage(activity, `-pptx-process-fixture-${index}`));
  const visualDocument = {
    schemaVersion: 1,
    id: "calculus-lab-process-fixture",
    kind: "screen",
    title: "Laboratório de Cálculo — Tanque (Core real)",
    presentation: { fullscreenContext: "lab", defaultContext: "lab", startInOperation: true },
    startPageId: pages[0].id,
    pages,
  };
  const runtime = buildCalculusLabDashboardRuntime(extensionRoot, activities);
  const componentIds = new Set(componentByType.values());
  const simulationProject = {
    ...project,
    components: project.components.filter((item) => componentIds.has(item.id)),
    topology: { revision: project.topology.revision, nodes: [], conductors: [] },
    visualDocuments: [visualDocument],
    subsystems: definitions,
  };
  const coreModel = {
    components: definitions.map((definition) => {
      const typeKey = definition.origin.typeId === "subcircuits.process.hydraulic_tank" ? "tank" : definition.origin.typeId === "subcircuits.process.first_order_lab" ? "firstOrder" : "sensor";
      return {
        id: componentByType.get(typeKey),
        typeId: definition.typeId,
        properties: {},
        pins: (definition.interface ?? []).map((pin) => ({ id: pin.pinId, x: 0, y: 0 })),
        instanceName: definition.name,
      };
    }),
    wires: [],
    subcircuits: definitions.map(({ faceplate: _faceplate, origin: _origin, ...runtimeDefinition }) => runtimeDefinition),
    workspace: [],
    simulationConfig: {},
  };
  const packageJson = JSON.parse(fs.readFileSync(path.join(extensionRoot, "package.json"), "utf8"));
  const previewPng = new Resvg('<svg xmlns="http://www.w3.org/2000/svg" width="960" height="540"><rect width="100%" height="100%" fill="#101820"/><text x="48" y="100" fill="#fff" font-size="42">Laboratório de Cálculo</text><text x="48" y="160" fill="#cbd5e1" font-size="24">Tanque — execução no Core instalado</text></svg>').render().asPng();
  const archive = await exportDashboardPackage({
    name: visualDocument.title,
    description: "Fixture de integração: Tanque, Primeira ordem e Sensor conduzidos pelo Core, com os processos e bundle do Laboratório embutidos.",
    authoringToolVersion: packageJson.version,
    packageId: "calculus-lab-tank-process-fixture-v1",
    visualDocument,
    simulationProject,
    coreModel,
    runtimeJs: runtime.runtimeJs,
    runtimeCss: runtime.runtimeCss,
    assets: runtime.assets,
    previewPng,
    extensions: { "lasecsimul.calculus-lab.v1": { schemaVersion: 1, processes: runtime.processBindings } },
    policy: { parameters: {}, outputs: {}, capabilities: ["pause", "resume", "reset"] },
    validateSimulationSnapshot: (candidate) => {
      if (candidate.schemaVersion !== 2 || !Array.isArray(candidate.components) || candidate.components.length !== 3) throw new Error("Invalid process fixture project snapshot.");
    },
    validateVisualDocument: (candidate) => {
      if (candidate.id !== visualDocument.id || candidate.pages.length !== 3) throw new Error("Invalid process fixture visual document.");
    },
  });
  fs.mkdirSync(destination, { recursive: true });
  const output = path.join(destination, "calculus-lab-tank-process.lazecdashboard");
  fs.writeFileSync(output, archive);
  process.stdout.write(`Wrote ${output} (${archive.length} bytes); embeds the Core plant, allowlisted parameters and official Lab bundle.\n`);
}

main().catch((error) => {
  process.stderr.write(`${error instanceof Error ? error.stack : String(error)}\n`);
  process.exitCode = 1;
});
