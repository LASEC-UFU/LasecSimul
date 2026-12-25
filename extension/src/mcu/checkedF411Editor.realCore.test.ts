// SPDX-License-Identifier: GPL-3.0-or-later
import * as assert from "assert";
import * as fs from "fs";
import * as os from "os";
import * as path from "path";
import { createHash } from "crypto";
import { decodeInstrumentHistory } from "../core/instrumentHistoryDecoder";
import type { InstrumentHistoryPayload } from "../ui/webview/messages";
import { CoreClient } from "../ipc/CoreClient";
import { CoreProcess } from "../ipc/CoreProcess";
import { ProjectSerializer } from "../project/ProjectSerializer";
import { createEmptyProject } from "../project/ProjectTypes";
import type { McuCommandOptions } from "./mcuCommands";
const required=(name:string)=>{const value=process.env[name];if(!value)throw new Error(`Missing ${name}`);return value;};
const host=required("LQEMU_F411_EDITOR_CORE"),provider=required("LQEMU_F411_EDITOR_PROVIDER");
const descriptor=required("LQEMU_F411_EDITOR_DESCRIPTOR"),firmware=required("LQEMU_F411_EDITOR_FIRMWARE");
const bad=required("LQEMU_F411_EDITOR_BAD_DESCRIPTOR"),mismatchDescriptor=required("LQEMU_F411_EDITOR_MISMATCH_DESCRIPTOR");
const badMemory=required("LQEMU_F411_EDITOR_BAD_MEMORY_DESCRIPTOR");
const halFirmware=process.env.LQEMU_F411_EDITOR_HAL_FIRMWARE;
const rate=process.env.LQEMU_F411_EDITOR_RATE??"0";let selected="";
const Module=require("module") as {_load:(name:string,parent:NodeModule|null,main:boolean)=>unknown},load=Module._load;
Module._load=function(name,parent,main):unknown{
  if(name==="vscode")return {env:{language:"pt-BR"},workspace:{getConfiguration:(section:string)=>({get:(key:string,fallback:unknown)=>
    section==="lasecsimul.lqemu"&&key==="stm32f411ProviderPath"?provider:fallback})},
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
  const folder=fs.mkdtempSync(path.join(os.tmpdir(),"f411-editor-")),old=path.join(folder,"old"),moved=path.join(folder,"moved with spaces");
  fs.mkdirSync(old);fs.mkdirSync(moved);const descriptorName="F411-ÃƒÆ’Ã‚Â¡.lqchip",firmwareName="GPIO-ÃƒÆ’Ã‚Â©.elf";
  fs.copyFileSync(descriptor,path.join(old,descriptorName));fs.copyFileSync(firmware,path.join(old,firmwareName));
  const serializer=new ProjectSerializer(),project=createEmptyProject(),oldFile=path.join(old,"circuit.lsproj");
  await serializer.save(oldFile,project);state.currentProjectFilePath=oldFile;state.schematicState=projects.projectToWebviewState(await serializer.load(oldFile),old);
  const pipe=`f411-editor-${process.pid}`,processHost=new CoreProcess({executablePath:host,pipeName:pipe}),client=new CoreClient(pipe,{connectTimeoutMs:15000});
  let exitCode:number|null|undefined;processHost.onExit(code=>{exitCode=code;});
  const warnings:string[]=[];const options:McuCommandOptions={syncSchematicPanel:()=>{},reportCoreWarning:(action,error)=>{warnings.push(`${action}: ${String(error)}`);},
    gatherInternalComponentSnapshots:()=>undefined,readSourceManifest:()=>undefined,writeSourceManifest:async()=>undefined,refreshUnifiedCatalogState:async()=>{}};
  const receipts:Array<{sessionExecutionId:string;launchGeneration:string}>=[];
  const originalLoad=client.loadCheckedMcuFirmwareGroup.bind(client);client.loadCheckedMcuFirmwareGroup=async(...args)=>{
    const result=await originalLoad(...args);receipts.push(result.instances[0]!.runtimeIdentity);return result;
  };
  const wait=async(condition:()=>Promise<boolean>)=>{const end=Date.now()+30000;while(!(await condition())){assert.ok(Date.now()<end,"F411 editor condition timed out");await new Promise(resolve=>setTimeout(resolve,2));}};
  try{
    processHost.start();await client.start();state.coreClient=client;state.simulationStatus="stopped";
    await assert.rejects(client.inspectCheckedMcu({profile:"stm32f411ce",chipDescriptor:bad}),/F411CE/);
    await assert.rejects(client.inspectCheckedMcu({profile:"stm32f411ce",chipDescriptor:badMemory}),/memory map/);
    assert.strictEqual((await client.getExecutionIdentity()).sessionExecutionId,"0");
    selected=path.join(old,descriptorName);
    assert.strictEqual(await insertCheckedMcuCommand({...options,profile:"stm32f411ce",ensureCoreConnected:async()=>true,nextId:()=>"f411"}),true,JSON.stringify(warnings));
    const component=state.schematicState.components[0]!;assert.strictEqual(component.pins.length,36);
    assert.deepStrictEqual(component.checkedSerialPorts,[],"wire-level USART is not a byte-monitor capability");
    assert.strictEqual(receipts.length,0);selected=path.join(old,firmwareName);await commands.chooseMcuFirmwareCommand("f411",options);
    project.components=state.schematicState.components.map(projects.webviewComponentToProjectComponent);
    await serializer.save(oldFile,projects.projectWithRelativeExternalRefs(project,oldFile));const portable=await serializer.load(oldFile);
    assert.strictEqual(portable.components[0]!.checkedMcu!.chipDescriptor,descriptorName);assert.strictEqual(portable.components[0]!.properties.firmwarePath,firmwareName);
    assert.ok(!JSON.stringify(portable).includes(provider));assert.ok(!JSON.stringify(portable).includes("checkedSerialPorts"));
    for(const name of [descriptorName,firmwareName,"circuit.lsproj"])fs.copyFileSync(path.join(old,name),path.join(moved,name));
    state.currentProjectFilePath=path.join(moved,"circuit.lsproj");state.schematicState=projects.projectToWebviewState(await serializer.load(state.currentProjectFilePath),moved);
    await lifecycle.rebuildCoreFromSchematicState();const live=state.schematicState.components[0]!;
    assert.strictEqual(live.checkedMcu!.chipDescriptor,path.join(moved,descriptorName));assert.strictEqual(receipts.length,0);
    if(process.env.LQEMU_F411_EDITOR_STATE_OUT)fs.writeFileSync(process.env.LQEMU_F411_EDITOR_STATE_OUT,JSON.stringify({...state.schematicState,catalog:[]}));
    const id=coreInstanceIdByComponentId.get("f411")!;assert.ok(id);
    const source=(await client.addComponent("sources.fixed_volt",{voltage:0,out:true})).instanceId;
    const resistor=(await client.addComponent("passive.resistor",{resistance:1000})).instanceId;
    const ground=(await client.addComponent("other.ground",{})).instanceId;
    await client.connectWire(id,"PA0",source,"out");await client.connectWire(id,"PC13",resistor,"p1");await client.connectWire(resistor,"p2",ground,"pin");
    const output=async()=>(await client.getNodeVoltages([{key:"out",instanceId:id,pinId:"PC13"}])).out!;
    const histories:Array<{epoch:number;generation:number;rows:number;sha256:string;analogSha256:string;analogRows:number;transitions:Array<{ns:number;value:string}>}>=[];
    const logic=halFirmware?(await client.addComponent("meters.logic_analyzer",{},Array.from({length:8},(_,i)=>({id:`d${i}`,x:0,y:0})))).instanceId:undefined;
    if(logic){
      await client.setProperty(logic,"sampleIntervalNs",20000);await client.connectWire(id,"PC13",logic,"d0");
      for(let i=1;i<8;++i)await client.connectWire(logic,`d${i}`,ground,"pin");
    }
    const scope=halFirmware?(await client.addComponent("meters.oscope",{},["ch1","ch2","ch3","ch4","G"].map(id=>({id,x:0,y:0})))).instanceId:undefined;
    if(scope){
      await client.setProperty(scope,"sampleIntervalNs",20000);await client.connectWire(id,"PC13",scope,"ch1");
      for(const pin of ["ch2","ch3","ch4","G"])await client.connectWire(scope,pin,ground,"pin");
    }
    const epochs=halFirmware?4:2;
    for(let epoch=0;epoch<epochs;++epoch){
      const hal=!!halFirmware&&epoch%2===0;
      fs.copyFileSync(hal?halFirmware!:firmware,path.join(moved,firmwareName));
      await client.setProperty(source,"voltage",0);await client.setSimulationConfig({realTimeRate:rate==="switch"?1:Number(rate)});
      await client.run({startPaused:true});state.simulationStatus="running";const execution=(await client.getExecutionIdentity()).sessionExecutionId;
      assert.notStrictEqual(execution,"0");assert.strictEqual((await client.getSimulationTime()).simulatedNs,0);
      if(!epoch)await assert.rejects(client.loadCheckedMcuFirmwareGroup([{instanceId:id,cpuLibrary:provider,chipDescriptor:mismatchDescriptor,
        firmwarePath:path.join(moved,firmwareName),firmwareFormat:"elf"}]),/descriptor does not match/);
      assert.deepStrictEqual(await commands.ensureAllMcuFirmwareUpToDate(options),{ok:true});assert.strictEqual(receipts.length,epoch+1);
      assert.strictEqual(receipts[epoch]!.sessionExecutionId,execution);assert.strictEqual((await client.getSimulationTime()).simulatedNs,0);
      assert.deepStrictEqual(await commands.ensureAllMcuFirmwareUpToDate(options),{ok:true});assert.strictEqual(receipts.length,epoch+1);
      if(hal){
        // Retain the first history window until inspected; Livre cannot overwrite it.
        const captureKey=`f411-hal-${epoch}`,scopeKey=captureKey+"-scope";
        await client.subscribeInstrumentHistory(logic!,captureKey);await client.subscribeInstrumentHistory(scope!,scopeKey);
        await client.resume();
        if(rate==="switch"){
          await wait(async()=>(await client.getSimulationTime()).simulatedNs>=4000000);
          await client.setSimulationConfig({realTimeRate:3});
        }
        await wait(async()=>(await client.getSimulationTime()).simulatedNs>=12020000);
        await client.pause();state.simulationStatus="paused";
        const chunk=await client.getInstrumentHistory(logic!,{maxRows:601});
        assert.strictEqual(chunk.lost,0);assert.strictEqual(chunk.overwritten,0);
        assert.strictEqual(chunk.fromSeq,chunk.totalRecorded-chunk.bufferedSamples);
        const decoded=decodeInstrumentHistory("meters.logic_analyzer",chunk.state) as InstrumentHistoryPayload["logic"];
        assert.ok(decoded);assert.strictEqual(decoded.channels.length,8);assert.strictEqual(decoded.timestampsNs[0],0);
        assert.strictEqual(decoded.timestampsNs.length,601);
        const transitions:Array<{ns:number;value:string}>=[];let previous="0";
        decoded.timestampsNs.forEach((ns,index)=>{
          assert.strictEqual(ns,index*20000);
          const row=decoded.values[index]!;assert.ok(row.slice(1).every(value=>value==="0"));
          if(row[0]!==previous){previous=row[0]!;transitions.push({ns,value:previous});}
        });
        assert.deepStrictEqual(transitions.map(edge=>edge.value),["1","0","1","0"]);
        assert.ok(transitions[0]!.ns>0&&transitions[0]!.ns<2000000);
        for(let i=1;i<4;++i){const delta=transitions[i]!.ns-transitions[i-1]!.ns;
          assert.ok(delta>=(i===3?1000000:2000000)&&delta<=(i===3?3000000:4000000),`HAL delay ${i}: ${delta}`);}
        const analog=await client.getInstrumentHistory(scope!,{maxRows:601});
        assert.strictEqual(analog.lost,0);assert.strictEqual(analog.overwritten,0);
        const voltageHistory=decodeInstrumentHistory("meters.oscope",analog.state) as InstrumentHistoryPayload["oscope"];
        assert.ok(voltageHistory);assert.strictEqual(voltageHistory.channels.length,4);
        for(let channel=0;channel<4;++channel){const series:{timestampsNs:number[];values:number[]}=voltageHistory.channels[channel]!;
          assert.deepStrictEqual(series.timestampsNs,decoded.timestampsNs);
          series.values.forEach((value,index)=>{const expected=channel===0&&decoded.values[index]![0]==="1"?3.3*1000/1040:0;
            assert.ok(Math.abs(value-expected)<1e-5,`analog/digital mismatch ${channel}/${index}: ${value}`);});}
        histories.push({epoch,generation:chunk.generation,rows:decoded.timestampsNs.length,
          sha256:createHash("sha256").update(chunk.state).digest("hex"),analogSha256:createHash("sha256").update(analog.state).digest("hex"),
          analogRows:voltageHistory.channels[0]!.timestampsNs.length,transitions});
        await client.stopSimulation();state.simulationStatus="stopped";
        const sealed=await client.getInstrumentHistory(logic!,{maxRows:601});
        assert.strictEqual(sealed.generation,chunk.generation);assert.strictEqual(sealed.sealedToSeq,chunk.availableToSeq);
        assert.deepStrictEqual(sealed.state,chunk.state,"Stop must seal the acquired bytes without a new sample");
        assert.strictEqual((await client.getExecutionIdentity()).sessionExecutionId,"0");
        const analogSealed=await client.getInstrumentHistory(scope!,{maxRows:601});
        assert.strictEqual(analogSealed.generation,analog.generation);assert.deepStrictEqual(analogSealed.state,analog.state);
        await client.unsubscribeInstrumentHistory(captureKey);await client.unsubscribeInstrumentHistory(scopeKey);
        continue;
      }
      await client.resume();await wait(async()=>(await client.getSimulationTime()).simulatedNs>=10000);
      if(rate==="switch")await client.setSimulationConfig({realTimeRate:3});
      for(const voltage of [3.3,0,3.3,0]){await client.setProperty(source,"voltage",voltage);await wait(async()=>voltage?await output()>3:await output()<0.1);}
      await client.pause();const paused=(await client.getSimulationTime()).simulatedNs;
      const file=path.join(moved,firmwareName),bytes=fs.readFileSync(file),changed=Buffer.from(bytes);changed[0]=changed[0]!^1;fs.writeFileSync(file,changed);
      assert.strictEqual((await commands.ensureAllMcuFirmwareUpToDate(options)).ok,false);assert.strictEqual(receipts.length,epoch+1);
      assert.strictEqual((await client.getSimulationTime()).simulatedNs,paused);fs.writeFileSync(file,bytes);
      await client.stopSimulation();state.simulationStatus="stopped";assert.strictEqual((await client.getExecutionIdentity()).sessionExecutionId,"0");
    }
    assert.strictEqual(receipts.length,epochs);
    for(let i=1;i<receipts.length;++i){assert.notStrictEqual(receipts[i-1]!.sessionExecutionId,receipts[i]!.sessionExecutionId);
      assert.ok(BigInt(receipts[i]!.launchGeneration)>BigInt(receipts[i-1]!.launchGeneration));}
    if(halFirmware){assert.strictEqual(histories.length,2);assert.ok(histories[1]!.generation>histories[0]!.generation);
      assert.strictEqual(histories[1]!.sha256,histories[0]!.sha256,"HAL history changed after GPIO firmware and Stop/Start");
      assert.strictEqual(histories[1]!.analogSha256,histories[0]!.analogSha256,"HAL analog history changed after GPIO firmware and Stop/Start");}
    if(process.env.LQEMU_F411_EDITOR_HISTORY_OUT)fs.writeFileSync(process.env.LQEMU_F411_EDITOR_HISTORY_OUT,JSON.stringify({rate,epochs,histories},null,2)+"\n");
    await client.stop();await wait(async()=>exitCode!==undefined);assert.strictEqual(exitCode,0);
    console.log(`F411 EDITOR passed=1 epochs=${epochs} HAL=${histories.length} rate=${rate} pins=36 moved=1 restart=fresh descriptors=bound firmwareChanges=refused GPIO=8 shutdown=clean`);
  }finally{state.coreClient=undefined;await client.stop().catch(()=>{});if(processHost.isRunning)processHost.forceKill();}
})().catch(error=>{console.error(error);process.exitCode=1;});
