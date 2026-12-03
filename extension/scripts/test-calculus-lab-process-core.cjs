#!/usr/bin/env node
"use strict";

// Exercises the exact Core model and process allowlist exported for SlideFlow.
const fs = require("fs");
const path = require("path");
const yauzl = require("yauzl");
const extensionRoot = path.resolve(__dirname, "..");
const repoRoot = path.resolve(extensionRoot, "..");
const packagePath = path.resolve(extensionRoot, "..", "..", "LasecSlideFlow", "integration_test", "fixtures", "calculus-lab-tank-process.lazecdashboard");
const { CoreClient } = require("../out/ipc/CoreClient");
const { CoreProcess } = require("../out/ipc/CoreProcess");
const { resolveCoreExecutablePath } = require("../out/core/coreExecutable");
const { materializeEmbeddedSubcircuit } = require("../out/project/embeddedSubcircuits");
const { SeriesStore } = require("../out/lab/SeriesStore");

function readZipEntry(zipPath, target) {
  return new Promise((resolve, reject) => {
    yauzl.open(zipPath, { lazyEntries: true }, (error, zip) => {
      if (error || !zip) return reject(error || new Error("Could not open dashboard ZIP."));
      zip.readEntry();
      zip.on("entry", (entry) => {
        if (entry.fileName !== target) return zip.readEntry();
        zip.openReadStream(entry, (streamError, stream) => {
          if (streamError || !stream) return reject(streamError || new Error(`Could not read ${target}.`));
          const chunks = [];
          stream.on("data", (chunk) => chunks.push(chunk));
          stream.on("error", reject);
          stream.on("end", () => resolve(Buffer.concat(chunks)));
        });
      });
      zip.on("end", () => reject(new Error(`Missing package entry: ${target}`)));
      zip.on("error", reject);
    });
  });
}

async function main() {
  if (!fs.existsSync(packagePath)) throw new Error("Export the Lab process fixture before this test.");
  const manifest = JSON.parse((await readZipEntry(packagePath, "manifest.json")).toString("utf8"));
  const model = JSON.parse((await readZipEntry(packagePath, "simulation/core-model.json")).toString("utf8"));
  const contract = manifest.extensions?.["lasecsimul.calculus-lab.v1"]?.processes?.[0];
  if (!contract || manifest.capabilities?.includes("lab-process") !== true) throw new Error("The fixture is missing its declared Lab process contract.");

  const pipeName = `lasecsimul-lab-pptx-${process.pid}`;
  const corePath = resolveCoreExecutablePath(extensionRoot);
  const processManager = new CoreProcess({ executablePath: corePath, pipeName, cwd: repoRoot });
  const client = new CoreClient(pipeName, { requestTimeoutMs: 60_000 });
  processManager.start();
  try {
    await client.start();
    await client.loadDeviceLibrary(path.join(repoRoot, "subcircuits", "library.json"));
    for (const definition of model.subcircuits) {
      const { faceplate: _faceplate, origin: _origin, ...runtimeDefinition } = definition;
      await client.registerAdhocSubcircuitDefinition(materializeEmbeddedSubcircuit(runtimeDefinition), { replace: true });
    }
    await client.setSimulationConfig(model.simulationConfig || {});
    await client.setModelWorkspace(model.workspace || []);
    const component = model.components.find((item) => item.id === contract.componentId);
    if (!component || component.typeId !== contract.componentTypeId && !component.typeId.startsWith("subsystem.")) {
      throw new Error("The Lab process binding does not resolve to the embedded plant component.");
    }
    const created = await client.addComponent(component.typeId, component.properties, component.pins, component.instanceName);
    const children = new Map();
    for (const channel of contract.series) {
      if (!children.has(channel.localId)) children.set(channel.localId, await client.getSubcircuitChildInstanceId(created.instanceId, channel.localId));
    }
    const series = new SeriesStore(await client.subscribeSeries(contract.series.map((channel) => ({ instanceId: children.get(channel.localId), port: channel.port })), { periodNs: contract.periodNs }), contract.series.map((channel) => channel.id));
    for (const [id, value] of Object.entries(contract.initialValues)) {
      const parameter = contract.parameters.find((item) => item.id === id);
      if (!parameter || parameter.writeKind !== "direct") throw new Error(`Fixture test does not support initial parameter ${id}.`);
      await client.setSubcircuitChildProperty(created.instanceId, parameter.localId, parameter.property, value);
    }
    await client.step(1_000_000_000);
    const frame = await client.getTelemetryFrame({ items: [], probes: [], series: [series.request()] });
    const chunk = frame.series[0];
    if (!chunk || chunk.missing || chunk.tNs.length < 2) throw new Error("Core did not produce Lab process samples.");
    series.ingest(chunk);
    const volume = series.column("V");
    if (!volume.length || !volume.every(Number.isFinite) || Math.abs(volume[volume.length - 1] - 20.6) > 1e-6) {
      throw new Error(`Unexpected tank volume after 1 s: ${volume.at(-1)}.`);
    }
    const applied = await client.setSubcircuitChildProperty(created.instanceId, "c_qin", "value", 1.5);
    if (typeof applied.appliedAtNs !== "number") throw new Error("Core did not timestamp the live parameter update.");
    await client.step(100_000_000);
    const next = await client.getTelemetryFrame({ items: [], probes: [], series: [series.request()] });
    series.ingest(next.series[0]);
    if (!series.events.some((event) => event.kind === "parameter" && event.tNs === applied.appliedAtNs)) {
      throw new Error("The process series did not preserve the parameter event timestamp.");
    }
    await client.unsubscribeSeries(series.subscriptionId);
    process.stdout.write(`PASS: exported package model produced ${series.length} rows; qIn event recorded at ${applied.appliedAtNs} ns.\n`);
  } finally {
    await client.stop().catch(() => undefined);
    processManager.kill();
  }
}

main().catch((error) => {
  process.stderr.write(`${error instanceof Error ? error.stack : String(error)}\n`);
  process.exitCode = 1;
});
