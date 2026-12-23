// SPDX-License-Identifier: GPL-3.0-or-later
import {strict as assert} from 'assert';
import {LivePcmQueue} from './LivePcmQueue';
for(const outputRate of [44100,48000])for(const inputRate of [44100,48000,192000])for(const rate of [1,1.5,2,2.5,3]){
  const n=4096,data=Float32Array.from({length:n},(_,i)=>Math.sin(i*.021)),a=new LivePcmQueue(inputRate,outputRate),b=new LivePcmQueue(inputRate,outputRate);
  assert.equal(a.push(1,data),true);
  // Streaming packet boundaries must not change resampling positions.
  let from=0,id=1;const actual:number[]=[];while(from<n || b.queuedRows){
    if(from<n && b.queuedRows<2048){const len=Math.min(73,n-from);assert.equal(b.push(id++,data.slice(from,from+len)),true);from+=len;}
    if(from===n)b.finish();const out=new Float32Array(19),written=b.render(out,rate);actual.push(...out.subarray(0,written));
  }
  a.finish();const expected:number[]=[];while(a.queuedRows){const out=new Float32Array(19),written=a.render(out,rate);expected.push(...out.subarray(0,written));}
  assert.equal(actual.length,expected.length);for(let i=0;i<actual.length;++i)assert.ok(Math.abs(actual[i]!-expected[i]!)<1e-6);
  assert.equal(a.consumedRows,n);assert.equal(b.consumedRows,n);
}
const bounded=new LivePcmQueue(48000,48000,1024);assert.equal(bounded.push(1,new Float32Array(1024)),true);assert.equal(bounded.push(2,new Float32Array(1)),false);
assert.equal(bounded.push(1,new Float32Array(1024)),true);assert.equal(bounded.queuedRows,1024);
const free=new Float32Array(128);bounded.render(free,0);assert.equal(bounded.queuedRows,0);assert.deepEqual(bounded.takeCompleted(),[1]);
const single=new LivePcmQueue(48000,48000);single.push(1,new Float32Array([.5]));assert.equal(single.render(new Float32Array(128),0),128);assert.equal(single.queuedRows,0);
const switched=new LivePcmQueue(48000,48000);switched.push(1,Float32Array.from({length:1024},(_,i)=>i/1024));
switched.render(new Float32Array(128),1);assert.equal(switched.consumedRows,128);switched.render(new Float32Array(128),3);assert.equal(switched.consumedRows,512);
// Every fill below the warm-up target must still admit the largest legal page.
for(const capacity of [1024,4096,8192,16384])for(const inputRate of [44100,48000,192000])for(const rate of [0,1,1.5,2,2.5,3]){
  const queue=new LivePcmQueue(inputRate,48000,capacity),target=queue.warmupRows(rate),page=Math.min(capacity,4096);
  assert.ok(target>=1&&target<=capacity);assert.ok(target-1+page<=capacity);
}
assert.equal(new LivePcmQueue(48000,48000).warmupRows(3),4097);
console.log('Live PCM: PASS (rates, streaming boundaries, capacity, duplicate block, Livre and rate switch)');
