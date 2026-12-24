// SPDX-License-Identifier: GPL-3.0-or-later
import * as assert from "assert";
import { IpcError } from "../ipc/protocol";
import type { CoreClient } from "../ipc/CoreClient";
const Module = require("module") as { _load: (name: string, parent: NodeModule | null, main: boolean) => unknown };
const load = Module._load, errors: string[] = [];
Module._load = function(name,parent,main): unknown {
  if(name==="vscode")return { env:{language:"pt-BR"}, workspace:{getConfiguration:()=>({get:(_key:string,fallback:unknown)=>fallback})},
    window:{showErrorMessage:(message:string)=>errors.push(message),showWarningMessage:(message:string)=>errors.push(message)} };
  return load.call(this,name,parent,main);
};
const {state,coreInstanceIdByComponentId,mcuSerialMonitorByKey}=require("../state") as typeof import("../state");
const commands=require("./mcuCommands") as typeof import("./mcuCommands");Module._load=load;
const realInterval=globalThis.setInterval,realClear=globalThis.clearInterval;
const callbacks:Array<()=>void>=[];
globalThis.setInterval=((callback:()=>void)=>{callbacks.push(callback);return callbacks.length;}) as unknown as typeof setInterval;
globalThis.clearInterval=(()=>{}) as typeof clearInterval;
const flush=async()=>{for(let i=0;i<12;++i)await new Promise<void>(resolve=>setImmediate(resolve));};
(async()=>{
  const messages:Array<{type:string;direction?:string;dataHex?:string;canWrite?:boolean;error?:string}>=[];
  state.schematicPanel={postMessage:(message:typeof messages[number])=>{messages.push(message);}} as unknown as typeof state.schematicPanel;
  const model={id:"sam",typeId:"mcu.checked",label:"sam",x:0,y:0,rotation:0 as const,properties:{},pins:[],
    checkedMcu:{profile:"sam3x-pio-clock" as const,chipDescriptor:"chip.lqchip",pins:[]},
    checkedSerialPorts:[{label:"UART0",usartIndex:0,canInjectRx:true}]};
  state.schematicState={...state.schematicState,components:[model]};coreInstanceIdByComponentId.set("sam","0");state.simulationStatus="running";
  let txCalls=0,rxCalls=0,writes=0;
  state.coreClient={getProperty:async(_id:string,name:string)=>{
    if(name==="uart0_tx_monitor_hex")return ++txCalls===1?"0055":"";
    if(name==="uart0_rx_monitor_hex"){if(++rxCalls===1)throw new IpcError("occupied","busy");return rxCalls===2?"a6":"";}
    return 0;
  },setProperty:async()=>{++writes;return {requiresRestart:false};}} as unknown as CoreClient;
  try {
    commands.openMcuSerialMonitorCommand("sam",0);await flush();
    assert.deepStrictEqual(messages.filter(m=>m.type==="mcuSerialMonitorData").map(m=>[m.direction,m.dataHex]),[["tx","0055"]],"TX already drained must survive RX busy");
    callbacks.at(-1)!();await flush();
    assert.deepStrictEqual(messages.filter(m=>m.type==="mcuSerialMonitorData").map(m=>[m.direction,m.dataHex]),[["tx","0055"],["rx","a6"]]);
    commands.writeMcuSerialMonitorCommand("sam:0","33");await flush();assert.strictEqual(writes,1);
    commands.closeMcuSerialMonitor("sam");messages.length=0;
    // A second timer firing cannot overlap a destructive read, and a result
    // from an old registration cannot leak into a reopened monitor.
    let finish:((value:string)=>void)|undefined,calls=0;
    state.coreClient!.getProperty=async()=>{++calls;return new Promise<string>(resolve=>{finish=resolve;});};
    commands.openMcuSerialMonitorCommand("sam",0);callbacks.at(-1)!();callbacks.at(-1)!();await flush();assert.strictEqual(calls,1);
    commands.closeMcuSerialMonitor("sam");state.coreClient!.getProperty=async()=>"";
    coreInstanceIdByComponentId.set("sam","1");model.checkedSerialPorts[0]!.canInjectRx=false;
    commands.openMcuSerialMonitorCommand("sam",0);finish!("ff");await flush();
    assert.ok(!messages.some(m=>m.type==="mcuSerialMonitorData" && m.dataHex==="ff"));
    commands.writeMcuSerialMonitorCommand("sam:0","55");await flush();assert.strictEqual(writes,1);
    assert.ok(errors.some(message=>message.includes("envio pelo monitor")));
    assert.ok(messages.some(m=>m.type==="mcuSerialMonitorStatus" && m.canWrite===false));
    assert.strictEqual(mcuSerialMonitorByKey.get("sam:0")!.targetCoreId,"1");
  } finally {
    commands.closeMcuSerialMonitor("sam");globalThis.setInterval=realInterval;globalThis.clearInterval=realClear;
    state.coreClient=undefined;state.schematicPanel=undefined;coreInstanceIdByComponentId.clear();
  }
  console.log("MCU MONITOR destructive-drain=preserved busy=per-side polls=serialized stale-registration=ignored checked-send=refused legacy-send=kept");
})().catch(error=>{console.error(error);process.exitCode=1;});
