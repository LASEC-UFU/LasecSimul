import { strict as assert } from "assert";
import * as fs from "fs";
import * as path from "path";
import * as vm from "vm";
import { ScopeSeriesBuffer } from "./ScopeSeriesBuffer";
import type { ScopeSeriesBatch } from "./seriesProtocol";

// Exercise the emitted window's message handler, not a duplicate of its acquisition code.
const root = path.resolve(__dirname, "../../../../..");
const source = fs.readFileSync(path.join(root, "out-webview/scope/main.js"), "utf8")
  .replace(/^import \{([^}]+)\} from "([^"]+)";$/gm, (_all, names: string, module: string) => `const {${names}} = require(${JSON.stringify(module)});`);
const messages: Array<Record<string, unknown>> = [], frames: Array<() => void> = [], elements: FakeElement[] = [];
let receive: ((event: { data: unknown }) => void) | undefined;
class FakeElement {
  textContent = "";className = "";innerHTML = "";hidden = false;style = {};
  readonly listeners = new Map<string, () => void>();
  constructor(readonly tag: string) { elements.push(this); }
  append(..._children: unknown[]): void {} prepend(..._children: unknown[]): void {}
  addEventListener(name: string, callback: () => void): void { this.listeners.set(name, callback); }
}
const plotted: Array<Array<Array<readonly [number, number]>>> = [];
class FakeChart {
  constructor(..._args: unknown[]) {}
  setView(..._args: unknown[]): void {} layer(..._args: unknown[]): object { return {}; }
  axes(..._args: unknown[]): void {}
  path(_layer: object, segments: Array<Array<readonly [number, number]>>): void { plotted.push(segments); }
}
vm.runInNewContext(source, {
  require: (name: string) => name.endsWith("chart.js") ? { XYChart: FakeChart } :
    name.endsWith("dom.js") ? { svg: () => new FakeElement("svg") } : { ScopeSeriesBuffer },
  acquireVsCodeApi: () => ({ postMessage: (message: Record<string, unknown>) => messages.push(message) }),
  document: { getElementById: () => new FakeElement("app"), createElement: (tag: string) => new FakeElement(tag), createTextNode: (text: string) => text },
  window: { addEventListener: (_type: string, callback: typeof receive) => { receive = callback; } },
  requestAnimationFrame: (callback: () => void) => frames.push(callback), console,
}, { filename: "scope/main.js" });
const send = (message: unknown): void => receive!({ data: message });
const paint = (): void => { for (const callback of frames.splice(0)) callback(); };
const batch = (from: number, count: number, generation = 1): ScopeSeriesBatch => ({ type: "delta", captureId: "capture", batchId: from + 1,
  generation, fromSeq: from, toSeq: from + count, fromEventSeq: 0, nextEventSeq: 0, events: [],
  tNs: Array.from({ length: count }, (_, i) => (from + i) * 1000), columns: [Array.from({ length: count }, (_, i) => 7 + from + i)] });
assert.equal(messages[0]?.type, "ready");
send({ type: "init", captureId: "capture", title: "Scope", channels: [{ id: "x", label: "x" }], params: {} });
send(batch(0, 3));assert.equal(messages.length, 2, "processed data acknowledges before coalesced painting");
assert.equal(messages[1]?.toSeq, 3);assert.equal(plotted.length, 0);assert.equal(frames.length, 1);
paint();assert.deepEqual([...new Set(plotted[0]!.flat().map((point) => point[1]))], [7,8,9], "one paint contains every recorded value");
send(batch(0, 3));paint();assert.equal(messages.length, 3);
const status = elements.find((element) => element.className === "status")!;
assert.match(status.textContent, /3 amostras/, "retried batch cannot duplicate points in real window");
send({ ...batch(0, 3), captureId: "old" });assert.equal(messages.length, 3);
send(batch(4, 1));assert.equal(messages.length, 3, "invalid gap never acknowledges");assert.match(status.textContent, /fora de sequência/);
send(batch(3, 2));paint();assert.match(status.textContent, /5 amostras/);
const pause = elements.find((element) => element.textContent === "Congelar")!;
pause.listeners.get("click")!();paint();
send(batch(5, 1));assert.equal(messages.at(-1)?.toSeq, 6);assert.equal(frames.length, 0, "freeze drawing keeps acquiring and acknowledging");
pause.listeners.get("click")!();paint();assert.match(status.textContent, /6 amostras/);
send(batch(0, 1, 2));paint();assert.match(status.textContent, /1 amostras/);
const before = messages.length;send(batch(3, 2));assert.equal(messages.length, before, "older generation is ignored");
elements.find((element) => element.textContent === "Limpar")!.listeners.get("click")!();paint();
send(batch(1, 1, 2));paint();assert.match(status.textContent, /1 amostras/, "user clear preserves next transport cursor");
console.log("Scope window: PASS (emitted handler, processed receipt, coalesced paint, retry, gap, freeze and clear)");
