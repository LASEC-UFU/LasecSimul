// SPDX-License-Identifier: GPL-3.0-or-later
import * as assert from "assert";
import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import { createHash } from "crypto";
import { CoreClient } from "../ipc/CoreClient";
import { CoreProcess } from "../ipc/CoreProcess";
import { decodeInstrumentHistory } from "../core/instrumentHistoryDecoder";
import type { InstrumentHistoryPayload } from "../ui/webview/messages";
import { ProjectSerializer } from "../project/ProjectSerializer";
import { createEmptyProject } from "../project/ProjectTypes";
import type { McuCommandOptions } from "./mcuCommands";
import { ElectricalHistoryFlow } from "../visual/ElectricalHistoryFlow";
import { ElectricalHistorySubscription } from "../visual/ElectricalHistorySubscription";
import { ElectricalHistoryBuffer } from "../ui/webview/electrical/ElectricalHistoryBuffer";
const required=(key:string)=>{const value=process.env[key];if(!value)throw new Error(`Missing ${key}`);return value;};
const host=required("LQEMU_AVR_CLOCK_CORE"),provider=required("LQEMU_AVR_CLOCK_PROVIDER");
const descriptor=required("LQEMU_AVR_CLOCK_DESCRIPTOR"),firmware=required("LQEMU_AVR_CLOCK_FIRMWARE");
const model=required("LQEMU_AVR_CLOCK_MODEL"),output=required("LQEMU_AVR_CLOCK_OUTPUT");
const rate=process.env.LQEMU_AVR_CLOCK_RATE??"0";let selected="";
const Module=require("module") as {_load:(name:string,parent:NodeModule|null,main:boolean)=>unknown},load=Module._load;
Module._load=function(name,parent,main):unknown{
  if(name==="vscode")return {env:{language:"pt-BR"},workspace:{getConfiguration:(section:string)=>({get:(key:string,fallback:unknown)=>
    section==="lasecsimul.lqemu"&&key==="avrProviderPath"?provider:fallback})},
    window:{showOpenDialog:async()=>selected?[{fsPath:selected}]:undefined,showErrorMessage:async()=>undefined,showWarningMessage:async()=>undefined}};
  return load.call(this,name,parent,main);
};
const commands=require("./mcuCommands") as typeof import("./mcuCommands");
const projects=require("../project/projectCommands") as typeof import("../project/projectCommands");
const lifecycle=require("../core/coreLifecycle") as typeof import("../core/coreLifecycle");
const {insertCheckedMcuCommand}=require("./checkedMcuInsertion") as typeof import("./checkedMcuInsertion");
const {state,coreInstanceIdByComponentId}=require("../state") as typeof import("../state");
Module._load=load;
(async()=>{
  assert.ok(model==="atmega328p"||model==="atmega32u4");
  const folder=fs.mkdtempSync(path.join(os.tmpdir(),"avr-clock-editor-")),old=path.join(folder,"original"),moved=path.join(folder,"moved with spaces");
  fs.mkdirSync(old);fs.mkdirSync(moved);const descriptorName="clock-chip.lqchip",firmwareName="clock-sketch.elf";
  fs.copyFileSync(descriptor,path.join(old,descriptorName));fs.copyFileSync(firmware,path.join(old,firmwareName));
  const serializer=new ProjectSerializer(),project=createEmptyProject(),oldFile=path.join(old,"clock.lsproj");
  await serializer.save(oldFile,project);state.currentProjectFilePath=oldFile;state.schematicState=projects.projectToWebviewState(await serializer.load(oldFile),old);
  const pipe=`avr-clock-${process.pid}`,processHost=new CoreProcess({executablePath:host,pipeName:pipe}),client=new CoreClient(pipe,{connectTimeoutMs:15000});
  let exitCode:number|null|undefined;processHost.onExit(code=>{exitCode=code;});
  const warnings:string[]=[];const options:McuCommandOptions={syncSchematicPanel:()=>{},reportCoreWarning:(action,error)=>{warnings.push(`${action}: ${String(error)}`);},
    gatherInternalComponentSnapshots:()=>undefined,readSourceManifest:()=>undefined,writeSourceManifest:async()=>undefined,refreshUnifiedCatalogState:async()=>{}};
  const receipts:Array<{sessionExecutionId:string;launchGeneration:string}>=[];
  const originalLoad=client.loadCheckedMcuFirmware.bind(client);client.loadCheckedMcuFirmware=async(...args)=>{
    const result=await originalLoad(...args);receipts.push(result.runtimeIdentity);return result;
  };
  const wait=async(condition:()=>Promise<boolean>)=>{const end=Date.now()+60000;while(!(await condition())){assert.ok(Date.now()<end,"AVR clock editor timed out");await new Promise(resolve=>setTimeout(resolve,2));}};
  const histories:Array<{epoch:number;generation:number;rows:number;digitalSha256:string;analogSha256:string;transitions:Array<{ns:number;value:string}>}>=[];
  const traces:unknown[]=[];
  const activeCaptures:Array<{flow:ElectricalHistoryFlow;lease:ElectricalHistorySubscription;life:{active:boolean}}>=[];
  try{
    processHost.start();await client.start();state.coreClient=client;state.simulationStatus="stopped";
    selected=path.join(old,descriptorName);assert.strictEqual(await insertCheckedMcuCommand({...options,ensureCoreConnected:async()=>true,nextId:()=>"avr"}),true,JSON.stringify(warnings));
    assert.strictEqual(receipts.length,0);selected=path.join(old,firmwareName);await commands.chooseMcuFirmwareCommand("avr",options);
    project.components=state.schematicState.components.map(projects.webviewComponentToProjectComponent);
    await serializer.save(oldFile,projects.projectWithRelativeExternalRefs(project,oldFile));const portable=await serializer.load(oldFile);
    assert.strictEqual(portable.components[0]!.checkedMcu!.chipDescriptor,descriptorName);assert.strictEqual(portable.components[0]!.properties.firmwarePath,firmwareName);
    assert.ok(!JSON.stringify(portable).includes(provider));
    for(const name of [descriptorName,firmwareName,"clock.lsproj"])fs.copyFileSync(path.join(old,name),path.join(moved,name));
    state.currentProjectFilePath=path.join(moved,"clock.lsproj");state.schematicState=projects.projectToWebviewState(await serializer.load(state.currentProjectFilePath),moved);
    await lifecycle.rebuildCoreFromSchematicState();const id=coreInstanceIdByComponentId.get("avr")!;assert.ok(id);
    const pin=model==="atmega32u4"?"PC7":"PB5";
    const resistor=(await client.addComponent("passive.resistor",{resistance:1000})).instanceId,ground=(await client.addComponent("other.ground",{})).instanceId;
    await client.connectWire(id,pin,resistor,"p1");await client.connectWire(resistor,"p2",ground,"pin");
    const logic=(await client.addComponent("meters.logic_analyzer",{},Array.from({length:8},(_,i)=>({id:`d${i}`,x:0,y:0})))).instanceId;
    await client.setProperty(logic,"sampleIntervalNs",20000);await client.connectWire(id,pin,logic,"d0");
    for(let i=1;i<8;++i)await client.connectWire(logic,`d${i}`,ground,"pin");
    const scope=(await client.addComponent("meters.oscope",{},["ch1","ch2","ch3","ch4","G"].map(id=>({id,x:0,y:0})))).instanceId;
    await client.setProperty(scope,"sampleIntervalNs",20000);await client.connectWire(id,pin,scope,"ch1");
    for(const input of ["ch2","ch3","ch4","G"])await client.connectWire(scope,input,ground,"pin");
    for(let epoch=0;epoch<2;++epoch){
      await client.setSimulationConfig({realTimeRate:rate==="switch"?1:Number(rate)});
      await client.run({startPaused:true});state.simulationStatus="running";
      const execution=(await client.getExecutionIdentity()).sessionExecutionId;assert.notStrictEqual(execution,"0");
      assert.strictEqual((await client.getSimulationTime()).simulatedNs,0);
      assert.deepStrictEqual(await commands.ensureAllMcuFirmwareUpToDate(options),{ok:true});assert.strictEqual(receipts.length,epoch+1);
      assert.strictEqual(receipts[epoch]!.sessionExecutionId,execution);
      assert.deepStrictEqual(await commands.ensureAllMcuFirmwareUpToDate(options),{ok:true});assert.strictEqual(receipts.length,epoch+1);
      assert.strictEqual((await client.getSimulationTime()).simulatedNs,0);
      let stopping=false,switched=false;const errors:string[]=[];
      const onError=(message:string)=>{if(!(stopping&&message.startsWith("Captura encerrada.")))errors.push(message);};
      const captures=([[logic,"meters.logic_analyzer"],[scope,"meters.oscope"]] as const).map(([instrument,type],index)=>{
        const key=`avr-clock-${epoch}-${index}`,buffer=new ElectricalHistoryBuffer();buffer.bind(key);
        const lease=new ElectricalHistorySubscription(client,instrument,key,onError),life={active:true};
        const meta={generation:0,pages:0,acknowledgements:0,overwritten:0};let flow!:ElectricalHistoryFlow;
        flow=new ElectricalHistoryFlow(key,{
          read:async request=>{const chunk=await lease.read(request);if(chunk){assert.strictEqual(chunk.lost,0);
            meta.generation=chunk.generation;meta.overwritten=Math.max(meta.overwritten,chunk.overwritten);}return chunk;},
          decode:chunk=>{const decoded=decodeInstrumentHistory(type,chunk.state);assert.ok(decoded);
            return type==="meters.oscope"?{componentId:instrument,oscope:decoded as InstrumentHistoryPayload["oscope"]}:
              {componentId:instrument,logic:decoded as InstrumentHistoryPayload["logic"]};},
          post:async batch=>{const receipt=buffer.ingest(batch);++meta.pages;assert.strictEqual(flow.processed(receipt),true);return true;},
          acknowledge:async(generation,to)=>{await lease.acknowledge(generation,to);++meta.acknowledgements;},
          release:()=>lease.release(),error:onError,current:()=>life.active,
        },1000,512);
        activeCaptures.push({flow,lease,life});return {flow,lease,life,buffer,meta};
      });
      await Promise.all(captures.map(capture=>capture.flow.poll()));await client.resume();
      const inspectTime=async()=>{const time=await client.getSimulationTime();
        if(rate==="switch"&&!switched&&time.simulatedNs>=8000000){await client.setSimulationConfig({realTimeRate:3});switched=true;}return time;};
      let heldAtNs:number|undefined;
      if(!epoch){
        // Deliberately retain the 1024-row native ring before consuming it.
        await wait(async()=>(await inspectTime()).simulatedNs>=20400000);
        await wait(async()=>{const before=await inspectTime();await new Promise(resolve=>setTimeout(resolve,10));
          const after=await inspectTime();if(before.simulatedNs!==after.simulatedNs)return false;
          heldAtNs=after.simulatedNs;return true;});
        assert.ok(heldAtNs!==undefined&&heldAtNs<=20480000,"retention must stop before unread data is overwritten");
      }
      await wait(async()=>{for(const capture of captures)await capture.flow.poll();assert.deepStrictEqual(errors,[]);
        return (await inspectTime()).simulatedNs>=25020000;});
      await client.pause();state.simulationStatus="paused";
      await wait(async()=>{for(const capture of captures)await capture.flow.poll();assert.deepStrictEqual(errors,[]);
        return captures.every(capture=>(capture.buffer.payload?.logic?.timestampsNs.length??capture.buffer.payload?.oscope?.channels[0]?.timestampsNs.length??0)>=1251);});
      const nativeLog=await client.getMcuLogs(id);assert.ok(!/stopped status=-[1-9][0-9]*/.test(nativeLog),nativeLog);
      const source=captures[0]!.buffer.payload!.logic!,analogSource=captures[1]!.buffer.payload!.oscope!;
      const digital={...source,timestampsNs:source.timestampsNs.slice(0,1251),values:source.values.slice(0,1251)};
      const voltage={channels:analogSource.channels.map(series=>({timestampsNs:series.timestampsNs.slice(0,1251),values:series.values.slice(0,1251)}))};
      assert.strictEqual(digital.timestampsNs.length,1251);assert.strictEqual(digital.channels.length,8);assert.strictEqual(voltage.channels.length,4);
      const transitions:Array<{ns:number;value:string}>=[];let previous="0";
      digital.timestampsNs.forEach((ns,index)=>{assert.strictEqual(ns,index*20000);const row=digital.values[index]!;
        assert.ok(row.slice(1).every(value=>value==="0"));if(row[0]!==previous){previous=row[0]!;transitions.push({ns,value:previous});}});
      assert.deepStrictEqual(transitions.map(edge=>edge.value),["1","0","1","0","1","0"],"Arduino clock sketch must produce six edges");
      assert.ok(transitions[0]!.ns>0&&transitions[0]!.ns<(model==="atmega32u4"?8000000:2000000));
      for(let i=1;i<6;++i){const delta=transitions[i]!.ns-transitions[i-1]!.ns,expected=(i%2?2:3)*1000000;
        assert.ok(Math.abs(delta-expected)<=100000,`Arduino delay edge ${i}: ${delta}`);}
      for(let channel=0;channel<4;++channel){const series:{timestampsNs:number[];values:number[]}=voltage.channels[channel]!;
        assert.deepStrictEqual(series.timestampsNs,digital.timestampsNs);
        series.values.forEach((value,index)=>{const expected=channel===0&&digital.values[index]![0]==="1"?5*1000/1040:0;
          assert.ok(Math.abs(value-expected)<1e-5,`AVR analog/digital mismatch ${channel}/${index}: ${value}`);});}
      histories.push({epoch,generation:captures[0]!.meta.generation,rows:1251,digitalSha256:createHash("sha256").update(JSON.stringify(digital)).digest("hex"),
        analogSha256:createHash("sha256").update(JSON.stringify(voltage)).digest("hex"),transitions});
      stopping=true;await client.stopSimulation();state.simulationStatus="stopped";assert.strictEqual((await client.getExecutionIdentity()).sessionExecutionId,"0");
      for(const capture of captures)await capture.flow.drainFrozen();assert.deepStrictEqual(errors,[]);
      assert.deepStrictEqual(captures[0]!.buffer.payload!.logic!.values.slice(0,1251),digital.values,"Stop preserves stored prefix");
      assert.ok(captures[0]!.meta.pages>=3&&captures[0]!.meta.acknowledgements>=3&&captures[0]!.meta.overwritten>0);
      traces.push({epoch,digital,analog:voltage,heldAtNs,captures:captures.map(capture=>({...capture.meta}))});
      for(const capture of captures){capture.flow.dispose();capture.life.active=false;await capture.lease.release();}
    }
    assert.strictEqual(histories[1]!.digitalSha256,histories[0]!.digitalSha256);assert.strictEqual(histories[1]!.analogSha256,histories[0]!.analogSha256);
    assert.ok(histories[1]!.generation>histories[0]!.generation);assert.notStrictEqual(receipts[1]!.sessionExecutionId,receipts[0]!.sessionExecutionId);
    assert.ok(BigInt(receipts[1]!.launchGeneration)>BigInt(receipts[0]!.launchGeneration));assert.deepStrictEqual(warnings,[]);
    await client.stop();await wait(async()=>exitCode!==undefined);assert.strictEqual(exitCode,0);
    fs.writeFileSync(output,JSON.stringify({model,rate,epochs:2,rowsPerHistory:1251,histories,traces,receipts},null,2)+"\n");
    console.log(`AVR CLOCK EDITOR passed=1 model=${model} rate=${rate} epochs=2 rows=1251 edges=6 SDK=original RAM-injection=none shutdown=clean`);
  }finally{for(const capture of activeCaptures){capture.flow.dispose();capture.life.active=false;await capture.lease.release().catch(()=>{});}
    state.coreClient=undefined;await client.stop().catch(()=>{});if(processHost.isRunning)processHost.forceKill();}
})().catch(error=>{console.error(error);process.exitCode=1;});
