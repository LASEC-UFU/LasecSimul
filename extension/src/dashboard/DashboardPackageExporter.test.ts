import { PNG } from "pngjs";
import * as yauzl from "yauzl";
import { createEmptyProject } from "../project/ProjectTypes";
import type { VisualDocument } from "../ui/webview/visualDocument";
import { DashboardPackageExportInput, exportDashboardPackage } from "./DashboardPackageExporter";
import { createTestRunner, assert } from "../ipc/testSupport/MockCoreServer";

const { test, finish } = createTestRunner("Dashboard package export");

function input(): DashboardPackageExportInput {
  const project = createEmptyProject();
  const document: VisualDocument = {
    schemaVersion: 1, id: "screen-1", kind: "screen", title: "Test",
    presentation: { fullscreenContext: "hmi" }, startPageId: "page-1",
    auditExceptions: [{ id: "a1", findingKey: "f", ruleId: "R", pageId: "page-1", action: "accepted", reviewer: "private reviewer", reason: "internal review", recordedAt: "2026-10-10T12:00:00.000Z" }],
    pages: [{ id: "page-1", name: "Page 1", width: 960, height: 540, elements: [
      { id: "label-1", typeId: "graphics.text", properties: { text: "Level" }, visual: { x: 10, y: 10, width: 120, height: 40 } },
    ] }],
  };
  const png = new PNG({ width: 2, height: 2 });
  png.data.fill(255);
  return {
    name: "Test Dashboard", authoringToolVersion: "0.0.test", visualDocument: document,
    simulationProject: project, coreModel: { components: [], wires: [], workspace: [], simulationConfig: {} },
    runtimeJs: Buffer.from("window.parent.postMessage({type:'ready'}, '*');"),
    runtimeCss: Buffer.from("html,body,#dashboard{width:100%;height:100%;margin:0}"),
    previewPng: PNG.sync.write(png), policy: { parameters: {}, outputs: {}, capabilities: [] },
    validateSimulationSnapshot: () => undefined,
    validateVisualDocument: () => undefined,
    assets: [{ path: "assets/repetitive.bin", mediaType: "application/octet-stream", bytes: Buffer.alloc(256 * 1024) }],
  };
}

async function readArchive(bytes: Buffer): Promise<Map<string, Buffer>> {
  return new Promise((resolve, reject) => {
    yauzl.fromBuffer(bytes, { lazyEntries: true }, (error, zip) => {
      if (error || !zip) { reject(error ?? new Error("ZIP open failed")); return; }
      const files = new Map<string, Buffer>();
      zip.on("error", reject);
      zip.on("entry", (entry) => {
        if (entry.uncompressedSize > 0 && (entry.compressedSize === 0 || entry.uncompressedSize / entry.compressedSize > 100)) {
          reject(new Error(`Archive compression ratio exceeds reader limit: ${entry.fileName}`));
          return;
        }
        zip.openReadStream(entry, (streamError, stream) => {
          if (streamError || !stream) { reject(streamError ?? new Error("ZIP entry open failed")); return; }
          const chunks: Buffer[] = [];
          stream.on("data", (chunk: Buffer) => chunks.push(Buffer.from(chunk)));
          stream.on("error", reject);
          stream.on("end", () => { files.set(entry.fileName, Buffer.concat(chunks)); zip.readEntry(); });
        });
      });
      zip.on("end", () => resolve(files));
      zip.readEntry();
    });
  });
}

(async () => {
  await test("writes a SlideFlow-compatible package with local CSP and content hashes", async () => {
    const archive = await exportDashboardPackage(input());
    assert(archive.subarray(0, 2).toString("ascii") === "PK", "export should be a ZIP archive");
    const files = await readArchive(archive);
    const manifest = JSON.parse(files.get("manifest.json")!.toString("utf8")) as Record<string, unknown>;
    assert(manifest.format === "lazec-interactive-dashboard" && manifest.formatVersion === 1, "v1 format header should match SlideFlow");
    assert(manifest.entryPoint === "index.html" && manifest.mode === "lasecsimul-core", "runtime entry and Core mode should be declared");
    const simulation = manifest.simulation as Record<string, unknown>;
    assert(simulation.coreModelSchemaVersion === 1 && simulation.minimumProtocolVersion === 2, "resolved Core model and IPC compatibility versions should be declared");
    assert(files.has("simulation/model.lsproj") && files.has("simulation/core-model.json") && files.has("visual/document.json") && files.has("preview.png"), "portable source model, resolved Core model, visual document and fallback must be included");
    const visualDocument = JSON.parse(files.get("visual/document.json")!.toString("utf8")) as Record<string, unknown>;
    assert(!("auditExceptions" in visualDocument) && !("auditRuleProfile" in visualDocument), "private authoring audit metadata must not be exported");
    const html = files.get("index.html")!.toString("utf8");
    assert(html.includes("default-src 'none'") && html.includes("script-src 'self'") && !html.includes("https://"), "entry HTML must be local-only and CSP restricted");
    const declared = manifest.files as Array<{ path: string; size: number; sha256: string }>;
    for (const item of declared) {
      const content = files.get(item.path)!;
      assert(content.length === item.size, `size should match for ${item.path}`);
      const { createHash } = await import("crypto");
      assert(createHash("sha256").update(content).digest("hex") === item.sha256, `hash should match for ${item.path}`);
    }
  });

  await test("exports an offline Lab activity without a simulation model", async () => {
    const archive = await exportDashboardPackage({ ...input(), runtimeMode: "offline-interactive" });
    const files = await readArchive(archive);
    const manifest = JSON.parse(files.get("manifest.json")!.toString("utf8")) as Record<string, unknown>;
    assert(manifest.mode === "offline-interactive", "static Lab packages must not require the Core provider");
    assert((manifest.source as Record<string, unknown>).exportProfile === "calculus-lab-static-v1", "offline Lab packages identify the export profile");
    assert(!files.has("simulation/model.lsproj") && !files.has("simulation/core-model.json"), "offline activities do not carry an unused simulation model");
  });

  await test("refuses external component dependencies and unsafe asset paths", async () => {
    const project = createEmptyProject();
    project.components = [{
      id: "sub-1", typeId: "subsystem.external", properties: {},
      subcircuitRef: { path: "../private.lssubcircuit" },
    }];
    let rejectedExternal = false;
    try { await exportDashboardPackage({ ...input(), simulationProject: project }); } catch { rejectedExternal = true; }
    assert(rejectedExternal, "external subcircuit references must not leave the source machine");

    const embeddedSubsystemProject = createEmptyProject();
    embeddedSubsystemProject.components = [{
      id: "sub-embedded", typeId: "subsystem.test", properties: {},
      subcircuitRef: { path: "embedded/test.lssubcircuit", embedded: { components: [], wires: [] } },
    }];
    let rejectedUnmaterializedSubsystem = false;
    try { await exportDashboardPackage({ ...input(), simulationProject: embeddedSubsystemProject }); } catch { rejectedUnmaterializedSubsystem = true; }
    assert(rejectedUnmaterializedSubsystem, "embedded subsystems must be refused until their definitions are registered in the isolated Core");

    let rejectedInvalidCorePins = false;
    try {
      await exportDashboardPackage({ ...input(), coreModel: {
        components: [{ id: "c1", typeId: "other.ground", properties: {}, pins: [{ id: "p1", x: 0, y: 0 }] }],
        wires: [{ from: { componentId: "c1", pinId: "missing" }, to: { componentId: "c1", pinId: "p1" } }],
      } });
    } catch { rejectedInvalidCorePins = true; }
    assert(rejectedInvalidCorePins, "Core models with unresolved pins must be refused");

    let rejectedPath = false;
    try { await exportDashboardPackage({ ...input(), assets: [{ path: "assets/../../secret", mediaType: "text/plain", bytes: Buffer.from("x") }] }); } catch { rejectedPath = true; }
    assert(rejectedPath, "asset path traversal must be rejected");

    let rejectedUndeclaredModule = false;
    try { await exportDashboardPackage({ ...input(), assets: [{ path: "modules/chart.js", mediaType: "text/javascript", bytes: Buffer.from("export {};" ) }] }); } catch { rejectedUndeclaredModule = true; }
    assert(rejectedUndeclaredModule, "bundled JavaScript modules must have dependency/license metadata");
  });

  process.exitCode = finish().failed ? 1 : 0;
})();
