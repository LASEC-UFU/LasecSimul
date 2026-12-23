import { strict as assert } from "assert";
import { ElectricalHistoryFlow } from "./ElectricalHistoryFlow";
import { ElectricalHistoryBuffer } from "../ui/webview/electrical/ElectricalHistoryBuffer";
import { electricalHistoryReceipt, type ElectricalHistoryBatch } from "../ui/webview/electrical/historyProtocol";
import type { InstrumentHistoryChunk, InstrumentHistoryRequest } from "../ipc/CoreClient";

const settle = async (): Promise<void> => { for (let i = 0; i < 3; ++i) await new Promise<void>((resolve) => setImmediate(resolve)); };
function chunk(fromSeq: number, toSeq: number, more = false): InstrumentHistoryChunk {
  return { state: Buffer.alloc(0), kind: "channelHistory", channels: 1, generation: 1, fromSeq, toSeq,
    sealedToSeq: toSeq, availableToSeq: toSeq, reset: fromSeq === 0, lost: 0, more,
    totalRecorded: toSeq, overwritten: 0, cleared: 0, clockRewinds: 0, explicitResets: 0,
    sampleIntervalNs: 1000, oldestNs: 0, latestNs: (toSeq - 1) * 1000, bufferedSamples: toSeq, sealedOnly: true };
}

void (async () => {
  const requests: InstrumentHistoryRequest[] = [], posts: ElectricalHistoryBatch[] = [], errors: string[] = [];
  const available = [chunk(0,2,true),chunk(2,3),{ ...chunk(5,6), lost: 2 }];
  const buffer = new ElectricalHistoryBuffer();buffer.bind("capture");
  const flow = new ElectricalHistoryFlow("capture", {
    read: async (request) => { requests.push(request);return available.shift()!; },
    decode: (data) => ({ componentId: "scope", oscope: { channels: [{ timestampsNs:
      Array.from({ length: data.toSeq - data.fromSeq }, (_, i) => (data.fromSeq + i) * 1000),
      values: Array(data.toSeq - data.fromSeq).fill(3.3) as number[] }] } }),
    post: async (batch) => { posts.push(batch);return false; },error: (message) => errors.push(message),current: () => true,
  }, 60_000);
  await flow.poll();await settle();await flow.poll();
  assert.equal(requests.length,1,"a successful or failed post never advances the cursor");
  const first = posts[0]!;
  assert.equal(flow.processed({ ...electricalHistoryReceipt(first), captureId: "old" }),false);
  assert.equal(flow.processed({ ...electricalHistoryReceipt(first), toSeq: first.toSeq + 1 }),false);
  flow.resend();await settle();assert.equal(posts[1],first,"retry uses exactly the same batch");
  assert.equal(flow.processed(buffer.ingest(first)),true);await settle();
  assert.equal(requests.length,2,"more pages drain only after processing");
  assert.equal(requests[1]!.sinceSeq,2);assert.equal(requests[1]!.generation,1);
  const last = posts.at(-1)!;assert.equal(flow.processed(buffer.ingest(last)),true);
  assert.equal(flow.processed(electricalHistoryReceipt(first)),false,"old receipt cannot consume a new batch");
  assert.deepEqual(buffer.payload!.oscope!.channels[0]!.timestampsNs,[0,1000,2000]);
  await flow.poll();await flow.poll();assert.equal(requests.length,3);
  assert.ok(errors.some((message) => message.includes("lacuna de 2")));
  flow.dispose();assert.equal(flow.processed(electricalHistoryReceipt(last)),false);

  let finish!: (value: InstrumentHistoryChunk) => void;
  let current = true, latePosts = 0;
  const stale = new ElectricalHistoryFlow("stale", {
    read: () => new Promise((resolve) => { finish = resolve; }),decode: () => ({ componentId: "scope" }),
    post: async () => { ++latePosts;return true; },error: () => {},current: () => current,
  });
  const reading = stale.poll();current = false;finish(chunk(0,1));await reading;
  assert.equal(latePosts,0,"old Core response is discarded after rebind");stale.dispose();
  let emptyReads = 0, decoded = 0;
  const waiting = new ElectricalHistoryFlow("waiting", {
    read: async () => { ++emptyReads;return { ...chunk(0,0),kind: "vectorHistory",channels: 0 }; },
    decode: () => { ++decoded;return undefined; },post: async () => { throw new Error("uninitialized schema must not be posted"); },
    error: () => { throw new Error("empty schema is not an acquisition error"); },current: () => true,
  });
  await waiting.poll();await waiting.poll();assert.equal(emptyReads,2);assert.equal(decoded,0);waiting.dispose();
  let closedErrors=0;
  const closedEmpty=new ElectricalHistoryFlow("closed-empty",{
    read:async()=>({...chunk(0,0),kind:"vectorHistory",channels:0,closed:true}),
    decode:()=>undefined,post:async()=>true,current:()=>true,error:message=>{assert.ok(message.includes("encerrada"));++closedErrors;},
  });
  await closedEmpty.poll();await closedEmpty.poll();assert.equal(closedErrors,1,"closed empty capture is visible rather than waiting for a schema forever");closedEmpty.dispose();
  const finalChunks = [chunk(0,2),chunk(2,4,true),chunk(4,5)];let nativeReads = 0, nativeCurrent = true;
  const finalPosts: ElectricalHistoryBatch[] = [],finalBuffer = new ElectricalHistoryBuffer();finalBuffer.bind("final");
  const final = new ElectricalHistoryFlow("final",{
    read: async () => { ++nativeReads;return finalChunks.shift()!; },
    decode: (data) => ({ componentId: "scope",oscope: { channels: [{ timestampsNs:
      Array.from({ length: data.toSeq - data.fromSeq },(_,i) => (data.fromSeq + i) * 1000),values: Array(data.toSeq - data.fromSeq).fill(7) as number[] }] } }),
    post: async (batch) => { finalPosts.push(batch);return true; },error: (message) => { throw new Error(message); },current: () => nativeCurrent,
  },60_000);
  await final.poll();await settle();const freezing = final.freeze();assert.equal(final.freeze(),freezing);await freezing;
  assert.equal(nativeReads,3,"freeze reads finite pages without waiting for the first browser receipt");nativeCurrent = false;
  for (let i = 0; i < 3; ++i) { assert.equal(final.processed(finalBuffer.ingest(finalPosts.at(-1)!)),true);await settle(); }
  await final.poll();assert.equal(nativeReads,3);assert.deepEqual(finalBuffer.payload!.oscope!.channels[0]!.timestampsNs,[0,1000,2000,3000,4000]);
  final.dispose();
  let readsAck=0,ackAttempts=0,mirrorCount=0,releases=0;
  let accept!:()=>void;
  const ackPosts:ElectricalHistoryBatch[]=[],ackErrors:string[]=[];
  const ackBuffer=new ElectricalHistoryBuffer();ackBuffer.bind("ack");
  const ackFlow=new ElectricalHistoryFlow("ack",{
    read:async()=>++readsAck===1?chunk(0,1,true):chunk(1,2),
    decode:data=>({componentId:"scope",oscope:{channels:[{timestampsNs:[data.fromSeq*1000],values:[3.3]}]}}),
    post:async batch=>{ackPosts.push(batch);return true;},current:()=>true,error:message=>{ackErrors.push(message);},
    processed:()=>{++mirrorCount;},release:async()=>{++releases;},
    acknowledge:async()=>{if(++ackAttempts===1)throw new Error("lost ACK response");await new Promise<void>(resolve=>{accept=resolve;});},
  },60000);
  await ackFlow.poll();await settle();
  const receipt=ackBuffer.ingest(ackPosts[0]!);assert.equal(ackAttempts,0);
  assert.equal(ackFlow.processed(receipt),true);await settle();
  assert.equal(readsAck,1,"failed native ACK never advances the read cursor");
  assert.equal(mirrorCount,1);assert.equal(ackAttempts,1);assert.equal(ackErrors.length,1);
  ackFlow.resend();await settle();assert.equal(ackAttempts,2);assert.equal(ackPosts.length,1,"ACK retry does not need another browser receipt");
  assert.equal(ackFlow.processed(receipt),false);assert.equal(mirrorCount,1);
  await ackFlow.poll();assert.equal(readsAck,1,"in-flight ACK still owns the pending batch");
  accept();await settle();assert.equal(readsAck,2);assert.equal(ackPosts.length,2);
  ackFlow.dispose();ackFlow.dispose();await settle();assert.equal(releases,1);
  const emptyFrozen=new ElectricalHistoryFlow("empty",{read:async()=>undefined,decode:()=>undefined,post:async()=>true,
    error:()=>{},current:()=>true,release:async()=>{++releases;}});
  await emptyFrozen.freeze();await emptyFrozen.poll();emptyFrozen.dispose();
  let diskReady=false,diskReads=0;const durable:number[]=[];
  const diskDrain:ElectricalHistoryFlow=new ElectricalHistoryFlow('disk-drain',{
    read:async()=>++diskReads===1?chunk(0,1,true):{...chunk(1,2),closed:true},
    decode:()=>({componentId:'audio'}),post:async batch=>{if(diskReady){durable.push(batch.fromSeq);diskDrain.processed(electricalHistoryReceipt(batch));}return true;},
    current:()=>true,error:message=>{throw new Error(message);},
  },60000);
  await diskDrain.poll();await settle();await assert.rejects(diskDrain.drainFrozen(10),/Gravação em disco ainda pendente/);
  assert.equal(diskReads,2,'failed drain preserves the finite cache instead of rereading or discarding it');
  diskReady=true;diskDrain.resend();await diskDrain.drainFrozen();assert.deepEqual(durable,[0,1]);diskDrain.dispose();
  console.log("Electrical history flow: PASS (processed cursor, bounded pending batch, retry, gap failure and stale Core)");
})().catch((error: unknown) => { console.error(error);process.exitCode = 1; });
