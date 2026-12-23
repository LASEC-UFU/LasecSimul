// SPDX-License-Identifier: GPL-3.0-or-later
const assert=require('assert/strict');
const {sampleTime,cadenceBetween,instrumentHistory}=require('./audio-live-timing.cjs');
(async()=>{
  const start={simulatedNs:0,wallBeforeMs:0,wallAfterMs:10},end={simulatedNs:200000000,wallBeforeMs:100,wallAfterMs:110};
  const bounded=cadenceBetween(start,end);assert.equal(bounded.achievedRate,2);assert.ok(bounded.achievedRateLowerBound<2&&bounded.achievedRateUpperBound>2);
  // Including a later 100 ms analysis falsely halves a known 2x interval.
  const contaminated=200/(bounded.wallMs+100);assert.equal(contaminated,1);
  assert.throws(()=>cadenceBetween(end,start));assert.throws(()=>cadenceBetween(start,{...end,wallBeforeMs:5}));
  const reference={async getSimulationTime(){return{simulatedNs:Math.floor(performance.now()*2000000)};}};
  const a=await sampleTime(reference);await new Promise(resolve=>setTimeout(resolve,20));const b=await sampleTime(reference);
  const real=cadenceBetween(a,b);assert.ok(real.achievedRateLowerBound<=2+1e-6&&real.achievedRateUpperBound>=2-1e-6);
  let ready=false;const client={async subscribeInstrumentHistory(){return 9;},async readInstrumentHistory(){return ready?{ready:true,fromSeq:10,toSeq:12,more:true}:{ready:false};},async acknowledgeInstrumentHistory(){return false;},async unsubscribeInstrumentHistory(){}};
  const snapshot=instrumentHistory(client);await client.subscribeInstrumentHistory('audio','audio-live-test');await client.readInstrumentHistory(9);ready=true;await client.readInstrumentHistory(9);assert.equal(await client.acknowledgeInstrumentHistory(9,1,12),false);
  const metrics=snapshot()['live.readInstrumentHistory'];assert.equal(metrics.rows,2);assert.equal(metrics.notReady,1);assert.equal(metrics.more,1);assert.ok(Number.isFinite(metrics.totalMs));await client.unsubscribeInstrumentHistory('audio-live-test');
  console.log('Live timing: PASS '+JSON.stringify({knownRate:2,contaminatedRate:contaminated,realReference:real,metrics}));
})().catch(error=>{console.error(error);process.exitCode=1;});
