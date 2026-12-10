import { createHash, randomUUID } from "crypto";
import { PassThrough } from "stream";
import { deflateRawSync } from "zlib";
// Loaded only when a dashboard is exported (see DashboardVisualRuntime.ts): the activation must not
// depend on runtime packages.
import type * as Yazl from "yazl";
import type { ProjectDocument } from "../project/ProjectTypes";
import type { VisualDocument } from "../ui/webview/visualDocument";
import type { DashboardProviderPolicy } from "./DashboardProviderServer";
import type { DashboardCoreModel } from "./DashboardSimulationSession";

export interface DashboardPackageAsset {
  path: string;
  mediaType: string;
  bytes: Uint8Array;
}

export interface DashboardPackageDependency {
  name: string;
  version: string;
  license: string;
  files: readonly string[];
}

export interface DashboardPackageExportInput {
  name: string;
  description?: string;
  authoringToolVersion: string;
  visualDocument: VisualDocument;
  /** Preflighted, self-contained simulation snapshot; external/native dependencies must be refused upstream. */
  simulationProject: ProjectDocument;
  /** Fully resolved, portable Core IPC model produced from the installed catalog at export time. */
  coreModel: DashboardCoreModel;
  runtimeJs: Uint8Array;
  runtimeCss: Uint8Array;
  previewPng: Uint8Array;
  policy: DashboardProviderPolicy;
  assets?: readonly DashboardPackageAsset[];
  dependencies?: readonly DashboardPackageDependency[];
  /** Versioned, capability-specific extension data validated again by the host provider. */
  extensions?: Readonly<Record<string, unknown>>;
  packageId?: string;
  runtimeMode?: "lasecsimul-core" | "offline-interactive";
  validateSimulationSnapshot: (project: ProjectDocument) => void;
  validateVisualDocument: (document: VisualDocument) => void;
}

interface PackageFile { path: string; mediaType: string; bytes: Buffer }

/** Builds the v1 exchange ZIP consumed by SlideFlow's DashboardPackage reader. */
export async function exportDashboardPackage(input: DashboardPackageExportInput): Promise<Buffer> {
  validateInput(input);
  input.validateVisualDocument(input.visualDocument);
  const offline = input.runtimeMode === "offline-interactive";
  if (!offline) input.validateSimulationSnapshot(input.simulationProject);
  if (!offline) validateBindings(input.simulationProject, input.coreModel, input.policy);
  if (!offline) {
    const registeredSubcircuits = new Set((input.coreModel.subcircuits ?? [])
      .map((definition) => definition.typeId)
      .filter((typeId): typeId is string => typeof typeId === "string"));
    const unresolved = input.simulationProject.components.find((component) =>
      component.subcircuitRef && (!component.subcircuitRef.embedded || !registeredSubcircuits.has(component.typeId)));
    if (unresolved) throw new Error(`Dashboard Core export has an unresolved or external subcircuit: ${unresolved.id}`);
  }
  const document = input.visualDocument;
  const startPage = document.pages.find((page) => page.id === document.startPageId)!;
  const simulationBytes = offline ? undefined : Buffer.from(`${JSON.stringify(toSimulationSnapshot(input.simulationProject))}\n`, "utf8");
  if (!offline) validateCoreModel(input.coreModel, input.policy);
  const coreModelBytes = offline ? undefined : Buffer.from(`${JSON.stringify(input.coreModel)}\n`, "utf8");
  const visualBytes = Buffer.from(`${JSON.stringify(toRuntimeVisualDocument(document))}\n`, "utf8");
  const files: PackageFile[] = [
    { path: "index.html", mediaType: "text/html", bytes: Buffer.from(createEntryHtml(input.name), "utf8") },
    { path: "runtime/dashboard-runtime.js", mediaType: "text/javascript", bytes: Buffer.from(input.runtimeJs) },
    { path: "runtime/dashboard-runtime.css", mediaType: "text/css", bytes: Buffer.from(input.runtimeCss) },
    { path: "visual/document.json", mediaType: "application/json", bytes: visualBytes },
    ...(simulationBytes ? [{ path: "simulation/model.lsproj", mediaType: "application/vnd.lasecsimul.project+json", bytes: simulationBytes }] : []),
    ...(coreModelBytes ? [{ path: "simulation/core-model.json", mediaType: "application/vnd.lasecsimul.core-model+json", bytes: coreModelBytes }] : []),
    { path: "preview.png", mediaType: "image/png", bytes: Buffer.from(input.previewPng) },
    ...(input.assets ?? []).map((asset) => ({ path: asset.path, mediaType: asset.mediaType, bytes: Buffer.from(asset.bytes) })),
  ];
  validateFiles(files);
  validateDependencies(input.dependencies ?? [], files);
  const modelHash = simulationBytes ? sha256(simulationBytes) : undefined;
  const capabilities = offline ? [] : [...new Set([
    ...(Object.keys(input.policy.parameters).length ? ["parameters"] : []),
    ...(Object.keys(input.policy.outputs).length ? ["telemetry", "state"] : []),
    ...(input.policy.capabilities.length ? ["simulation-control"] : []),
    ...(input.extensions?.["lasecsimul.calculus-lab.v1"] ? ["lab-process"] : []),
  ])];
  const manifest = {
    format: "lazec-interactive-dashboard",
    formatVersion: 1,
    packageId: input.packageId ?? randomUUID(),
    name: input.name.trim(),
    description: input.description?.trim() ?? "",
    authoringTool: { id: "lasecsimul", version: input.authoringToolVersion },
    entryPoint: "index.html",
    canvas: { width: startPage.width, height: startPage.height },
    runtime: { apiVersion: 1, minimumSlideFlowVersion: "0.1.0" },
    mode: offline ? "offline-interactive" : "lasecsimul-core",
    capabilities,
    permissions: [],
    initialState: {},
    dependencies: input.dependencies ?? [],
    ...(!offline ? { simulation: {
      provider: "lasecsimul-core",
      minimumProtocolVersion: 2,
      coreModelSchemaVersion: 1,
      modelPath: "simulation/model.lsproj",
      modelSha256: modelHash!,
      coreModelPath: "simulation/core-model.json",
      coreModelSha256: sha256(coreModelBytes!),
      sessionPolicy: "isolated",
    } } : {}),
    bindings: offline ? { parameters: {}, outputs: {}, capabilities: [] } : input.policy,
    ...(input.extensions ? { extensions: input.extensions } : {}),
    files: files.map((file) => ({ path: file.path, mediaType: file.mediaType, sha256: sha256(file.bytes), size: file.bytes.length })),
    source: {
      documentId: document.id,
      documentSchemaVersion: document.schemaVersion,
      exportProfile: offline ? "calculus-lab-static-v1" : "core-visual-v1",
    },
  };
  const manifestBytes = Buffer.from(`${JSON.stringify(manifest, null, 2)}\n`, "utf8");
  if (manifestBytes.length > 256 * 1024) throw new Error("Dashboard manifest exceeds 256 KiB.");

  const yazl = require("yazl") as typeof Yazl;
  const zip = new yazl.ZipFile();
  const chunks: Buffer[] = [];
  const output = new PassThrough();
  const result = new Promise<Buffer>((resolve, reject) => {
    output.on("data", (chunk: Buffer) => chunks.push(Buffer.from(chunk)));
    output.once("error", reject);
    output.once("end", () => resolve(Buffer.concat(chunks)));
  });
  zip.outputStream.pipe(output);
  zip.addBuffer(manifestBytes, "manifest.json", zipOptions(manifestBytes));
  for (const file of files) {
    zip.addBuffer(file.bytes, file.path, zipOptions(file.bytes));
  }
  zip.end();
  const archive = await result;
  if (archive.length > 64 * 1024 * 1024) throw new Error("Dashboard package exceeds 64 MiB compressed size.");
  return archive;
}

function validateCoreModel(model: DashboardCoreModel, policy: DashboardProviderPolicy): void {
  if (!model || !Array.isArray(model.components) || !Array.isArray(model.wires) ||
      model.components.length > 10_000 || model.wires.length > 50_000) {
    throw new Error("Dashboard export requires a bounded, resolved Core model.");
  }
  const ids = new Set<string>();
  const subcircuitIds = new Set<string>();
  for (const definition of model.subcircuits ?? []) {
    const typeId = definition.typeId;
    if (typeof typeId !== "string" || !typeId || subcircuitIds.has(typeId) || !Array.isArray(definition.components)) {
      throw new Error("Core model contains an invalid or duplicate embedded subcircuit definition.");
    }
    subcircuitIds.add(typeId);
  }
  const pinsByComponent = new Map<string, Set<string>>();
  for (const component of model.components) {
    if (!component.id || ids.has(component.id) || !component.typeId || !Array.isArray(component.pins) ||
        !component.properties || typeof component.properties !== "object" || component.fpga || component.plc) {
      throw new Error(`Core model contains an unresolved or non-portable component: ${component.id || "unknown"}`);
    }
    ids.add(component.id);
    const pins = new Set<string>();
    for (const pin of component.pins) {
      if (!pin.id || pins.has(pin.id) || !Number.isFinite(pin.x) || !Number.isFinite(pin.y)) {
        throw new Error(`Core model contains an invalid pin on component ${component.id}.`);
      }
      pins.add(pin.id);
    }
    pinsByComponent.set(component.id, pins);
  }
  for (const component of model.components) {
    if (component.typeId.startsWith("subsystem.") && !subcircuitIds.has(component.typeId)) {
      throw new Error(`Core model is missing the embedded subcircuit definition: ${component.typeId}`);
    }
  }
  for (const wire of model.wires) {
    if (!ids.has(wire.from.componentId) || !ids.has(wire.to.componentId) ||
        !pinsByComponent.get(wire.from.componentId)?.has(wire.from.pinId) ||
        !pinsByComponent.get(wire.to.componentId)?.has(wire.to.pinId)) {
      throw new Error("Core model contains an unresolved wire endpoint.");
    }
  }
  for (const binding of [...Object.values(policy.parameters), ...Object.values(policy.outputs)]) {
    if (!ids.has(binding.componentId)) throw new Error(`Dashboard binding references an unresolved Core component: ${binding.componentId}`);
  }
}

/** Reviewer notes and rule-profile overrides are authoring metadata, not dashboard runtime data. */
export function toRuntimeVisualDocument(document: VisualDocument): VisualDocument {
  const { auditExceptions: _auditExceptions, auditRuleProfile: _auditRuleProfile, ...runtimeDocument } = document;
  return runtimeDocument as VisualDocument;
}

/** Removes authoring-only presentation documents and fields while preserving the full simulation graph. */
export function toSimulationSnapshot(project: ProjectDocument): Record<string, unknown> {
  if (project.mcuFirmware?.length) throw new Error("Dashboard package does not include MCU firmware in v1.");
  const subsystems = project.subsystems?.map((definition) => {
    const { faceplate: _faceplate, origin: _origin, ...simulationDefinition } = definition;
    for (const component of definition.components ?? []) {
      if (component.subcircuitRef && !component.subcircuitRef.embedded) {
        throw new Error(`Dashboard subsystem has an external reference: ${component.id ?? component.typeId ?? "unknown"}`);
      }
    }
    return simulationDefinition;
  });
  return {
    schemaVersion: project.schemaVersion,
    components: project.components.map((component) => {
      if (component.deviceRef || component.fpga || component.plc) {
        throw new Error(`Dashboard package has an environment-dependent component: ${component.id}`);
      }
      if (component.subcircuitRef && !component.subcircuitRef.embedded) {
        throw new Error(`Dashboard package has an external subcircuit reference: ${component.id}`);
      }
      return {
        id: component.id,
        typeId: component.typeId,
        properties: component.properties,
        ...(component.label ? { label: component.label } : {}),
        ...(component.subcircuitRef ? {
          subcircuitRef: {
            ...component.subcircuitRef,
            // Embedded manifests are authoritative; this portable locator is for materialization only.
            path: `embedded/${safeSegment(component.id)}.lssubcircuit`,
          },
        } : {}),
      };
    }),
    wires: [],
    topology: {
      revision: project.topology.revision,
      nodes: project.topology.nodes.map(({ id, position }) => ({ id, position })),
      conductors: project.topology.conductors.map(({ id, from, to }) => ({ id, from, to, vertices: [] })),
    },
    visual: { wires: [], viewport: { x: 0, y: 0, zoom: 1 }, wireRoutes: "explicit" },
    simulationSettings: project.simulationSettings,
    ...(subsystems?.length ? { subsystems } : {}),
    ...(project.modelWorkspace?.length ? { modelWorkspace: project.modelWorkspace } : {}),
  };
}

function validateInput(input: DashboardPackageExportInput): void {
  if (!input.name.trim() || input.name.length > 512 || !input.authoringToolVersion || input.authoringToolVersion.length > 64) {
    throw new Error("Dashboard package name or authoring version is invalid.");
  }
  if (input.packageId && (input.packageId.length > 128 || !/^[A-Za-z0-9._:-]+$/.test(input.packageId))) {
    throw new Error("Dashboard package ID is invalid.");
  }
  const doc = input.visualDocument;
  if (doc.schemaVersion !== 1 || doc.kind !== "screen" || !doc.id || !doc.title || !doc.pages.length || doc.pages.length > 128) {
    throw new Error("Only valid HMI screen documents can be exported in v1.");
  }
  const pageIds = new Set<string>();
  let elementCount = 0;
  for (const page of doc.pages) {
    if (!page.id || pageIds.has(page.id) || !Number.isFinite(page.width) || !Number.isFinite(page.height) || page.width < 1 || page.height < 1 || page.width > 16384 || page.height > 16384) {
      throw new Error("Dashboard document has invalid page metadata.");
    }
    pageIds.add(page.id);
    elementCount += page.elements.length;
    if (elementCount > 10_000) throw new Error("Dashboard has too many visual elements.");
    const ids = new Set<string>();
    for (const element of page.elements) {
      if (!element.id || ids.has(element.id) || (!element.typeId && !element.componentId) ||
          ![element.visual.x, element.visual.y, element.visual.width, element.visual.height].every(Number.isFinite) ||
          element.visual.width <= 0 || element.visual.height <= 0) {
        throw new Error(`Invalid or unsupported visual element on page ${page.id}.`);
      }
      ids.add(element.id);
    }
  }
  if (!pageIds.has(doc.startPageId)) throw new Error("Dashboard start page does not exist.");
  for (const page of doc.pages) {
    for (const nav of page.navigation ?? []) if (!pageIds.has(nav.targetPageId)) throw new Error(`Navigation references an unknown page: ${nav.targetPageId}`);
  }
  if (!input.runtimeJs.length || input.runtimeJs.length > 4 * 1024 * 1024 || !input.runtimeCss.length || input.runtimeCss.length > 4 * 1024 * 1024) {
    throw new Error("Dashboard runtime assets are empty or exceed 4 MiB.");
  }
  if (!hasPngHeader(Buffer.from(input.previewPng))) throw new Error("Dashboard preview must be a valid PNG.");
}

function validateFiles(files: readonly PackageFile[]): void {
  if (files.length > 512) throw new Error("Dashboard package has too many files.");
  const paths = new Set<string>();
  let total = 0;
  for (const file of files) {
    validatePackagePath(file.path);
    const key = file.path.toLowerCase();
    if (paths.has(key)) throw new Error(`Duplicate dashboard package path: ${file.path}`);
    paths.add(key);
    if (file.bytes.length > 16 * 1024 * 1024) throw new Error(`Dashboard package file exceeds 16 MiB: ${file.path}`);
    total += file.bytes.length;
  }
  if (total > 64 * 1024 * 1024 - 256 * 1024) throw new Error("Dashboard package expands beyond the reader's 64 MiB limit.");
}

function validateDependencies(dependencies: readonly DashboardPackageDependency[], files: readonly PackageFile[]): void {
  const knownFiles = new Set(files.map((file) => file.path.toLowerCase()));
  const names = new Set<string>();
  for (const dependency of dependencies) {
    if (!dependency.name.trim() || dependency.name.length > 256 || !dependency.version.trim() || dependency.version.length > 128 ||
        !dependency.license.trim() || dependency.license.length > 128 || !dependency.files.length) {
      throw new Error("Dashboard dependency metadata is incomplete.");
    }
    const key = dependency.name.toLowerCase();
    if (names.has(key)) throw new Error(`Duplicate dashboard dependency: ${dependency.name}`);
    names.add(key);
    for (const path of dependency.files) {
      validatePackagePath(path);
      if (!knownFiles.has(path.toLowerCase())) throw new Error(`Dashboard dependency file is missing: ${path}`);
    }
  }
  for (const file of files) {
    if (file.path.toLowerCase().startsWith("modules/") &&
        !dependencies.some((dependency) => dependency.files.some((path) => path.toLowerCase() === file.path.toLowerCase()))) {
      throw new Error(`Dashboard module is not declared as a dependency: ${file.path}`);
    }
  }
}

function validatePackagePath(path: string): void {
  if (!path || path.startsWith("/") || path.includes("\\") || path.includes(":") || path.includes("\0") ||
      path.split("/").some((segment) => !segment || segment === "." || segment === "..")) {
    throw new Error(`Unsafe dashboard package path: ${path}`);
  }
}

function createEntryHtml(name: string): string {
  const safeName = name.replace(/[&<>"']/g, (character) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", "\"": "&quot;", "'": "&#39;" })[character]!);
  return `<!doctype html><html lang="pt-BR"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; font-src 'self'; connect-src 'none'; object-src 'none'; base-uri 'none'; form-action 'none'; frame-src 'none'"><title>${safeName}</title><link rel="stylesheet" href="runtime/dashboard-runtime.css"></head><body><main id="dashboard" aria-label="${safeName}"></main><script src="runtime/dashboard-runtime.js" defer></script></body></html>`;
}

function hasPngHeader(bytes: Buffer): boolean {
  return bytes.length >= 24 && bytes.subarray(0, 8).equals(Buffer.from([137, 80, 78, 71, 13, 10, 26, 10])) &&
    bytes.subarray(12, 16).toString("ascii") === "IHDR" && bytes.readUInt32BE(16) > 0 && bytes.readUInt32BE(20) > 0 &&
    bytes.readUInt32BE(16) <= 16384 && bytes.readUInt32BE(20) <= 16384;
}

function validateBindings(project: ProjectDocument, coreModel: DashboardCoreModel, policy: DashboardProviderPolicy): void {
  const ids = new Set(project.components.map((component) => component.id));
  const coreComponentById = new Map(coreModel.components.map((component) => [component.id, component]));
  const validName = (value: string): boolean => /^[A-Za-z][A-Za-z0-9_.-]{0,63}$/.test(value);
  const validProperty = (value: string): boolean => /^[A-Za-z_][A-Za-z0-9_]{0,127}$/.test(value);
  for (const [name, binding] of Object.entries(policy.parameters)) {
    if (!validName(name) || !ids.has(binding.componentId) || !validProperty(binding.property) ||
        !Object.prototype.hasOwnProperty.call(coreComponentById.get(binding.componentId)?.properties ?? {}, binding.property)) {
      throw new Error(`Invalid dashboard parameter binding: ${name}`);
    }
    const schema = binding.schema;
    if (schema.type === "number") {
      if ((schema.minimum !== undefined && !Number.isFinite(schema.minimum)) ||
          (schema.maximum !== undefined && !Number.isFinite(schema.maximum)) ||
          (schema.minimum !== undefined && schema.maximum !== undefined && schema.minimum > schema.maximum)) {
        throw new Error(`Invalid numeric parameter schema: ${name}`);
      }
    } else if (schema.type === "string") {
      if ((schema.maxLength !== undefined && (!Number.isInteger(schema.maxLength) || schema.maxLength < 0 || schema.maxLength > 4096)) ||
          (schema.values !== undefined && (!Array.isArray(schema.values) || schema.values.length > 256 || schema.values.some((item) => typeof item !== "string" || item.length > 4096)))) {
        throw new Error(`Invalid string parameter schema: ${name}`);
      }
    } else if (schema.type !== "boolean") throw new Error(`Invalid parameter schema: ${name}`);
  }
  for (const [name, binding] of Object.entries(policy.outputs)) {
    const component = coreComponentById.get(binding.componentId);
    const propertyOutput = typeof binding.property === "string" && validProperty(binding.property) &&
      !binding.readoutFormat && !binding.typeId;
    const format = binding.readoutFormat;
    const stateOutput = typeof binding.typeId === "string" && component?.typeId === binding.typeId && Boolean(format &&
      (format.kind === "scalar" || ["channelHistory", "bitmaskHistory", "vectorHistory"].includes(format.kind) &&
        Number.isInteger(format.channels) && format.channels >= 1 && format.channels <= 32));
    if (!validName(name) || !ids.has(binding.componentId) || propertyOutput === stateOutput) {
      throw new Error(`Invalid dashboard output binding: ${name}`);
    }
  }
  if (policy.capabilities.some((value) => !["pause", "resume", "reset", "step"].includes(value))) {
    throw new Error("Dashboard package requested an unsupported simulation capability.");
  }
}

function safeSegment(value: string): string { return value.replace(/[^A-Za-z0-9_.-]/g, "_").slice(0, 100) || "component"; }
function sha256(bytes: Uint8Array): string { return createHash("sha256").update(bytes).digest("hex"); }

function zipOptions(bytes: Buffer): Partial<Yazl.Options> {
  const compressedLength = bytes.length ? deflateRawSync(bytes).length : 0;
  return {
    mtime: new Date("1980-01-01T00:00:00Z"),
    compress: bytes.length > 0 && compressedLength > 0 && bytes.length / compressedLength <= 100,
  };
}
