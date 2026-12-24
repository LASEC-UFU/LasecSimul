// SPDX-License-Identifier: GPL-3.0-or-later
import { strict as assert } from "assert";
import { spawn } from "child_process";
import { existsSync } from "fs";
import { createHash } from "crypto";
import { CoreClient } from "../ipc/CoreClient";
import { decodeAudioHistory } from "../core/audioHistoryDecoder";
import { ElectricalHistoryFlow } from "./ElectricalHistoryFlow";
import { ElectricalHistorySubscription } from "./ElectricalHistorySubscription";
import { AudioCaptureBuffer } from "../ui/webview/electrical/AudioCaptureBuffer";
import type { ElectricalHistoryBatch } from "../ui/webview/electrical/historyProtocol";

const delay=(ms:number):Promise<void>=>new Promise(resolve=>setTimeout(resolve,ms));
void(async()=>{
  const executable=process.env.LASECSIMUL_TEST_AUDIO_SERVER;assert.ok(executable && existsSync(executable));
  const pipe='audio-extension-'+process.pid,server=spawn(executable,['--pipe',pipe],{windowsHide:true,stdio:['ignore','pipe','pipe']});
  let output='';server.stdout.on('data',(b:Buffer)=>{output+=b.toString();});server.stderr.on('data',(b:Buffer)=>{output+=b.toString();});
  const exited=new Promise<number|null>((resolve,reject)=>{server.once('exit',resolve);server.once('error',reject);});
  const client=new CoreClient(pipe,{connectTimeoutMs:10000,requestTimeoutMs:5000});let flow:ElectricalHistoryFlow|undefined;
  try{
    await client.start();const pins=(ids:string[])=>ids.map(id=>({id,x:0,y:0}));
    const source=await client.addComponent('sources.dc_voltage',{voltage:2},pins(['p1','p2'])),r=await client.addComponent('passive.resistor',{resistance:8}),g=await client.addComponent('other.ground',{});
    const audio=await client.addComponent('outputs.audio_out',{frequency:48000,impedance:8});
    await client.connectWire(source.instanceId,'p1',r.instanceId,'p1');await client.connectWire(r.instanceId,'p2',audio.instanceId,'in');
    await client.connectWire(source.instanceId,'p2',g.instanceId,'pin');await client.connectWire(audio.instanceId,'gnd',g.instanceId,'pin');
    let golden='';
    for(const factor of [1,1.5,2,2.5,3,0,'switch'] as const){
      await client.setSimulationConfig({realTimeRate:factor==='switch'?1:factor});await client.run({startPaused:true});
      const key='audio-'+factor,subscription=new ElectricalHistorySubscription(client,audio.instanceId,key,message=>{throw new Error(message);});
      // Register before resume. This first read may be pending; it does not ACK.
      await subscription.read({maxRows:1});await client.resume();
      let held;const until=Date.now()+10000;
      for(;;){held=await subscription.read({maxRows:1});if(held && held.bufferedSamples>=8191)break;assert.ok(Date.now()<until,'audio stalled before retention fence: '+JSON.stringify(held && {closed:held.closed,bufferedSamples:held.bufferedSamples,latestNs:held.latestNs}));await delay(2);}
      const before=held.latestNs;await delay(20);assert.equal((await subscription.read({maxRows:1}))!.latestNs,before,'no receipt means no progress beyond ring');
      if(factor==='switch'){await client.setSimulationConfig({realTimeRate:3});await delay(10);assert.equal((await subscription.read({maxRows:1}))!.latestNs,before);await client.setSimulationConfig({realTimeRate:0});}
      await client.pause();
      const buffer=new AudioCaptureBuffer();buffer.bind(key);const posted:ElectricalHistoryBatch[]=[];let acks=0;
      flow=new ElectricalHistoryFlow(key,{
        read:request=>subscription.read(request),decode:chunk=>({componentId:audio.instanceId,audio:decodeAudioHistory(chunk)}),
        acknowledge:async(generation,toSeq)=>{++acks;await subscription.acknowledge(generation,toSeq);},release:()=>subscription.release(),
        post:async batch=>{posted.push(batch);return true;},error:message=>{if(!message.startsWith('Captura encerrada'))throw new Error(message);},current:()=>true,
      },5000,4096);
      await flow.poll();await delay(2);assert.ok(posted.length);assert.equal(acks,0,'post is not ACK');
      await client.stopSimulation();await flow.freeze();
      const seen=new Set<number>();const deadline=Date.now()+5000;
      while(buffer.rows<8191){
        assert.ok(Date.now()<deadline,'final sealed audio did not drain');await flow.poll();
        for(const batch of posted){if(seen.has(batch.batchId))continue;seen.add(batch.batchId);const receipt=buffer.ingest(batch);
          assert.deepEqual(buffer.ingest(batch),receipt);assert.equal(flow.processed({...receipt,toSeq:receipt.toSeq+1}),false);assert.equal(flow.processed(receipt),true);assert.equal(flow.processed(receipt),false);}
        await delay(1);
      }
      assert.equal(buffer.rows,8191);let index=0;
      for(const row of buffer.rawRows()){assert.equal(row.timestampNs,(BigInt(index++)*1000000000n+47999n)/48000n);assert.ok(Math.abs(row.volts-1)<1e-6);}
      const digest=createHash('sha256').update(buffer.wav(2).bytes).digest('hex');golden ||= digest;assert.equal(digest,golden,'all factors produce identical WAV bytes');
      flow.dispose();flow=undefined;console.log(`AUDIO_EXTENSION factor=${factor} rows=${buffer.rows} exactTime=1 held=1 receipts=1 Stop=1 wav=${digest}`);
    }
  }catch(error){console.error(output);throw error;}
  finally{flow?.dispose();await client.stop();const code=await Promise.race([exited,delay(3000).then(()=>'timeout')]);if(code==='timeout'){server.kill();await exited;throw new Error('server shutdown timeout');}assert.equal(code,0);}
  console.log('Audio extension/Core: PASS');
})().catch(error=>{console.error(error);process.exitCode=1;});
