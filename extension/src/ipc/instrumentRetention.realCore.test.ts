import * as assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { existsSync } from "node:fs";
import { CoreClient } from "./CoreClient";

const delay=(ms:number):Promise<void>=>new Promise(resolve=>setTimeout(resolve,ms));
interface Page {subscriptionId:number;ready:boolean;closed:boolean;generation:number;fromSeq:number;toSeq:number;
  availableToSeq:number;sealedToSeq:number;more:boolean;lost:number;stateHex:string;kind:string;channels:number;}
void(async()=>{
  const executable=process.env.LASECSIMUL_TEST_CORE_SERVER;
  assert.ok(executable && existsSync(executable));
  const profile=process.env.LASECSIMUL_TEST_RESOURCE_PROFILE ?? "desktop";
  const pipe=`lasecsimul-retention-${process.pid}`;
  const server=spawn(executable,["--serve-core",pipe,"--resource-profile",profile],{windowsHide:true,stdio:["ignore","pipe","pipe"]});
  let log="";
  server.stdout.on("data",(part:Buffer)=>{log=(log+part.toString()).slice(-16384);});
  server.stderr.on("data",(part:Buffer)=>{log=(log+part.toString()).slice(-16384);});
  const exited=new Promise<number|null>((resolve,reject)=>{server.once("exit",resolve);server.once("error",reject);});
  const client=new CoreClient(pipe,{connectTimeoutMs:10000});
  const subscribe=async(instanceId:string)=>(await client.request("subscribeInstrumentHistory",{instanceId}) as {subscriptionId:number}).subscriptionId;
  const read=async(subscriptionId:number,sinceSeq?:number,generation?:number,maxRows=127):Promise<Page>=>
    await client.request("readInstrumentHistory",{subscriptionId,sinceSeq,generation,maxRows}) as Page;
  const ack=async(subscriptionId:number,generation:number,toSeq:number)=>(await client.request("acknowledgeInstrumentHistory",{subscriptionId,generation,toSeq}) as {accepted:boolean}).accepted;
  const unsubscribe=async(subscriptionId:number)=>client.request("unsubscribeInstrumentHistory",{subscriptionId});
  const rows=(page:Page):number[]=>{
    const state=Buffer.from(page.stateHex,"hex");let offset:number,stride:number;
    if(page.kind==="channelHistory"){offset=page.channels*8+4;stride=16;}
    else {offset=12;stride=8;for(let ch=0;ch<page.channels;++ch){stride+=Math.ceil(state.readUInt16LE(offset+6)/8);offset+=14+state.readUInt16LE(offset)+state.readUInt16LE(offset+2)+state.readUInt16LE(offset+4);}offset+=4;}
    return Array.from({length:page.toSeq-page.fromSeq},(_,i)=>Number(state.readBigUInt64LE(offset+i*stride)));
  };
  const drain=async(id:number,cursor:number,times:number[],through=Number.MAX_SAFE_INTEGER):Promise<Page>=>{
    let page:Page;
    do {page=await read(id,cursor,undefined,Math.min(127,through-cursor));assert.ok(page.ready);assert.equal(page.lost,0);assert.equal(page.fromSeq,cursor);
      const ts=rows(page);assert.deepEqual(ts,Array.from({length:ts.length},(_,i)=>(cursor+i)*1000));
      times.push(...ts);cursor=page.toSeq;
      assert.equal(await ack(id,page.generation,cursor),true);
    }while(page.more && cursor<through);
    return page;
  };
  const waitHeld=async(expected:number)=>{
    const deadline=Date.now()+3000;
    while((await client.getSimulationTime()).simulatedNs<expected){assert.ok(Date.now()<deadline,"producer reaches credit horizon");await delay(1);}
    assert.equal((await client.getSimulationTime()).simulatedNs,expected);
    await delay(40);assert.equal((await client.getSimulationTime()).simulatedNs,expected,"no advance while consumer withholds ACK");
  };
  try {
    await client.start();await client.setSimulationConfig({maximumStepNs:1000,initialStepNs:1000,adaptiveTimeStep:false,realTimeRate:0});
    const pins=(names:string[])=>names.map(id=>({id,x:0,y:0}));
    const scope=await client.addComponent("meters.oscope",{},pins(["ch1","ch2","ch3","ch4","G"]));
    const logic=await client.addComponent("meters.logic_analyzer",{},pins(Array.from({length:8},(_,i)=>`d${i}`)));
    for(const item of [scope,logic]) await client.setProperty(item.instanceId,"sampleIntervalNs",1000);
    await client.step(5000);
    const analog=await subscribe(scope.instanceId),first=await subscribe(logic.instanceId),second=await subscribe(logic.instanceId);
    const initial=await read(first);assert.ok(initial.ready);assert.equal(initial.fromSeq,0);
    assert.equal(await ack(first,initial.generation,initial.toSeq+1),false,"undelivered ACK rejected");
    assert.deepEqual(await read(first),initial,"retry reads exactly the same immutable page");
    await client.run();
    const firstTimes:number[]=[],secondTimes:number[]=[];let firstCursor=0,secondCursor=0;
    for(let cycle=1;cycle<=3;++cycle){
      const horizon=cycle*1023000;await waitHeld(horizon);
      for(const rate of cycle===1?[1,1.5,2,2.5,3,0]:[0]){
        await client.setSimulationConfig({realTimeRate:rate});await delay(10);
        assert.equal((await client.getSimulationTime()).simulatedNs,horizon,"rate change cannot bypass native retention");
      }
      await client.setProperty(scope.instanceId,"sampleIntervalNs",1000);
      const a=await drain(first,firstCursor,firstTimes,horizon/1000);firstCursor=a.toSeq;
      if(cycle<3){
        await delay(20);assert.equal((await client.getSimulationTime()).simulatedNs,horizon,"second reader still holds producer");
        const b=await drain(second,secondCursor,secondTimes,horizon/1000);secondCursor=b.toSeq;
      }
      console.log(`NATIVE_RETENTION_HOLD profile=${profile} cycle=${cycle} time=${horizon} loss=0`);
    }
    await client.pause();const held=(await client.getSimulationTime()).simulatedNs;
    await delay(10);assert.equal((await client.getSimulationTime()).simulatedNs,held);
    const beforeStop=await client.getInstrumentHistory(logic.instanceId,{sealedOnly:false});
    await client.stopSimulation();
    await client.removeComponent(logic.instanceId);await client.removeComponent(scope.instanceId);
    const tail=await drain(first,firstCursor,firstTimes);assert.ok(tail.closed);assert.equal(tail.toSeq,beforeStop.availableToSeq);
    const slow=await drain(second,secondCursor,secondTimes);assert.ok(slow.closed);assert.deepEqual(secondTimes,firstTimes);
    const analogTimes:number[]=[];const stoppedAnalog=await drain(analog,0,analogTimes);assert.ok(stoppedAnalog.closed);
    assert.deepEqual(analogTimes,firstTimes);
    assert.equal(await ack(first,tail.generation-1,tail.toSeq),false);
    for(const id of [analog,first,second])await unsubscribe(id);
    await assert.rejects(read(first),/ausente/);
    console.log(`NATIVE_RETENTION_STOP profile=${profile} rows=${firstTimes.length} sameAnalogDigital=1 removedReadable=1 finalTail=1`);

    const scope2=await client.addComponent("meters.oscope",{},pins(["ch1","ch2","ch3","ch4","G"]));
    await client.setProperty(scope2.instanceId,"sampleIntervalNs",1000);await client.step(5000);
    const analog2=await subscribe(scope2.instanceId);await client.run();await waitHeld(8191000);
    await client.stopSimulation();
    const analogTimes2:number[]=[];const page=await drain(analog2,0,analogTimes2);
    assert.ok(page.closed);assert.equal(page.toSeq,8192);assert.equal(analogTimes2.length,8192);
    await unsubscribe(analog2);
    console.log(`NATIVE_RETENTION_ANALOG profile=${profile} horizon=8191000 rows=8192 loss=0`);
  } catch(error){console.error(log);throw error;}
  finally {
    await client.stop();const code=await Promise.race([exited,delay(3000).then(()=>"timeout" as const)]);
    if(code==="timeout"){server.kill();await exited;throw new Error("Core shutdown timeout");}
    assert.equal(code,0);
  }
  console.log(`Native instrument retention real Core: PASS profile=${profile}`);
})().catch((error:unknown)=>{console.error(error);process.exitCode=1;});
