// SPDX-License-Identifier: GPL-3.0-or-later
const assert=require('assert/strict');
/** The Core sample occurred between the two local monotonic timestamps.
 * Browser analysis, file polling and control transport stay outside this bracket. */
async function sampleTime(client){
  const wallBeforeMs=performance.now(),time=await client.getSimulationTime(),wallAfterMs=performance.now();
  assert.ok(Number.isSafeInteger(time.simulatedNs)&&time.simulatedNs>=0);
  return{...time,wallBeforeMs,wallAfterMs};
}
function cadenceBetween(start,end){
  const shortestMs=end.wallBeforeMs-start.wallAfterMs,longestMs=end.wallAfterMs-start.wallBeforeMs;
  assert.ok(start.wallAfterMs>=start.wallBeforeMs&&end.wallAfterMs>=end.wallBeforeMs&&shortestMs>0&&end.simulatedNs>=start.simulatedNs,'Invalid cadence sample brackets');
  const virtualMs=(end.simulatedNs-start.simulatedNs)/1e6,wallMs=(shortestMs+longestMs)/2;
  return{achievedRate:virtualMs/wallMs,achievedRateLowerBound:virtualMs/longestMs,achievedRateUpperBound:virtualMs/shortestMs,wallMs,start,end};
}
/** Test-only inclusive RPC timings; fixed aggregates, no per-sample logging. */
function instrumentHistory(client){
  const leases=new Map(),totals={};
  const subscribe=client.subscribeInstrumentHistory.bind(client);
  client.subscribeInstrumentHistory=async(instance,key)=>{const id=await subscribe(instance,key);leases.set(id,{key,kind:key.startsWith('audio-live-')?'live':'recording'});return id;};
  for(const name of ['readInstrumentHistory','acknowledgeInstrumentHistory']){
    const original=client[name].bind(client);
    client[name]=async(...args)=>{
      const key=(leases.get(args[0])?.kind??'unknown')+'.'+name;
      const row=totals[key]??={calls:0,completed:0,failed:0,totalMs:0,maxMs:0,rows:0,empty:0,notReady:0,more:0};++row.calls;const at=performance.now();
      try{const value=await original(...args);++row.completed;if(name==='readInstrumentHistory'){if(!value.ready)++row.notReady;else{const count=value.toSeq-value.fromSeq;assert.ok(Number.isSafeInteger(count)&&count>=0);row.rows+=count;if(!count)++row.empty;if(value.more)++row.more;
        row.lastPage=Object.fromEntries(['subscriptionId','generation','fromSeq','toSeq','availableToSeq','sealedToSeq','requiredUntilNs','closed'].filter(k=>value[k]!==undefined).map(k=>[k,value[k]]));
        if(Number.isSafeInteger(value.availableToSeq))row.maxUnreadRows=Math.max(row.maxUnreadRows??0,value.availableToSeq-value.toSeq);
      }}else row.lastAck={subscriptionId:args[0],generation:args[1],toSeq:args[2],accepted:value};return value;}
      catch(error){++row.failed;throw error;}
      finally{const ms=performance.now()-at;row.totalMs+=ms;row.maxMs=Math.max(row.maxMs,ms);}
    };
  }
  const unsubscribe=client.unsubscribeInstrumentHistory.bind(client);
  client.unsubscribeInstrumentHistory=async key=>{await unsubscribe(key);for(const [id,lease] of leases)if(lease.key===key)leases.delete(id);};
  return()=>structuredClone(totals);
}
module.exports={sampleTime,cadenceBetween,instrumentHistory};
