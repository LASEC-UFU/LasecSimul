import { strict as assert } from "assert";
import * as fs from "fs";
import * as path from "path";
import * as vm from "vm";
import { ElectricalHistoryFlow } from "./ElectricalHistoryFlow";
import { ElectricalHistorySubscription } from "./ElectricalHistorySubscription";
import { decodeInstrumentHistory } from "../core/instrumentHistoryDecoder";
import { electricalHistoryReceipt, type ElectricalHistoryBatch } from "../ui/webview/electrical/historyProtocol";
import type { CoreClient, InstrumentHistoryRequest } from "../ipc/CoreClient";
import { AudioCaptureBuffer } from "../ui/webview/electrical/AudioCaptureBuffer";
import * as audioJournal from "../audio/AudioJournal";
import { decodeAudioHistory } from "../core/audioHistoryDecoder";

const root = path.resolve(__dirname,"../../..");
const settle = async (): Promise<void> => { for (let i = 0; i < 4; ++i) await new Promise<void>((resolve) => setImmediate(resolve)); };
const panels: FakePanel[] = [];
const savedAudio: Buffer[] = [];
let saveTarget: unknown = "audio.wav";
class FakePanel {
  posted: Array<Record<string, unknown>> = [];receive?: (message: unknown) => void;close?: () => void;
  webview = { html: "",cspSource: "test",asWebviewUri: (uri: unknown) => String(uri),
    postMessage: async (message: Record<string, unknown>) => { this.posted.push(message);return true; },
    onDidReceiveMessage: (callback: (message: unknown) => void) => { this.receive = callback; } };
  constructor() { panels.push(this); }
  reveal(): void {} onDidDispose(callback: () => void): void { this.close = callback; }
}
const exported: Record<string, unknown> = {};
vm.runInNewContext(fs.readFileSync(path.join(root,"out/ui/panels/ElectricalInstrumentPanel.js"),"utf8"),{
  exports: exported,module: { exports: exported },console,Buffer,
  require: (name: string) => {
    if (name === "vscode") return { window: { createWebviewPanel: () => new FakePanel(), showSaveDialog: async () => saveTarget },
      workspace: { workspaceFolders: [], fs: { writeFile: async (_target: unknown, bytes: Buffer) => { savedAudio.push(bytes); } } },
      ViewColumn: { Active: 1 },Uri: { file: (value: string) => value } };
    if (name === "fs") return fs;if (name === "path") return path;
    if (name === "crypto") return require("crypto");
    if (name === "os") return { homedir: () => "C:/audio-test" };
    if (name.endsWith("ElectricalHistoryFlow")) return { ElectricalHistoryFlow };
    if (name.endsWith("AudioHistoryPump")) return require("./AudioHistoryPump");
    if (name.endsWith("ElectricalHistorySubscription")) return { ElectricalHistorySubscription };
    if (name.endsWith("AudioJournal")) return audioJournal;
    if (name.endsWith("LiveAudioEncoder")) return require("../audio/LiveAudioEncoder");
    if (name.endsWith("historyProtocol")) return { electricalHistoryReceipt };
    if (name.endsWith("extensionRoot")) return { extensionRoot: () => root };
    if (name.endsWith("standaloneWebview")) return { showInAuxiliaryWindow: async () => {} };
    if (name.endsWith("scopeMirror")) return { mergeScopeHistory: () => { throw new Error("native history must not use timestamp merging"); } };
    throw new Error(`unexpected require ${name}`);
  },
},{ filename: "ElectricalInstrumentPanel.js" });
const Panel = exported.ElectricalInstrumentPanel as typeof import("../ui/panels/ElectricalInstrumentPanel").ElectricalInstrumentPanel;
function makeClient() {
  const requests: InstrumentHistoryRequest[] = [];
  const acknowledgements: number[] = [],released: string[] = [],keys: string[] = [];
  return { requests,acknowledgements,released,keys,connected: true,
    subscribeInstrumentHistory: async (_id: string,key: string) => { keys.push(key);return 1; },
    acknowledgeInstrumentHistory: async (_id: number,_generation: number,toSeq: number) => { acknowledgements.push(toSeq);return true; },
    unsubscribeInstrumentHistory: async (key: string) => { released.push(key); },
    readInstrumentHistory: async (_id: number,request: InstrumentHistoryRequest) => {
    requests.push(request);const from = request.sinceSeq ?? 0,count = 2 - from,state = Buffer.alloc(36 + count * 64);
    state.writeUInt32LE(count,32);
    for (let channel = 0; channel < 4; ++channel) for (let row = 0; row < count; ++row) {
      const offset = 36 + (channel * count + row) * 16;state.writeBigUInt64LE(BigInt((from + row) * 1000),offset);state.writeDoubleLE(3.3,offset + 8);
    }
    return { subscriptionId: 1,ready: true as const,closed: false,state,kind: "channelHistory" as const,channels: 4,generation: 1,fromSeq: from,toSeq: 2,sealedToSeq: 2,
      availableToSeq: 2,reset: request.generation === undefined,lost: 0,more: false,totalRecorded: 2,overwritten: 0,
      cleared: 0,clockRewinds: 0,explicitResets: 0,sampleIntervalNs: 1000,oldestNs: 0,latestNs: 1000,bufferedSamples: 2,sealedOnly: true };
  } };
}
void (async () => {
  let client = makeClient(),executionActive = true;const firstClient = client, mirrored: ElectricalHistoryBatch[] = [];
  const request = (): void => {
    const bound = client;
    void Panel.readNativeHistory("scope",bound as unknown as CoreClient,"1",(chunk) => ({ componentId: "scope",
      oscope: decodeInstrumentHistory("meters.oscope",chunk.state) as { channels: Array<{ timestampsNs: number[];values: number[] }> } }),
    () => client === bound,(batch) => mirrored.push(batch),executionActive);
  };
  Panel.open("scope","Scope","scope",request,() => {},() => {});
  const panel = panels[0]!;assert.equal(firstClient.requests.length,0,"do not acquire before panel readiness");
  assert.ok(panel.webview.html.includes('type="module"') && panel.webview.html.includes("out-webview") && !panel.webview.html.includes("{{HISTORY_MODULE}}"));
  panel.receive!({ type: "ready" });await settle();
  const first = panel.posted.find((message) => message.type === "historyBatch") as unknown as ElectricalHistoryBatch;
  assert.ok(first);assert.equal(mirrored.length,0,"successful post is not processed");
  assert.equal(firstClient.acknowledgements.length,0,"posting never acknowledges native retention");
  panel.receive!({ type: "historyRequest" });await settle();assert.equal(firstClient.requests.length,1);
  panel.receive!(electricalHistoryReceipt(first));await settle();assert.equal(mirrored.length,1);
  assert.deepEqual(firstClient.acknowledgements,[2]);
  panel.receive!(electricalHistoryReceipt(first));assert.equal(mirrored.length,1,"duplicate receipt never replays the mirror");
  client = makeClient();request();await settle();
  assert.deepEqual(firstClient.released,firstClient.keys,"replacement releases on the original client");
  const fresh = panel.posted.filter((message) => message.type === "historyBatch").at(-1) as unknown as ElectricalHistoryBatch;
  assert.notEqual(fresh.captureId,first.captureId);
  panel.receive!(electricalHistoryReceipt(first));assert.equal(mirrored.length,1);
  panel.receive!(electricalHistoryReceipt(fresh));assert.equal(mirrored.length,2);
  panel.receive!({ type: "ready" });await settle();
  assert.ok(client.released.includes(client.keys[0]!),"reload cancels its previous native lease");
  const reloaded = panel.posted.filter((message) => message.type === "historyBatch").at(-1) as unknown as ElectricalHistoryBatch;
  assert.notEqual(reloaded.captureId,fresh.captureId,"a reloaded browser needs a new capture binding");
  await Panel.freezeNativeHistories(client as unknown as CoreClient);executionActive = false;
  assert.ok(client.released.includes(client.keys[1]!),"freeze transfers the finite native tail before cancelling its lease");
  const frozenReads = client.requests.length;request();await settle();assert.equal(client.requests.length,frozenReads);
  panel.receive!(electricalHistoryReceipt(reloaded));assert.equal(mirrored.length,3,"stopped capture drains without rebinding to the recreated component");
  executionActive = true;request();await settle();
  const resumed = panel.posted.filter((message) => message.type === "historyBatch").at(-1) as unknown as ElectricalHistoryBatch;
  assert.notEqual(resumed.captureId,reloaded.captureId,"new Run rebinds even when native instance ID is reused");
  panel.close!();assert.equal(Panel.has("scope"),false);
  panel.receive!(electricalHistoryReceipt(resumed));assert.equal(mirrored.length,3);
  executionActive=false;
  Panel.open("scope","Scope","scope",request,()=>{},()=>{});
  const inactivePanel=panels.at(-1)!;inactivePanel.receive!({type:"ready"});await settle();
  const inactive=inactivePanel.posted.find(message=>message.type==="historyInit")!;
  executionActive=true;request();await settle();
  const activated=inactivePanel.posted.filter(message=>message.type==="historyInit").at(-1)!;
  assert.notEqual(activated.captureId,inactive.captureId,"opening while stopped must not bind the next Run to an old closed lease");
  inactivePanel.close!();
  Panel.open("audio","Audio <test>","audio",()=>{},()=>{},()=>{});
  const audioPanel=panels.at(-1)!;assert.ok(audioPanel.webview.html.includes("Audio &lt;test&gt;"));
  assert.ok(audioPanel.webview.html.includes("AudioCaptureBuffer.js"));assert.ok(audioPanel.webview.html.includes("media-src blob:"));
  const audioBuffer=new AudioCaptureBuffer();audioBuffer.bind('audio');
  audioBuffer.ingest({type:'historyBatch',captureId:'audio',batchId:1,generation:1,fromSeq:0,toSeq:1,reset:true,payload:{componentId:'audio',audio:{sampleRateHz:48000,timestampsNs:['0'],values:[.25]}}});
  const wav=Buffer.from(audioBuffer.wav(1).bytes);audioPanel.receive!({type:'exportAudio',base64:wav.toString('base64')});await settle();
  assert.equal(savedAudio.length,1);assert.deepEqual(savedAudio[0],wav);
  audioPanel.receive!({type:'exportAudio',base64:Buffer.from('invalid WAV').toString('base64')});await settle();
  assert.equal(savedAudio.length,1);assert.ok(audioPanel.posted.some(message=>message.type==='historyError'));
  audioPanel.close!();
  const diskPath=path.join(fs.mkdtempSync(path.join(require('os').tmpdir(),'lqemu-audio-panel-')),'recording.lqaudio');
  saveTarget={scheme:'file',fsPath:diskPath};const diskClient=makeClient();let producedRows=5000;
  diskClient.readInstrumentHistory=async (_id,request)=>{
    assert.equal(request.maxRows,4096);const from=request.sinceSeq??0,count=Math.min(request.maxRows!,producedRows-from),state=Buffer.alloc(12+count*16);state.writeUInt32LE(count,8);
    for(let i=0;i<count;++i){state.writeBigUInt64LE((BigInt(from+i)*1000000000n+47999n)/48000n,12+i*16);state.writeDoubleLE(.25,20+i*16);}
    return {subscriptionId:1,ready:true,closed:false,state,channels:1,sampleRateHz:48000,sampleIntervalNs:20833,kind:'channelHistory',generation:1,fromSeq:from,toSeq:from+count,sealedToSeq:producedRows,availableToSeq:producedRows,reset:request.generation===undefined,lost:0,more:from+count<producedRows,totalRecorded:producedRows,overwritten:0,cleared:0,clockRewinds:0,explicitResets:0,oldestNs:0,latestNs:Math.ceil((producedRows-1)*1e9/48000),bufferedSamples:count,sealedOnly:true};
  };
  const requestDisk=():void=>{void Panel.readNativeHistory('disk-audio',diskClient as unknown as CoreClient,'1',chunk=>({componentId:'disk-audio',audio:decodeAudioHistory(chunk)}),()=>true,()=>{});};
  Panel.open('disk-audio','Disk audio','audio',requestDisk,()=>{},()=>{});const diskPanel=panels.at(-1)!;
  diskPanel.receive!({type:'ready'});await settle();diskPanel.receive!({type:'startAudioDisk'});
  const until=Date.now()+5000;
  while(diskClient.acknowledgements.at(-1)!==5000){assert.ok(Date.now()<until);await new Promise(resolve=>setTimeout(resolve,2));}
  assert.deepEqual(diskClient.acknowledgements,[4096,5000],'synchronized disk receipt works without any browser receipt');
  assert.equal((await audioJournal.scanAudioJournal(diskPath)).rows,5000);
  Panel.updateAudioControl({status:'running',rate:3});producedRows=6000;
  while(diskClient.acknowledgements.at(-1)!==6000){assert.ok(Date.now()<until,'host pump must find new rows after an empty tail without a browser request');await new Promise(resolve=>setTimeout(resolve,2));}
  assert.equal((await audioJournal.scanAudioJournal(diskPath)).rows,6000);
  assert.equal(diskPanel.posted.filter(message=>message.type==='audioDiskStatus').length,1,'a hidden browser has only one unprocessed progress message');
  const heldStatus=diskPanel.posted.find(message=>message.type==='audioDiskStatus')!;
  diskPanel.receive!({type:'audioDiskStatusSeen',statusId:heldStatus.statusId});await settle();
  assert.ok(diskPanel.posted.some(message=>message.type==='audioDiskStatus' && message.rows===6000));
  diskPanel.receive!({type:'stopAudioDisk'});
  while(!diskPanel.posted.some(message=>message.type==='audioDiskStatus' && message.active===false)){assert.ok(Date.now()<until);const last=diskPanel.posted.filter(message=>message.type==='audioDiskStatus').at(-1)!;diskPanel.receive!({type:'audioDiskStatusSeen',statusId:last.statusId});await new Promise(resolve=>setTimeout(resolve,2));}
  diskPanel.close!();
  const beforeLiveAck=diskClient.acknowledgements.length;
  Panel.updateAudioControl({status:'running',rate:1});
  const requestLive=():void=>{void Panel.readNativeHistory('live-audio',diskClient as unknown as CoreClient,'1',chunk=>({componentId:'live-audio',audio:decodeAudioHistory(chunk)}),()=>true,()=>{});};
  Panel.open('live-audio','Live audio','audio',requestLive,()=>{},()=>{});const livePanel=panels.at(-1)!;livePanel.receive!({type:'ready'});await settle();livePanel.receive!({type:'audioLiveStart'});await settle();
  const liveBatch=livePanel.posted.find(message=>message.type==='audioLiveBatch') as unknown as ElectricalHistoryBatch;
  assert.ok(liveBatch && liveBatch.captureId.startsWith('audio-live-'));assert.equal(diskClient.acknowledgements.length,beforeLiveAck);
  livePanel.receive!({type:'audioLiveProcessed',receipt:{...electricalHistoryReceipt(liveBatch),captureId:'wrong'}});await settle();assert.equal(diskClient.acknowledgements.length,beforeLiveAck);
  livePanel.receive!({type:'audioLiveProcessed',receipt:electricalHistoryReceipt(liveBatch)});await settle();assert.equal(diskClient.acknowledgements.at(-1),4096);
  const control=livePanel.posted.find(message=>message.type==='audioLiveControl')!;
  Panel.updateAudioControl({status:'paused',rate:1.5});Panel.updateAudioControl({status:'running',rate:3});
  assert.equal(livePanel.posted.filter(message=>message.type==='audioLiveControl').length,1,'controls coalesce behind one browser receipt');
  livePanel.receive!({type:'audioLiveControlSeen',controlId:control.controlId});await settle();
  const newest=livePanel.posted.filter(message=>message.type==='audioLiveControl').at(-1)!;assert.equal(newest.rate,3);assert.equal(newest.status,'running');
  Panel.updateAudioControl({status:'stopped',rate:3});await settle();assert.ok(diskClient.released.includes(liveBatch.captureId));
  livePanel.receive!({type:'audioLiveControlSeen',controlId:newest.controlId});await settle();assert.equal(livePanel.posted.filter(message=>message.type==='audioLiveControl').at(-1)!.status,'stopped');
  livePanel.close!();
  console.log("Electrical panels: PASS (actual adapter, ready, processed mirror, Core replacement, reload, stopped drain, Run rebind and disposal)");
})().catch((error: unknown) => { console.error(error);process.exitCode = 1; });
