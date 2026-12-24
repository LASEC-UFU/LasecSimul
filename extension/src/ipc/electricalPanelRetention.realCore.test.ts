import { strict as assert } from "assert";
import * as fs from "fs";
import * as path from "path";
import * as vm from "vm";
import { ElectricalHistoryFlow } from "../visual/ElectricalHistoryFlow";
import { ElectricalHistorySubscription } from "../visual/ElectricalHistorySubscription";
import { decodeInstrumentHistory } from "../core/instrumentHistoryDecoder";
import { electricalHistoryReceipt, type ElectricalHistoryBatch } from "../ui/webview/electrical/historyProtocol";
import { CoreClient } from "./CoreClient";
import { spawn } from "node:child_process";
import { ElectricalHistoryBuffer } from "../ui/webview/electrical/ElectricalHistoryBuffer";

const root = path.resolve(__dirname,"../../..");
const settle = async (): Promise<void> => { for (let i = 0; i < 4; ++i) await new Promise<void>((resolve) => setImmediate(resolve)); };
const panels: FakePanel[] = [];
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
  exports: exported,module: { exports: exported },console,
  require: (name: string) => {
    if (name === "vscode") return { window: { createWebviewPanel: () => new FakePanel() },ViewColumn: { Active: 1 },Uri: { file: (value: string) => value } };
    if (name === "fs") return fs;if (name === "path") return path;
    if (name === "crypto") return require("crypto");
    if (name.endsWith("ElectricalHistoryFlow")) return { ElectricalHistoryFlow };
    if (name.endsWith("AudioHistoryPump")) return require("../visual/AudioHistoryPump");
    if (name.endsWith("ElectricalHistorySubscription")) return { ElectricalHistorySubscription };
    if (name.endsWith("AudioJournal")) return require("../audio/AudioJournal");
    if (name.endsWith("LiveAudioEncoder")) return require("../audio/LiveAudioEncoder");
    if (name.endsWith("historyProtocol")) return { electricalHistoryReceipt };
    if (name.endsWith("extensionRoot")) return { extensionRoot: () => root };
    if (name.endsWith("standaloneWebview")) return { showInAuxiliaryWindow: async () => {} };
    if (name.endsWith("scopeMirror")) return { mergeScopeHistory: () => { throw new Error("native history must not use timestamp merging"); } };
    throw new Error(`unexpected require ${name}`);
  },
},{ filename: "ElectricalInstrumentPanel.js" });
const Panel = exported.ElectricalInstrumentPanel as typeof import("../ui/panels/ElectricalInstrumentPanel").ElectricalInstrumentPanel;

const delay=(ms:number):Promise<void>=>new Promise(resolve=>setTimeout(resolve,ms));
void(async()=>{
  const executable=process.env.LASECSIMUL_TEST_CORE_SERVER;assert.ok(executable && fs.existsSync(executable));
  const profile=process.env.LASECSIMUL_TEST_RESOURCE_PROFILE ?? "desktop",pipe=`lasecsimul-panel-retention-${process.pid}`;
  const server=spawn(executable,["--serve-core",pipe,"--resource-profile",profile],{windowsHide:true,stdio:["ignore","pipe","pipe"]});
  let log="";
  server.stdout.on("data",(part:Buffer)=>{log=(log+part.toString()).slice(-16384);});
  server.stderr.on("data",(part:Buffer)=>{log=(log+part.toString()).slice(-16384);});
  const exited=new Promise<number|null>((resolve,reject)=>{server.once("exit",resolve);server.once("error",reject);});
  const client=new CoreClient(pipe,{connectTimeoutMs:10000});let active=true,current=true,reads=0,acks=0;
  const registrations:Array<{key:string;id:number}>=[],cancelled:string[]=[];
  const subscribe=client.subscribeInstrumentHistory.bind(client),read=client.readInstrumentHistory.bind(client),
    ack=client.acknowledgeInstrumentHistory.bind(client),unsubscribe=client.unsubscribeInstrumentHistory.bind(client);
  let loseRegistration=true,loseAck=true;
  client.subscribeInstrumentHistory=async(id,key)=>{
    const result=await subscribe(id,key);registrations.push({key,id:result});
    if(loseRegistration){loseRegistration=false;throw new Error("simulated lost registration response");}return result;
  };
  client.readInstrumentHistory=async(id,cursor)=>{++reads;return read(id,cursor);};
  client.acknowledgeInstrumentHistory=async(id,generation,to)=>{
    ++acks;const accepted=await ack(id,generation,to);
    if(loseAck){loseAck=false;throw new Error("simulated lost ACK response");}return accepted;
  };
  client.unsubscribeInstrumentHistory=async key=>{cancelled.push(key);await unsubscribe(key);};
  const records:Array<{id:string;kind:"scope"|"logic";panel:FakePanel;buffer:ElectricalHistoryBuffer;batch:number;request:()=>Promise<void>}>=[];
  const times=(record:typeof records[number]):number[]=>record.buffer.payload?.oscope?.channels[0]?.timestampsNs ?? record.buffer.payload?.logic?.timestampsNs ?? [];
  const ingest=(record:typeof records[number]):void=>{
    for(const message of record.panel.posted){
      if(message.type!=="historyBatch")continue;
      const batch=message as unknown as ElectricalHistoryBatch;
      if(batch.batchId<=record.batch)continue;
      if(record.batch===0)record.buffer.bind(batch.captureId);
      const receipt=record.buffer.ingest(batch);assert.deepEqual(record.buffer.ingest(batch),receipt);
      record.batch=batch.batchId;record.panel.receive!(receipt);record.panel.receive!(receipt);
    }
  };
  try{
    await client.start();await client.setSimulationConfig({maximumStepNs:1000,initialStepNs:1000,adaptiveTimeStep:false,realTimeRate:0});
    const pins=(names:string[])=>names.map(id=>({id,x:0,y:0}));
    const scope=await client.addComponent("meters.oscope",{},pins(["ch1","ch2","ch3","ch4","G"]));
    const logic=await client.addComponent("meters.logic_analyzer",{},pins(Array.from({length:8},(_,i)=>`d${i}`)));
    const rail=await client.addComponent("sources.rail",{voltage:3.3},pins(["out"]));
    const ground=await client.addComponent("other.ground",{},pins(["pin"]));
    await client.connectWire(scope.instanceId,"G",ground.instanceId,"pin");
    for(const pin of ["ch1","ch2","ch3","ch4"])await client.connectWire(rail.instanceId,"out",scope.instanceId,pin);
    for(let i=0;i<8;++i)await client.connectWire(rail.instanceId,"out",logic.instanceId,`d${i}`);
    for(const item of [scope,logic])await client.setProperty(item.instanceId,"sampleIntervalNs",1000);
    await client.step(5000);
    for(const [item,kind,type] of [[scope,"scope","meters.oscope"],[logic,"logic","meters.logic_analyzer"]] as const){
      const id=item.instanceId;
      const request=async()=>Panel.readNativeHistory(id,client,id,chunk=>{
        const decoded=decodeInstrumentHistory(type,chunk.state);assert.ok(decoded);
        return kind==="scope"?{componentId:id,oscope:decoded as NonNullable<typeof records[number]["buffer"]["payload"]>["oscope"]}:
          {componentId:id,logic:decoded as NonNullable<typeof records[number]["buffer"]["payload"]>["logic"]};
      },()=>current,()=>{},active);
      Panel.open(id,kind,kind,()=>{void request();},()=>{},()=>{});
      const panel=panels.at(-1)!;records.push({id,kind,panel,buffer:new ElectricalHistoryBuffer(),batch:0,request});
      panel.receive!({type:"ready"});
    }
    await settle();for(const record of records)await record.request();await settle();
    assert.ok(registrations.length>=3);const repeated=registrations.filter(row=>row.key===registrations[0]!.key);
    assert.equal(repeated.length,2);assert.equal(repeated[0]!.id,repeated[1]!.id,"lost registration returns the same native lease");
    assert.equal(acks,0,"neither native read nor successful post releases credits");
    await client.run();
    for(let cycle=1;cycle<=3;++cycle){
      const horizon=cycle*1023000,deadline=Date.now()+5000;
      while((await client.getSimulationTime()).simulatedNs<horizon){assert.ok(Date.now()<deadline);await delay(1);}
      assert.equal((await client.getSimulationTime()).simulatedNs,horizon);
      await delay(cycle===1?1100:30);assert.equal((await client.getSimulationTime()).simulatedNs,horizon,"missing browser receipt retains the actual producer");
      if(cycle===1){
        const batches=records[1]!.panel.posted.filter(message=>message.type==="historyBatch");
        assert.ok(batches.length>=2);assert.deepEqual(batches[0],batches[1],"lost browser receipt retries the identical batch");
        for(const rate of [1,1.5,2,2.5,3,0]){await client.setSimulationConfig({realTimeRate:rate});await delay(5);assert.equal((await client.getSimulationTime()).simulatedNs,horizon);}
      }
      await client.pause();
      if(cycle<3){
        const until=Date.now()+5000;
        for(;;){
          for(const record of records){await record.request();ingest(record);}
          await delay(10);
          if(records.every(record=>times(record).length===(record.kind==="scope"?horizon/1000+1:horizon/1000)))break;
          assert.ok(Date.now()<until,"browser stores the sealed producer prefix");
        }
        await delay(30);assert.equal((await client.getSimulationTime()).simulatedNs,horizon,"ACK cannot bypass pause");
        await client.resume();
      }
      console.log(`PANEL_NATIVE_HOLD profile=${profile} cycle=${cycle} time=${horizon} processedOnly=1`);
    }
    await client.stopSimulation();active=false;
    await Panel.freezeNativeHistories(client);
    const frozenReads=reads,frozenAcks=acks;
    assert.equal(new Set(cancelled).size,2,"finite cached stop tail releases both native leases");
    for(const row of registrations)await assert.rejects(read(row.id),/ausente/);
    await client.removeComponent(scope.instanceId);await client.removeComponent(logic.instanceId);current=false;
    const until=Date.now()+5000;
    while(records.some(record=>times(record).length<3070)){
      for(const record of records){await record.request();ingest(record);}
      await delay(5);assert.ok(Date.now()<until,"frozen tail drains after native removal");
    }
    assert.equal(reads,frozenReads);assert.equal(acks,frozenAcks,"local stop cache never acknowledges a cancelled native lease");
    for(const record of records){assert.deepEqual(times(record),Array.from({length:3070},(_,i)=>i*1000));
      if(record.kind==="scope")assert.ok(record.buffer.payload!.oscope!.channels.every(channel=>channel.values.every(value=>Math.abs(value-3.3)<1e-6)));
      else assert.ok(record.buffer.payload!.logic!.values.every(row=>row.every(value=>value==="1")));
    }
    assert.ok(acks>2 && !loseAck,"lost native ACK response was retried");
    console.log(`PANEL_NATIVE_STOP profile=${profile} rows=3070 values=1 loss=0 cachedAfterRemove=1 lostRegistration=1 lostAck=1`);
    for(const record of records)record.panel.close!();
    const beforeRun=await client.addComponent("meters.oscope",{},pins(["ch1","ch2","ch3","ch4","G"]));
    await client.setProperty(beforeRun.instanceId,"sampleIntervalNs",1000);current=true;active=false;
    const requestBeforeRun=async()=>Panel.readNativeHistory(beforeRun.instanceId,client,beforeRun.instanceId,
      chunk=>({componentId:beforeRun.instanceId,oscope:decodeInstrumentHistory("meters.oscope",chunk.state) as NonNullable<typeof records[number]["buffer"]["payload"]>["oscope"]}),
      ()=>current,()=>{},active);
    Panel.open(beforeRun.instanceId,"scope","scope",()=>{void requestBeforeRun();},()=>{},()=>{});
    const beforeRunPanel=panels.at(-1)!;
    records.push({id:beforeRun.instanceId,kind:"scope",panel:beforeRunPanel,buffer:new ElectricalHistoryBuffer(),batch:0,request:requestBeforeRun});
    beforeRunPanel.receive!({type:"ready"});await requestBeforeRun();await settle();
    const initialBinding=beforeRunPanel.posted.find(message=>message.type==="historyInit")!;
    assert.ok(!beforeRunPanel.posted.some(message=>message.type==="historyBatch"),"empty stopped instrument waits for first solve");
    await client.run({startPaused:true});active=true;await requestBeforeRun();await settle();
    const activeBinding=beforeRunPanel.posted.filter(message=>message.type==="historyInit").at(-1)!;
    assert.notEqual(initialBinding.captureId,activeBinding.captureId,"first Run replaces a lease acquired while stopped");
    await client.resume();const advanceDeadline=Date.now()+3000;
    while((await client.getSimulationTime()).simulatedNs===0){assert.ok(Date.now()<advanceDeadline);await delay(1);}
    await client.pause();await requestBeforeRun();await settle();
    assert.ok(beforeRunPanel.posted.some(message=>message.type==="historyBatch" && message.captureId===activeBinding.captureId),"new Run receives its own native data");
    await client.stopSimulation();active=false;await Panel.freezeNativeHistories(client);
    console.log(`PANEL_NATIVE_FIRST_RUN profile=${profile} inactiveRebound=1 acquired=1`);
  }catch(error){console.error(log);throw error;}
  finally{
    for(const record of records)record.panel.close!();
    await client.stop();const code=await Promise.race([exited,delay(3000).then(()=>"timeout" as const)]);
    if(code==="timeout"){server.kill();await exited;throw new Error("Core shutdown timeout");}assert.equal(code,0);
  }
  console.log(`Electrical panel retention real Core: PASS profile=${profile}`);
})().catch((error:unknown)=>{console.error(error);process.exitCode=1;});
