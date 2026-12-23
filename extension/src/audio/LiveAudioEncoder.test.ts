// SPDX-License-Identifier: GPL-3.0-or-later
import {strict as assert} from 'assert';
import {LiveAudioEncoder} from './LiveAudioEncoder';
import type {ElectricalHistoryBatch} from '../ui/webview/electrical/historyProtocol';
const origin=9007199254740993n;
const batch:ElectricalHistoryBatch={type:'historyBatch',captureId:'live',batchId:1,generation:2,fromSeq:0,toSeq:3,reset:true,payload:{componentId:'audio',audio:{sampleRateHz:48000,timestampsNs:[0,1,2].map(i=>(origin+(BigInt(i)*1000000000n+47999n)/48000n).toString()),values:[.25,-0,.75]}}};
const encoder=new LiveAudioEncoder('live'),packet=encoder.encode(batch),view=new DataView(packet.values);
assert.equal(packet.values.byteLength,24);assert.equal(packet.firstNs,origin.toString());assert.equal(packet.lastNs,batch.payload.audio!.timestampsNs[2]);
assert.equal(view.getFloat64(0,true),.25);assert.ok(Object.is(view.getFloat64(8,true),-0));assert.equal(view.getFloat64(16,true),.75);
assert.deepEqual(new Uint8Array(encoder.encode(batch).values),new Uint8Array(packet.values));
const invalid={...batch,captureId:'bad'};assert.throws(()=>encoder.encode(invalid));
const badTime=structuredClone(batch);badTime.payload.audio!.timestampsNs[1]=(origin+20840n).toString();assert.throws(()=>new LiveAudioEncoder('live').encode(badTime),/Grade temporal/);
const badValue=structuredClone(batch);badValue.payload.audio!.values[1]=NaN;assert.throws(()=>new LiveAudioEncoder('live').encode(badValue));
console.log('Live encoder: PASS (compact binary, exact uint64 endpoints, signed zero and full host validation)');
