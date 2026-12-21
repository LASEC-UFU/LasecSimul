import { strict as assert } from "assert";
import * as fs from "fs";
import * as path from "path";
import * as vm from "vm";
import { SeriesDrainRegistry } from "../lab/SeriesDrainRegistry";
import { ScopeSeriesFlow } from "./ScopeSeriesFlow";
import type { SeriesChunkDto } from "../ipc/CoreClient";
import type { ScopeSeriesBatch } from "../ui/webview/scope/seriesProtocol";
import { scopeSeriesReceipt } from "../ui/webview/scope/seriesProtocol";

const root = path.resolve(__dirname, "../../..");
const registry = new SeriesDrainRegistry(), panels: FakePanel[] = [];
const settle = async (): Promise<void> => { for (let i = 0; i < 4; ++i) await new Promise<void>((resolve) => setImmediate(resolve)); };
class FakePanel {
  readonly posted: Array<Record<string, unknown>> = [];
  receive?: (message: unknown) => void;
  close?: () => void;
  webview = { html: "", cspSource: "test", postMessage: async (message: Record<string, unknown>) => { this.posted.push(message);return true; },
    onDidReceiveMessage: (callback: (message: unknown) => void) => { this.receive = callback; } };
  constructor() { panels.push(this); }
  reveal(..._args: unknown[]): void {} onDidDispose(callback: () => void): void { this.close = callback; }
  dispose(): void { this.close?.(); }
}
function makeClient() {
  const result = { options: [] as unknown[], removed: [] as number[], acknowledged: [] as number[][],
    subscribeSeries: async (_channels: unknown, options: unknown) => { result.options.push(options);return 7; },
    unsubscribeSeries: async (id: number) => { result.removed.push(id);return true; },
    acknowledgeSeries: async (...receipt: number[]) => { result.acknowledged.push(receipt);return true; } };
  return result;
}
const oldCore = makeClient(), newCore = makeClient();
const state = { simulationStatus: "running", coreClient: oldCore, schematicState: { components: [
  { id: "source", typeId: "control.constant", pins: [{ id: "out" }], properties: {} },
  { id: "scope", typeId: "sl.scope", pins: [{ id: "in1" }], properties: {} },
], topology: { conductors: [{ from: { kind: "port", componentId: "source", pinId: "out" }, to: { kind: "port", componentId: "scope", pinId: "in1" } }] } } };
let rebuilt: (() => Promise<void>) | undefined;
const lifecycle = { addSeriesDrain: (drain: ScopeSeriesFlow) => registry.add(drain), flushSeries: async () => {},
  onCoreRebuilt: (callback: () => Promise<void>) => { rebuilt = callback;return () => {}; },
  onSimulationStatusChange: (_callback: unknown) => () => {}, findCatalogEntry: () => ({ pinIds: ["out"] }) };
const exported: Record<string, (...args: unknown[]) => unknown> = {};
vm.runInNewContext(fs.readFileSync(path.join(root, "out/visual/scopePanels.js"), "utf8"), {
  exports: exported, module: { exports: exported }, console, setTimeout, clearTimeout,
  require: (name: string) => {
    if (name === "vscode") return { window: { createWebviewPanel: () => new FakePanel() }, ViewColumn: { Active: 1 },
      Uri: { joinPath: (...args: unknown[]) => args.join("/") }, Disposable: class { constructor(private readonly callback: () => void) {} dispose(): void { this.callback(); } } };
    if (name.endsWith("coreLifecycle")) return lifecycle;
    if (name.endsWith("state")) return { state, coreInstanceIdByComponentId: new Map([["source", "1"]]) };
    if (name.endsWith("ScopeSeriesFlow")) return { ScopeSeriesFlow };
    if (name.endsWith("schematicBundleHtml")) return { cacheBustedUri: () => "scope.js" };
    if (name.endsWith("standaloneWebview")) return { showInAuxiliaryWindow: async () => {} };
    throw new Error(`unexpected require ${name}`);
  },
}, { filename: "scopePanels.js" });
void (async () => {
  exported.configureScopePanels!("extension");await exported.openScope!("scope");
  const panel = panels[0]!;
  assert.equal(oldCore.options.length, 0, "do not subscribe before real panel readiness");
  panel.receive!({ type: "ready" });await settle();
  assert.equal((oldCore.options[0] as { lossless: boolean }).lossless, true);
  const oldRequest = registry.snapshot();assert.equal(oldRequest.requests.length, 1);
  const data: SeriesChunkDto = { subscriptionId: 7, generation: 1, fromSeq: 0, toSeq: 5, lost: 0, more: false,
    tNs: [0,1000,2000,3000,4000], columns: [[7,7,7,7,7]], events: [], nextEventSeq: 0, resolved: [1] };
  oldRequest.deliver([data]);await settle();
  const first = panel.posted.find((message) => message.type === "delta") as unknown as ScopeSeriesBatch;
  assert.ok(first);assert.equal(oldCore.acknowledged.length, 0);assert.equal(registry.snapshot().requests.length, 0);
  panel.receive!(scopeSeriesReceipt(first));await settle();assert.equal(oldCore.acknowledged.length, 1);
  assert.equal(registry.snapshot().requests[0]?.sinceSeq, 5);
  state.coreClient = newCore;await rebuilt!();await settle();
  assert.deepEqual(oldCore.removed, [7]);assert.deepEqual(newCore.removed, [], "old subscription closes on original client only");
  assert.equal(newCore.options.length, 1);
  const before = panel.posted.length;oldRequest.deliver([data]);await settle();assert.equal(panel.posted.length, before);
  panel.receive!(scopeSeriesReceipt(first));await settle();assert.equal(newCore.acknowledged.length, 0, "stale panel receipt cannot free new capture");
  registry.snapshot().deliver([data]);await settle();
  const latest = panel.posted.filter((message) => message.type === "delta").at(-1) as unknown as ScopeSeriesBatch;
  assert.notEqual(latest.captureId, first.captureId);
  panel.dispose();await settle();assert.deepEqual(newCore.removed, [7]);assert.equal(registry.size, 0);
  panel.receive!(scopeSeriesReceipt(latest));await settle();assert.equal(newCore.acknowledged.length, 0);
  console.log("Scope panels: PASS (actual adapter readiness, lossless subscription, receipt, Core replacement and disposal)");
})().catch((error: unknown) => { console.error(error);process.exitCode = 1; });
