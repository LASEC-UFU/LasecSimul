import { strict as assert } from "assert";
import * as fs from "fs";
import * as path from "path";
import * as vm from "vm";
import { ElectricalHistoryBuffer } from "./ElectricalHistoryBuffer";
import type { ElectricalHistoryBatch } from "./historyProtocol";

const root = path.resolve(__dirname,"../../../../..");
const html = fs.readFileSync(path.join(root,"media/electrical-instrument.html"),"utf8");
function windowFor(kind: "scope" | "logic") {
  const messages: Array<Record<string, unknown>> = [], frames: Array<() => void> = [], labels: string[] = [];
  const listeners: Array<(event: { data: unknown }) => void> = [];
  const elements = new Map<string, FakeElement>();let tick!: () => void;
  const drawing = new Proxy({}, { get: (_target, key) => key === "fillText" ? (text: string) => labels.push(text) : () => {}, set: () => true });
  class FakeElement {
    value = "1";textContent = "";innerHTML = "";clientWidth = 320;clientHeight = 200;style = {};
    onclick?: (event: { currentTarget: FakeElement }) => void;
    querySelectorAll(): never[] { return []; }
    getContext(): object { return drawing; }
    getBoundingClientRect(): object { return { width: 320,height: 200,left: 0,top: 0 }; }
    setCustomValidity(): void {}
  }
  const element = (id: string): FakeElement => { if (!elements.has(id)) elements.set(id,new FakeElement());return elements.get(id)!; };
  const source = html.match(/<script[^>]*>([\s\S]*)<\/script>/)![1]!
    .replace(/^import .*ElectricalHistoryBuffer.*;$/m,"")
    .replaceAll("{{KIND}}",kind).replaceAll("{{TITLE_JSON}}",JSON.stringify("Instrument"))
    .replaceAll("{{SETTINGS}}",JSON.stringify("{}"));
  const context = vm.createContext({ ElectricalHistoryBuffer, console, devicePixelRatio: 1,
    acquireVsCodeApi: () => ({ postMessage: (message: Record<string, unknown>) => messages.push(message),getState: () => undefined,setState: () => {} }),
    document: { querySelector: (id: string) => element(id),getElementById: (id: string) => element("#" + id),querySelectorAll: () => [] },
    window: { addEventListener: (_name: string,callback: (event: { data: unknown }) => void) => listeners.push(callback) },
    ResizeObserver: class { observe(): void {} },requestAnimationFrame: (callback: () => void) => frames.push(callback),
    setInterval: (callback: () => void) => { tick = callback; },setTimeout,clearTimeout });
  vm.runInContext(source,context,{ filename: "electrical-instrument.html" });
  return { messages,labels,context,send: (data: unknown) => listeners.forEach((listener) => listener({ data })),
    paint: () => { for (const callback of frames.splice(0)) callback(); },tick: () => tick(),
    click: (id: string) => { const el = element("#" + id);el.onclick!({ currentTarget: el }); },
    status: () => element("#status").textContent };
}

const logic = windowFor("logic");logic.send({ type: "historyInit",captureId: "logic" });
const batch: ElectricalHistoryBatch = { type: "historyBatch",captureId: "logic",batchId: 1,generation: 1,fromSeq: 0,toSeq: 1,reset: true,
  payload: { componentId: "logic",logic: { formatVersion: 2,channels: [
    { channelId: "bus",source: "bus",label: "Wide bus",kind: "unsigned",width: 64,msb: 63,lsb: 0 } ],
    timestampsNs: [0],values: [["9223372036854775809"]] } } };
logic.send(batch);assert.equal(logic.messages.at(-1)!.type,"historyProcessed");
logic.send({ type: "history",payload: { componentId: "logic",oscope: { channels: [] } } });
logic.send(batch);assert.equal(logic.messages.filter((message) => message.type === "historyProcessed").length,2);
logic.paint();vm.runInContext("s.bus[0]=true;draw()",logic.context);
assert.ok(logic.labels.includes("0x8000000000000001"),"bus drawing preserves low bit and bit 63");
logic.send({ type: "historyError",message: "Captura interrompida: lacuna",fatal: true });
logic.click("pause");const requested = logic.messages.filter((message) => message.type === "historyRequest").length;
logic.tick();assert.equal(logic.messages.filter((message) => message.type === "historyRequest").length,requested + 1,"drawing pause keeps acquiring");
const next = structuredClone(batch);next.batchId = 2;next.fromSeq = 1;next.toSeq = 2;next.reset = false;
next.payload.logic!.timestampsNs = [1000];next.payload.logic!.values = [["0"]];logic.send(next);
assert.equal(logic.messages.at(-1)!.type,"historyProcessed","paused drawing still stores and receipts new rows");
logic.click("export");const vcd = String(logic.messages.at(-1)!.content);
assert.ok(vcd.includes("\n#0\n") && vcd.includes("\n#1000\n") && !vcd.includes("\\n"));
assert.ok(vcd.includes("Wide_bus[63]"));assert.equal(vcd.match(/\$var wire/g)!.length,64);
const symbols = new Map(Array.from(vcd.matchAll(/\$var wire 1 (\S+) Wide_bus\[(\d+)\]/g), (match) => [Number(match[2]),match[1]!]));
const initial = vcd.split("#0\n")[1]!.split("#1000")[0]!;
assert.ok(initial.split("\n").includes("1" + symbols.get(63)) && initial.split("\n").includes("1" + symbols.get(0)));
logic.click("pause");logic.paint();
assert.ok(logic.status().includes("lacuna"),"a delayed valid batch cannot conceal the fatal gap");
const invalid = structuredClone(next);invalid.batchId = 3;invalid.fromSeq = 2;invalid.toSeq = 3;
const receipts = logic.messages.filter((message) => message.type === "historyProcessed").length;
logic.send(invalid);assert.equal(logic.messages.filter((message) => message.type === "historyProcessed").length,receipts);
assert.ok(logic.status().includes("geração"));
logic.send({ type: "historyInit",captureId: "new" });logic.paint();const currentStatus = logic.status();logic.send(batch);
assert.equal(logic.messages.filter((message) => message.type === "historyProcessed").length,receipts,"old capture cannot replace a new panel binding");
assert.equal(logic.status(),currentStatus,"late data from another capture does not report an error in the current capture");

const scope = windowFor("scope");scope.send({ type: "historyInit",captureId: "scope" });
scope.send({ ...batch,captureId: "scope",payload: { componentId: "scope",oscope: { channels: [{ timestampsNs: [0],values: [3.3] }] } } });
scope.paint();scope.click("export");assert.ok(String(scope.messages.at(-1)!.content).startsWith("tempo_ns,canal,valor\n0,CH1,3.3"));
console.log("Electrical window: PASS (actual HTML handler, processed receipt, drawing pause, exact64 bus/VCD, CSV and stale capture)");
