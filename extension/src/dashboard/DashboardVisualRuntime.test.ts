import { createEmptyProject } from "../project/ProjectTypes";
import type { WebviewComponentCatalogEntry } from "../ui/webview/model";
import type { VisualDocument } from "../ui/webview/visualDocument";
import { componentBox } from "../ui/webview/componentSymbols";
import { createTestRunner, assert } from "../ipc/testSupport/MockCoreServer";
import { exportDashboardPackage } from "./DashboardPackageExporter";
import { buildDashboardVisualRuntime } from "./DashboardVisualRuntime";

const { test, finish } = createTestRunner("Dashboard visual runtime");

(async () => {
  await test("registers only catalog symbols used by the exported dashboard", () => {
    const unusedTypeId = `graphics.unused-dashboard-fixture-${Date.now()}`;
    const unused = catalogEntry(unusedTypeId, {});
    unused.package = { ...unused.package!, width: 997, height: 613 };
    const before = componentBox(unusedTypeId);
    const document: VisualDocument = {
      schemaVersion: 1, id: "screen-catalog-scope", kind: "screen", title: "Catálogo mínimo",
      presentation: { fullscreenContext: "hmi" }, startPageId: "page-catalog-scope",
      pages: [{ id: "page-catalog-scope", name: "Operação", width: 320, height: 180, elements: [
        { id: "label-catalog-scope", typeId: "graphics.label", properties: { text: "OK" }, visual: { x: 4, y: 4, width: 100, height: 32 } },
      ] }],
    };
    buildDashboardVisualRuntime(document, createEmptyProject(), [catalogEntry("graphics.label", { text: "" }), unused]);
    const after = componentBox(unusedTypeId);
    assert(after.width === before.width && after.height === before.height,
      "exporting a dashboard must not register unused catalog packages globally");
  });

  await test("exports step only when explicitly declared", () => {
    const document: VisualDocument = {
      schemaVersion: 1, id: "screen-step-policy", kind: "screen", title: "Step",
      presentation: { fullscreenContext: "hmi" }, startPageId: "page-step-policy",
      pages: [{ id: "page-step-policy", name: "Main", width: 320, height: 180, elements: [] }],
    };
    const defaultBuild = buildDashboardVisualRuntime(document, createEmptyProject(), []);
    const stepBuild = buildDashboardVisualRuntime(document, createEmptyProject(), [], ["step"]);
    assert(!defaultBuild.policy.capabilities.includes("step"), "step must remain disabled in the default export policy");
    assert(stepBuild.policy.capabilities.length === 1 && stepBuild.policy.capabilities[0] === "step",
      "the authoring choice should be preserved as an explicit least-privilege capability");
  });

  await test("renders a read-only HMI package runtime and a PNG fallback", async () => {
    const project = createEmptyProject();
    project.components = [{ id: "target-1", typeId: "source.dc", properties: { voltage: 4 } }];
    const document: VisualDocument = {
      schemaVersion: 1, id: "screen-1", kind: "screen", title: "Painel de teste",
      presentation: { fullscreenContext: "hmi" }, startPageId: "page-1",
      pages: [{ id: "page-1", name: "Operação", width: 640, height: 360, elements: [
        { id: "label-1", typeId: "graphics.label", properties: { text: "Vazão" }, visual: { x: 20, y: 30, width: 180, height: 60 } },
        { id: "slider-1", typeId: "graphics.slider", properties: {
          actionTarget: "target-1", actionProperty: "voltage", actionValue: 5, actionMin: 2, actionMax: 8,
        }, visual: { x: 240, y: 30, width: 280, height: 60 } },
      ] }],
    };
    const catalog = [
      catalogEntry("graphics.label", { text: "" }),
      catalogEntry("graphics.slider", { value: 50, actionTarget: "", actionProperty: "", actionValue: 0 }, [
        { id: "actionTarget", label: "Alvo", group: "Ação", unit: "", editor: "text", default: "" },
        { id: "actionProperty", label: "Propriedade", group: "Ação", unit: "", editor: "text", default: "" },
        { id: "value", label: "Valor", group: "Geral", unit: "", editor: "number", default: 50 },
      ]),
      catalogEntry("source.dc", { voltage: 4 }, [{ id: "voltage", label: "Tensão", group: "Saída", unit: "V", editor: "number", default: 4, min: 0, max: 10 }]),
    ];
    const built = buildDashboardVisualRuntime(document, project, catalog);
    const runtime = built.runtimeJs.toString("utf8");
    assert(runtime.includes("Painel de teste") && runtime.includes("Vazão"), "runtime should contain authored visual data");
    assert(runtime.includes("setParameter") && !runtime.includes("requestUpdateProperty"), "runtime should expose only declared runtime parameters, with no editor mutations");
    assert(built.policy.parameters.parameter_1?.schema.type === "number", "action should become a typed numeric parameter");
    assert(built.policy.parameters.parameter_1?.schema.type === "number" && built.policy.parameters.parameter_1.schema.minimum === 2 && built.policy.parameters.parameter_1.schema.maximum === 8, "action range should be enforced by the host policy");
    assert(runtime.includes("aria-label"), "range controls should retain an accessible authored label in the read-only viewer");
    assert(runtime.includes("pendingParameterValues") && runtime.includes("parameterWritesInFlight"), "rapid parameter updates should use bounded latest-value-wins backpressure");
    assert(runtime.includes("setInterval(pollTelemetry,33)"), "live telemetry should refresh at 30 Hz with the in-flight poll guard preventing backlog");
    assert(built.previewPng.subarray(0, 8).equals(Buffer.from([137, 80, 78, 71, 13, 10, 26, 10])), "preview should be a PNG");
    assert(built.runtimeCss.toString("utf8").includes("dashboard-control"), "runtime should ship its isolated stylesheet");
    let runtimeParseError = "";
    try { new Function(runtime); } catch (error) { runtimeParseError = String(error); }
    assert(!runtimeParseError, `generated dashboard JavaScript should parse: ${runtimeParseError}`);

    const archive = await exportDashboardPackage({
      name: document.title,
      authoringToolVersion: "0.0.test",
      visualDocument: document,
      simulationProject: project,
      coreModel: { components: [{ id: "target-1", typeId: "source.dc", properties: { voltage: 4 }, pins: [] }], wires: [], workspace: [], simulationConfig: {} },
      runtimeJs: built.runtimeJs,
      runtimeCss: built.runtimeCss,
      previewPng: built.previewPng,
      policy: built.policy,
      validateSimulationSnapshot: (candidate) => { if (candidate.schemaVersion !== 2) throw new Error("bad project"); },
      validateVisualDocument: (candidate) => { if (candidate.id !== document.id) throw new Error("bad document"); },
    });
    assert(archive.subarray(0, 2).toString("ascii") === "PK", "generated assets should be packaged in a .lazecdashboard-compatible ZIP");
  });

  await test("exports enumerated Core properties as a live ComboBox control", () => {
    const project = { ...createEmptyProject(), components: [{ id: "target-mode", typeId: "controller.mode", properties: { mode: "automatic" } }] };
    const document: VisualDocument = {
      schemaVersion: 1, id: "screen-combobox", kind: "screen", title: "Modo de operação",
      presentation: { fullscreenContext: "hmi" }, startPageId: "page-combobox",
      pages: [{ id: "page-combobox", name: "Operação", width: 640, height: 360, elements: [
        { id: "mode-select", typeId: "graphics.numeric_input", properties: { title: "Modo", actionTarget: "target-mode", actionProperty: "mode" }, visual: { x: 12, y: 12, width: 180, height: 42 } },
      ] }],
    };
    const built = buildDashboardVisualRuntime(document, project, [
      catalogEntry("graphics.numeric_input", { title: "", actionTarget: "", actionProperty: "" }),
      catalogEntry("controller.mode", { mode: "automatic" }, [{
        id: "mode", label: "Modo", group: "Controle", unit: "", editor: "select", default: "automatic",
        options: [{ value: "automatic", label: "Automático" }, { value: "manual", label: "Manual" }],
      }]),
    ]);
    const runtime = built.runtimeJs.toString("utf8");
    const schema = built.policy.parameters.parameter_1?.schema;
    assert(schema?.type === "string" && schema.values?.join(",") === "automatic,manual", "the host policy should restrict the selection to the declared enum values");
    assert(runtime.includes("v.action.kind==='select'") && runtime.includes("addEventListener('change'"), "the exported viewer should render a real select and send its changed value to the bridge");
    assert(runtime.includes("Automático") && runtime.includes("Manual"), "the exported select should retain the authoring catalog labels");
    assert(runtime.includes("data-dashboard-select-value") && runtime.includes("dashboard-select-control") && runtime.includes("updateSelectVisual"), "the select should preserve the authored SVG appearance and update its displayed option label");
    let parseError = "";
    try { new Function(runtime); } catch (error) { parseError = String(error); }
    assert(!parseError, `generated ComboBox JavaScript should parse: ${parseError}`);
  });

  await test("rejects live HMI bindings when the source has no declared Core readout", () => {
    const document: VisualDocument = {
      schemaVersion: 1, id: "screen-live", kind: "screen", title: "Live",
      presentation: { fullscreenContext: "hmi" }, startPageId: "page-live",
      pages: [{ id: "page-live", name: "Live", width: 320, height: 180, elements: [
        { id: "display-live", typeId: "graphics.value_display", properties: { bindSource: "target-1" }, visual: { x: 4, y: 4, width: 100, height: 40 } },
      ] }],
    };
    const catalog = [catalogEntry("graphics.value_display", { value: 0, bindSource: "" })];
    let rejected = false;
    try { buildDashboardVisualRuntime(document, { ...createEmptyProject(), components: [{ id: "target-1", typeId: "source.dc", properties: { voltage: 4 } }] }, catalog); }
    catch (error) { rejected = error instanceof Error && error.message.includes("no supported scalar/channel/bitmask Core readout"); }
    assert(rejected, "bound graphics without a catalog readout must be rejected");
  });

  await test("exports typed Core readouts and live value/trend renderers", () => {
    const project = { ...createEmptyProject(), components: [{ id: "probe-1", typeId: "meter.probe", properties: {} }] };
    const document: VisualDocument = {
      schemaVersion: 1, id: "screen-telemetry", kind: "screen", title: "Telemetria",
      presentation: { fullscreenContext: "hmi" }, startPageId: "page-telemetry",
      pages: [{ id: "page-telemetry", name: "Operação", width: 640, height: 360, elements: [
        { id: "display-live", typeId: "graphics.value_display", properties: { bindSource: "probe-1", bindUnit: "V", bindDecimals: 2 }, visual: { x: 4, y: 4, width: 100, height: 40 } },
        { id: "trend-live", typeId: "graphics.hmi.trend", properties: { title: "Tendência", bindSource: "probe-1", bindUnit: "V", windowSeconds: 30, yMin: 0, yMax: 0, showGrid: true }, visual: { x: 120, y: 4, width: 300, height: 160 } },
      ] }],
    };
    const built = buildDashboardVisualRuntime(document, project, [
      catalogEntry("graphics.value_display", { value: 0, bindSource: "", fill: "#f8fafc", valueColor: "#0f172a", width: 110, height: 46 }),
      catalogEntry("graphics.hmi.trend", { bindSource: "" }),
      { ...catalogEntry("meter.probe", {}), readoutFormat: { kind: "channelHistory", channels: 1 } },
    ]);
    const runtime = built.runtimeJs.toString("utf8");
    assert(built.policy.outputs.output_1?.componentId === "probe-1", "binding should grant read access only to its declared source component");
    assert(built.policy.outputs.output_1?.readoutFormat?.kind === "channelHistory", "output should carry its catalog decoder format for incremental Oscope reads");
    assert(Object.keys(built.policy.outputs).length === 1, "only the named readout source should be exported");
    assert(runtime.includes("getTelemetry") && runtime.includes("setInterval(pollTelemetry,33)"), "viewer should poll telemetry without loading editor modules");
    assert(runtime.includes("data-dashboard-readout") && runtime.includes("data-dashboard-trend") && runtime.includes("data-dashboard-meter"), "viewer should update scalar display, indicator fill, and chart geometry");
    assert(runtime.includes("niceStep") && runtime.includes("windowSeconds") && runtime.includes("yMin") && runtime.includes("yMax"), "trend export should retain time-window and automatic/fixed axis semantics");
    assert(runtime.includes("stageScale") && runtime.includes("addEventListener('resize'"), "viewer should preserve page aspect ratio and refit its controls when the host resizes");
    assert(runtime.includes('"fill":"#f8fafc"') && runtime.includes('"valueColor":"#0f172a"'), "exported widgets should merge catalog defaults before applying visual overrides");
    let parseError = "";
    try { new Function(runtime); } catch (error) { parseError = String(error); }
    assert(!parseError, `generated telemetry runtime should parse: ${parseError}`);
  });

  await test("applies live telemetry to rendered readout text and trend geometry", async () => {
    const project = { ...createEmptyProject(), components: [{ id: "probe-visual", typeId: "meter.probe", properties: {} }] };
    const document: VisualDocument = {
      schemaVersion: 1, id: "screen-visual-output", kind: "screen", title: "Visual output",
      presentation: { fullscreenContext: "hmi" }, startPageId: "page-visual-output",
      pages: [{ id: "page-visual-output", name: "Operation", width: 640, height: 360, elements: [
        { id: "display-visual-output", typeId: "graphics.value_display", properties: { bindSource: "probe-visual", bindUnit: "V", bindDecimals: 2 }, visual: { x: 4, y: 4, width: 100, height: 40 } },
        { id: "trend-visual-output", typeId: "graphics.hmi.trend", properties: { title: "Tendência", bindSource: "probe-visual", bindUnit: "V", windowSeconds: 30, yMin: 0, yMax: 0, showGrid: true }, visual: { x: 120, y: 4, width: 300, height: 160 } },
      ] }],
    };
    const built = buildDashboardVisualRuntime(document, project, [
      catalogEntry("graphics.value_display", { value: 0, bindSource: "" }),
      catalogEntry("graphics.hmi.trend", { bindSource: "" }),
      { ...catalogEntry("meter.probe", {}), readoutFormat: { kind: "scalar", unit: "V" } },
    ]);
    const root = new FakeRuntimeElement();
    const timerCallbacks: Array<() => void> = [];
    let telemetryCall = 0;
    const fakeDocument = {
      getElementById: (id: string) => id === "dashboard" ? root : null,
      createElement: () => new FakeRuntimeElement(),
    };
    const fakeWindow = {
      innerHeight: 783,
      addEventListener: () => undefined,
      lazec: {
        getTelemetry: async () => {
          telemetryCall++;
          if (telemetryCall <= 3) throw new Error("Core telemetry is starting");
          if (telemetryCall === 4) return { output_1: [5], _dashboardHistory: { output_1: [[[1_000_000_000, 5]]] }, _dashboardHistoryStats: { output_1: { generated: 1, evicted: 0, cleared: 0, clockRewinds: 0, explicitResets: 0, received: 1, inferredDropped: 0 } } };
          if (telemetryCall === 5) return { output_1: [8], _dashboardHistory: { output_1: [[[2_000_000_000, 7], [3_000_000_000, 8]]] }, _dashboardHistoryStats: { output_1: { generated: 2, evicted: 0, cleared: 0, clockRewinds: 2, explicitResets: 0, received: 2, inferredDropped: 0 } } };
          if (telemetryCall === 6) return { output_1: [9], _dashboardHistory: { output_1: [[]] }, _dashboardHistoryStats: { output_1: { generated: 0, evicted: 0, cleared: 0, clockRewinds: 0, explicitResets: 0, received: 0, inferredDropped: 0 } } };
          if (telemetryCall === 7) return { output_1: [9], _dashboardHistoryStats: { output_1: { snapshotFallback: true } } };
          return { output_1: [10], _dashboardHistory: { output_1: [[[4_000_000_000, 10]]] }, _dashboardHistoryStats: { output_1: { generated: 1, evicted: 0, cleared: 0, clockRewinds: 0, explicitResets: 0, received: 1, inferredDropped: 0 } } };
        },
      },
    };
    new Function("window", "document", "setInterval", built.runtimeJs.toString("utf8"))(
      fakeWindow, fakeDocument, (callback: () => void) => timerCallbacks.push(callback),
    );
    await flushRuntimeMicrotasks();
    timerCallbacks[0]?.();
    await flushRuntimeMicrotasks();
    timerCallbacks[0]?.();
    await flushRuntimeMicrotasks();
    assert(root.querySelector(".dashboard-status")?.textContent.includes("Telemetria indisponível") === true,
      "persistent polling failures should become visible after the retry threshold");
    timerCallbacks[0]?.();
    await flushRuntimeMicrotasks();

    const value = () => root.querySelectorAll("[data-dashboard-readout]")[0]?.textContent;
    const points = () => root.querySelectorAll("[data-dashboard-trend]")
      .find((element) => element.getAttribute("data-dashboard-trend") === "trend-visual-output")
      ?.getAttribute("points") ?? "";
    assert(value() === "5.00 V", `live scalar should render formatted readout text, got ${value()}`);
    assert(root.querySelector(".dashboard-status")?.textContent === "",
      "a successful live sample should clear the transient polling error");
    const firstPoints = points();
    assert(firstPoints.length === 0, "trend should wait for two distinct samples before drawing a line");

    timerCallbacks[0]?.();
    await flushRuntimeMicrotasks();
    assert(value() === "8.00 V", `updated scalar should replace rendered readout text, got ${value()}`);
    assert(points() !== firstPoints && points().split(" ").length === 3,
      "the trend should render every timestamped Core sample in each delta, not one point per poll");
    const beforeEmptyDelta = points();
    timerCallbacks[0]?.();
    await flushRuntimeMicrotasks();
    assert(value() === "9.00 V", "a live readout should update even when the Oscope has no new sample");
    assert(points() === beforeEmptyDelta, "an empty Oscope delta must not fabricate duplicate graph samples");
    timerCallbacks[0]?.();
    await flushRuntimeMicrotasks();
    const status = root.querySelector(".dashboard-status");
    assert(status?.hidden === false && status?.textContent.includes("snapshots do Core") === true,
      "legacy snapshot telemetry should show a persistent degraded-mode notice");
    timerCallbacks[0]?.();
    await flushRuntimeMicrotasks();
    assert(status?.hidden === true, "timestamped history should clear the degraded-mode notice");
    const metrics = (fakeWindow as unknown as { __lazecTelemetryMetrics: Record<string, number> }).__lazecTelemetryMetrics;
    assert(metrics.coreSamplesGenerated === 4 && metrics.coreSamplesReceived === 4,
      "runtime metrics should preserve the Core's generated and delivered sample counts");
    assert(metrics.coreSamplesEvicted === 0 && metrics.coreSamplesCleared === 0 && metrics.coreHistoryClockRewinds === 2 && metrics.samplesInferredDropped === 0,
      "runtime metrics should separately report ring eviction, reset clearing, and unexplained gaps");
    assert(metrics.coreHistoryExplicitResets === 0,
      "runtime metrics should keep explicit history resets separate from clock rewinds");
    assert(metrics.chartSamplesApplied === 5,
      "rendered sample accounting should report all applied trend samples");
  });

  process.exitCode = finish().failed ? 1 : 0;
})();

class FakeRuntimeElement {
  clientWidth = 1582;
  className = "";
  hidden = false;
  textContent = "";
  style: Record<string, string> = {};
  children: FakeRuntimeElement[] = [];
  private attributes = new Map<string, string>();
  private markup = "";
  private queryElements = new Map<string, FakeRuntimeElement[]>();
  set innerHTML(value: string) {
    this.markup = value;
    this.queryElements.clear();
    for (const [attribute, tag] of [["readout", "text"], ["trend", "polyline"], ["meter", "rect"], ["trend-layer", "g"]] as const) {
      const result: FakeRuntimeElement[] = [];
      for (const match of value.matchAll(new RegExp(`<${tag}\\b([^>]*)>([^<]*)`, "g"))) {
        const attrs = match[1] ?? "";
        if (!attrs.includes(`data-dashboard-${attribute}=`)) continue;
        const element = new FakeRuntimeElement();
        for (const item of attrs.matchAll(/([\w-]+)="([^"]*)"/g)) element.setAttribute(item[1]!, item[2]!);
        element.textContent = match[2] ?? "";
        result.push(element);
      }
      this.queryElements.set(attribute, result);
    }
  }
  get innerHTML(): string { return this.markup; }
  appendChild(child: FakeRuntimeElement): void { this.children.push(child); }
  replaceChildren(...children: FakeRuntimeElement[]): void { this.children = children; }
  setAttribute(name: string, value: string): void { this.attributes.set(name, value); }
  getAttribute(name: string): string | null { return this.attributes.get(name) ?? null; }
  addEventListener(): void {}
  querySelector(selector: string): FakeRuntimeElement | null {
    if (selector === ".dashboard-status" && this.className === selector.substring(1)) return this;
    for (const child of this.children) {
      const match = child.querySelector(selector);
      if (match) return match;
    }
    return null;
  }
  querySelectorAll(selector: string): FakeRuntimeElement[] {
    const attribute = selector.match(/\[data-dashboard-([a-z-]+)\]/)?.[1];
    if (!attribute) return [];
    return [
      ...(this.queryElements.get(attribute) ?? []),
      ...(this.queryElements.get("trend-layer") ?? []).flatMap((child) => child.querySelectorAll(selector)),
      ...this.children.flatMap((child) => child.querySelectorAll(selector)),
    ];
  }
}

async function flushRuntimeMicrotasks(): Promise<void> {
  await new Promise<void>((resolve) => setTimeout(resolve, 0));
  await Promise.resolve();
}

function catalogEntry(typeId: string, defaults: Record<string, string | number | boolean>, propertySchema: WebviewComponentCatalogEntry["propertySchema"] = []): WebviewComponentCatalogEntry {
  return {
    typeId, label: typeId, category: "HMI", pinCount: 0,
    defaultProperties: defaults, propertySchema,
    package: { width: 120, height: 40, pins: [], shapes: [{ kind: "rect", x: 0, y: 0, w: 120, h: 40, fill: "#243548", stroke: "#7dd3fc" }] },
  };
}
