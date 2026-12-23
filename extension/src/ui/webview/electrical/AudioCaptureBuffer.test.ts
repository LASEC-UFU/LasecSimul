// SPDX-License-Identifier: GPL-3.0-or-later
import { strict as assert } from "assert";
import { AudioCaptureBuffer } from "./AudioCaptureBuffer";
import type { ElectricalHistoryBatch } from "./historyProtocol";
import { decodeAudioHistory } from "../../../core/audioHistoryDecoder";
import type { InstrumentHistoryChunk } from "../../../ipc/CoreClient";

const origin = 9007199254740993n;
function batch(id: number, from: number, count: number, rate = 44100): ElectricalHistoryBatch {
  return { type: "historyBatch", captureId: "audio", batchId: id, generation: 7, fromSeq: from, toSeq: from+count,reset: id===1,
    payload: { componentId: "1",audio: { sampleRateHz: rate,values: Array.from({length:count},(_,i)=>(from+i)%5-2),
      timestampsNs: Array.from({length:count},(_,i)=>(origin+(BigInt(from+i)*1000000000n+BigInt(rate)-1n)/BigInt(rate)).toString()) } } };
}
for (const rate of [1,1000,44100,48000,192000]) {
  const buffer = new AudioCaptureBuffer();buffer.bind("audio");
  for (let index=0;index<4096;index+=257) {
    const page=batch(Math.floor(index/257)+1,index,Math.min(257,4096-index),rate),receipt=buffer.ingest(page);
    assert.deepEqual(buffer.ingest(page),receipt);assert.equal(buffer.rows,page.toSeq);
  }
  const raw=[...buffer.rawRows()];assert.equal(raw[0]!.timestampNs,origin);assert.equal(raw[4095]!.volts,-2);
  const wav=buffer.wav(1),view=new DataView(wav.bytes.buffer);
  assert.equal(wav.bytes.length,56+4096*4);assert.equal(view.getUint16(20,true),3);assert.equal(view.getUint32(24,true),rate);
  assert.equal(view.getUint32(44,true),4096);assert.equal(view.getFloat32(56,true),-1);assert.equal(wav.clipped,1639);
  assert.equal(raw[0]!.volts,-2,"normalization does not change raw volts");
  const before=buffer.rows;
  for (const change of [
    (p:ElectricalHistoryBatch)=>{p.fromSeq++;},
    (p:ElectricalHistoryBatch)=>{p.payload.audio!.values[0]=NaN;},
    (p:ElectricalHistoryBatch)=>{p.payload.audio!.timestampsNs[0]='18446744073709551615';},
    (p:ElectricalHistoryBatch)=>{p.payload.audio!.timestampsNs[1]=p.payload.audio!.timestampsNs[0]!;},
    (p:ElectricalHistoryBatch)=>{p.payload.audio!.timestampsNs[1]=(BigInt(p.payload.audio!.timestampsNs[1]!)+1000000000n).toString();},
    (p:ElectricalHistoryBatch)=>{p.generation++;},
  ]) { const p=batch(99,4096,3,rate);change(p);assert.throws(()=>buffer.ingest(p));assert.equal(buffer.rows,before); }
}
const bounded=new AudioCaptureBuffer(3);bounded.bind('audio');bounded.ingest(batch(1,0,3));
assert.throws(()=>bounded.ingest(batch(2,3,1)),/Gravação cheia/);assert.equal(bounded.rows,3);
const next=batch(2,0,1);next.generation++;next.reset=true;assert.throws(()=>bounded.ingest(next),/Nova execução/);
bounded.clear();bounded.ingest(next);assert.equal(bounded.rows,1);
const discarded=new AudioCaptureBuffer(3);discarded.bind('audio');const received=batch(1,0,3),receipt=discarded.ingest(received);discarded.discard();
assert.deepEqual(discarded.ingest(received),receipt);assert.equal(discarded.rows,0,'lost receipt retry cannot restore explicitly discarded data');
discarded.ingest(batch(2,3,1));assert.equal(discarded.rows,1);
const bytes=Buffer.alloc(44);bytes.writeUInt32LE(2,8);bytes.writeBigUInt64LE(origin,12);bytes.writeDoubleLE(.25,20);bytes.writeBigUInt64LE(origin+20834n,28);bytes.writeDoubleLE(-.5,36);
const chunk={kind:'channelHistory',channels:1,sampleRateHz:48000,state:bytes,fromSeq:9,toSeq:11} as InstrumentHistoryChunk;
assert.deepEqual(decodeAudioHistory(chunk),{sampleRateHz:48000,timestampsNs:[origin.toString(),(origin+20834n).toString()],values:[.25,-.5]});
assert.throws(()=>decodeAudioHistory({...chunk,state:bytes.subarray(0,43)}));assert.throws(()=>decodeAudioHistory({...chunk,sampleRateHz:undefined}));
bytes.writeDoubleLE(Infinity,20);assert.throws(()=>decodeAudioHistory(chunk));
console.log('Audio buffer: PASS (five rational rates, exact uint64, transactional validation, duplicate receipts, capacity, epochs, WAV and clipping)');
