import {strict as assert} from "assert";
import {ElectricalHistorySubscription} from "./ElectricalHistorySubscription";
import type {CoreClient} from "../ipc/CoreClient";
const settle=async():Promise<void>=>{for(let i=0;i<4;++i)await new Promise<void>(resolve=>setImmediate(resolve));};
void(async()=>{
  const keys:string[]=[],cancelled:string[]=[],acks:number[]=[];let failRegistration=true,failRelease=true;
  const errors:string[]=[];
  const client={connected:true,
    subscribeInstrumentHistory:async(_id:string,key:string)=>{keys.push(key);if(failRegistration){failRegistration=false;throw new Error("committed but response lost");}return 17;},
    readInstrumentHistory:async(id:number)=>({subscriptionId:id,ready:false as const,closed:false}),
    acknowledgeInstrumentHistory:async(id:number)=>{acks.push(id);return true;},
    unsubscribeInstrumentHistory:async(key:string)=>{cancelled.push(key);if(failRelease){failRelease=false;throw new Error("retry cancellation");}},
  };
  const lease=new ElectricalHistorySubscription(client as unknown as CoreClient,"3","capture-key",message=>errors.push(message),5);
  await assert.rejects(lease.read({}),/response lost/);
  assert.equal(await lease.read({}),undefined);assert.deepEqual(keys,["capture-key","capture-key"]);
  await lease.acknowledge(1,0);assert.deepEqual(acks,[17]);
  await lease.release();await new Promise(resolve=>setTimeout(resolve,20));await settle();
  assert.deepEqual(cancelled,["capture-key","capture-key"]);assert.equal(errors.length,1);
  await lease.acknowledge(1,1);await lease.read({});assert.deepEqual(acks,[17]);assert.equal(keys.length,2);
  let finish!:(id:number)=>void;
  const pending={...client,subscribeInstrumentHistory:()=>new Promise<number>(resolve=>{finish=resolve;})};
  const late=new ElectricalHistorySubscription(pending as unknown as CoreClient,"3","late",message=>errors.push(message));
  const reading=late.read({});const releasing=late.release();finish(18);await reading;await releasing;
  assert.equal(cancelled.at(-1),"late","late registration is cancelled on its captured original client");
  client.connected=false;await lease.release();
  console.log("Electrical native subscription: PASS (stable retry key, pending readiness, ACK, cancellation retry and late disposal)");
})().catch((error:unknown)=>{console.error(error);process.exitCode=1;});
