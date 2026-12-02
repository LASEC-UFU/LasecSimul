#!/usr/bin/env node
"use strict";

// Cross-repository acceptance fixture. It uses the production catalog, installed Core metadata,
// HMI renderer, .lsproj projector and package exporter; the destination is the SlideFlow test tree.
const fs = require("fs");
const os = require("os");
const path = require("path");
const { randomUUID } = require("crypto");

const extensionRoot = path.resolve(__dirname, "..");
const destination = process.argv[2] || path.resolve(extensionRoot, "..", "..", "LasecSlideFlow", "integration_test", "fixtures");

const { CoreClient } = require("../out/ipc/CoreClient");
const { CoreProcess } = require("../out/ipc/CoreProcess");
const { resolveCoreExecutablePath } = require("../out/core/coreExecutable");
const { loadUnifiedCatalog } = require("../out/catalog/UnifiedCatalog");
const { mergePropertySchemas } = require("../out/catalog/catalogMerge");
const { pinsForCatalogTypeId } = require("../out/catalog/componentPins");
const { createEmptyProject } = require("../out/project/ProjectTypes");
const { dashboardComponentResolver } = require("../out/dashboard/dashboardComponentResolver");
const { projectDashboardModel } = require("../out/dashboard/DashboardModelProjector");
const { buildDashboardVisualRuntime } = require("../out/dashboard/DashboardVisualRuntime");
const { exportDashboardPackage } = require("../out/dashboard/DashboardPackageExporter");

function findInstalledExtension() {
  const user = process.env.USERPROFILE || os.homedir();
  const roots = [
    path.join(user, ".vscode", "extensions"),
    path.join(user, ".vscode-insiders", "extensions"),
    path.join(user, ".vscode-oss", "extensions"),
    ...["Code", "Code - Insiders", "VSCodium"].map((name) => path.join(process.env.APPDATA || "", name, "extensions")),
  ];
  const matches = [];
  for (const root of roots) {
    if (!fs.existsSync(root)) continue;
    for (const entry of fs.readdirSync(root, { withFileTypes: true })) {
      if (!entry.isDirectory() || !entry.name.toLowerCase().startsWith("josuemoraisgh.lasecsimul-")) continue;
      const extensionPath = path.join(root, entry.name);
      try {
        const metadata = JSON.parse(fs.readFileSync(path.join(extensionPath, "package.json"), "utf8"));
        if (metadata.publisher === "josuemoraisgh" && metadata.name === "lasecsimul") matches.push({ extensionPath, version: metadata.version || "0" });
      } catch { /* Ignore incomplete extension installations. */ }
    }
  }
  matches.sort((a, b) => b.version.localeCompare(a.version, undefined, { numeric: true }));
  return matches[0]?.extensionPath;
}

function component(id, typeId, properties, label) {
  return { id, typeId, properties, label };
}

async function main() {
  const installedExtension = findInstalledExtension();
  if (!installedExtension) throw new Error("Install LasecSimul in VS Code before generating this fixture.");
  const executablePath = resolveCoreExecutablePath(installedExtension);
  if (!fs.existsSync(executablePath)) throw new Error(`Installed LasecSimul Core was not found: ${executablePath}`);

  const pipeName = `lasecsimul-dashboard-fixture-${process.pid}-${randomUUID().slice(0, 8)}`;
  const coreProcess = new CoreProcess({ executablePath, pipeName, cwd: installedExtension });
  const coreClient = new CoreClient(pipeName, { requestTimeoutMs: 15_000 });
  coreProcess.start();
  try {
    await coreClient.start();
    const coreSchemas = await coreClient.getPropertySchemas("pt-BR");
    const loaded = loadUnifiedCatalog(extensionRoot, "pt-BR");
    const catalog = mergePropertySchemas(
      loaded.catalog,
      coreSchemas.schemasByTypeId,
      coreSchemas.readoutFormatByTypeId,
      coreSchemas.interactionKindByTypeId,
      coreSchemas.pinIdsByTypeId,
      coreSchemas.serialPortsByTypeId,
    );
    for (const typeId of ["sources.dc_voltage", "passive.resistor", "passive.capacitor", "other.ground", "meters.oscope", "graphics.value_display", "graphics.math.trend", "graphics.slider", "graphics.numeric_input", "outputs.led"]) {
      if (!catalog.some((entry) => entry.typeId === typeId)) throw new Error(`Installed catalog is missing ${typeId}.`);
    }

    const project = createEmptyProject();
    project.components = [
      component("source", "sources.dc_voltage", { voltage: 5 }, "Fonte CC"),
      component("resistor", "passive.resistor", { resistance: 1000 }, "Resistor"),
      component("capacitor", "passive.capacitor", { capacitance: 1e-6 }, "Capacitor"),
      component("ground", "other.ground", {}, "Terra"),
      component("scope", "meters.oscope", { inputMode: "single", tracks: 4, sampleIntervalNs: 100000000 }, "Osciloscópio"),
      component("mode-indicator", "outputs.led", { color: "Yellow" }, "Modo indicador"),
    ];
    project.simulationSettings = { initialStepSeconds: 1e-6, integrationMethod: "trapezoidal" };
    const wire = (id, a, aPin, b, bPin) => ({
      id,
      from: { kind: "port", componentId: a, pinId: aPin },
      to: { kind: "port", componentId: b, pinId: bPin },
      vertices: [],
    });
    project.topology = {
      revision: 1,
      nodes: [],
      conductors: [
        wire("w-source-r", "source", "pin-1", "resistor", "pin-1"),
        wire("w-r-c", "resistor", "pin-2", "capacitor", "pin-1"),
        wire("w-c-ground", "capacitor", "pin-2", "ground", "pin"),
        wire("w-source-ground", "source", "pin-2", "ground", "pin"),
        wire("w-scope", "resistor", "pin-2", "scope", "pin-1"),
      ],
    };
    const pageId = "page-operation";
    const document = {
      schemaVersion: 1,
      id: "screen-core-e2e",
      kind: "screen",
      title: "LasecSimul Core e2e",
      presentation: { fullscreenContext: "hmi" },
      startPageId: pageId,
      pages: [{
        id: pageId,
        name: "Operação",
        width: 960,
        height: 540,
        elements: [
          { id: "display-voltage", typeId: "graphics.value_display", properties: { label: "Tensão", bindSource: "scope", bindChannel: 0, bindUnit: "V", bindDecimals: 2, bindMin: 0, bindMax: 10 }, visual: { x: 40, y: 40, width: 220, height: 90 } },
          { id: "trend-voltage", typeId: "graphics.math.trend", properties: { title: "Tendência de tensão", bindSource: "scope", bindChannel: 0, bindUnit: "V" }, visual: { x: 300, y: 40, width: 580, height: 300 } },
          { id: "voltage-setpoint", typeId: "graphics.slider", properties: { title: "Setpoint da fonte", actionTarget: "source", actionProperty: "voltage", actionMode: "set", actionMin: 0, actionMax: 12, actionStep: 0.5, actionValue: "8" }, visual: { x: 40, y: 180, width: 220, height: 44 } },
          { id: "mode-combobox", typeId: "graphics.numeric_input", properties: { title: "Modo do indicador", actionTarget: "mode-indicator", actionProperty: "color" }, visual: { x: 40, y: 250, width: 220, height: 44 } },
        ],
      }],
    };
    const visual = buildDashboardVisualRuntime(document, project, catalog, ["pause", "resume", "reset", "step"]);
    const coreModel = projectDashboardModel(project, dashboardComponentResolver({ catalog }));
    const manifest = JSON.parse(fs.readFileSync(path.join(extensionRoot, "package.json"), "utf8"));
    const archive = await exportDashboardPackage({
      name: document.title,
      description: "Cross-repository integration fixture generated through the LasecSimul dashboard exporter.",
      authoringToolVersion: manifest.version,
      packageId: "lasecsimul-core-cross-repository-fixture",
      visualDocument: document,
      simulationProject: project,
      coreModel,
      runtimeJs: visual.runtimeJs,
      runtimeCss: visual.runtimeCss,
      previewPng: visual.previewPng,
      policy: visual.policy,
      validateSimulationSnapshot: (candidate) => {
        if (candidate.schemaVersion !== 2 || !Array.isArray(candidate.components) || !candidate.topology) throw new Error("Invalid fixture project snapshot.");
      },
      validateVisualDocument: (candidate) => {
        if (candidate.id !== document.id || candidate.kind !== "screen") throw new Error("Invalid fixture HMI document.");
      },
    });
    fs.mkdirSync(destination, { recursive: true });
    const output = path.join(destination, "lasecsimul-core-dashboard.lazecdashboard");
    fs.writeFileSync(output, archive);
    process.stdout.write(`Wrote ${output} (${archive.length} bytes) using LasecSimul ${manifest.version} and the installed Core.\n`);
  } finally {
    await coreClient.stop();
    coreProcess.kill();
  }
}

main().catch((error) => {
  process.stderr.write(`${error instanceof Error ? error.stack : String(error)}\n`);
  process.exitCode = 1;
});
