// SPDX-License-Identifier: GPL-3.0-or-later
import {strict as assert} from 'assert';
import {spawn} from 'child_process';
import * as fs from 'fs/promises';
import * as path from 'path';
import * as os from 'os';
import {createHash} from 'crypto';
import {CoreClient} from '../ipc/CoreClient';
import {decodeAudioHistory} from '../core/audioHistoryDecoder';
import {ElectricalHistoryFlow} from './ElectricalHistoryFlow';
import {ElectricalHistorySubscription} from './ElectricalHistorySubscription';
import {electricalHistoryReceipt} from '../ui/webview/electrical/historyProtocol';
import {AudioJournal,scanAudioJournal,exportAudioJournal} from '../audio/AudioJournal';

const delay=(ms:number):Promise<void>=>new Promise(resolve=>setTimeout(resolve,ms));
void(async()=>{
  const executable=process.env.LASECSIMUL_TEST_AUDIO_SERVER;assert.ok(executable);
  const out=process.env.LASECSIMUL_AUDIO_DISK_TEST_OUTPUT??await fs.mkdtemp(path.join(os.tmpdir(),'lqemu-disk-core-'));await fs.mkdir(out,{recursive:true});
  const pipe='audio-disk-'+process.pid,server=spawn(executable,['--pipe',pipe],{windowsHide:true,stdio:['ignore','pipe','pipe']});
  let log='';server.stdout.on('data',(b:Buffer)=>{log+=b.toString();});server.stderr.on('data',(b:Buffer)=>{log+=b.toString();});
  const exited=new Promise<number|null>((resolve,reject)=>{server.once('exit',resolve);server.once('error',reject);});
  const client=new CoreClient(pipe,{connectTimeoutMs:10000,requestTimeoutMs:5000});let active:ElectricalHistoryFlow|undefined,journal:AudioJournal|undefined,releaseGate:(()=>void)|undefined;
  const cases:Array<Record<string,unknown>>=[];let golden='';
  try{
    await client.start();const pins=(ids:string[])=>ids.map(id=>({id,x:0,y:0}));
    const source=await client.addComponent('sources.dc_voltage',{voltage:2},pins(['p1','p2'])),r=await client.addComponent('passive.resistor',{resistance:8}),g=await client.addComponent('other.ground',{}),audio=await client.addComponent('outputs.audio_out',{frequency:48000,impedance:8});
    await client.connectWire(source.instanceId,'p1',r.instanceId,'p1');await client.connectWire(r.instanceId,'p2',audio.instanceId,'in');await client.connectWire(source.instanceId,'p2',g.instanceId,'pin');await client.connectWire(audio.instanceId,'gnd',g.instanceId,'pin');
    for(const factor of [1,1.5,2,2.5,3,0,'switch'] as const){
      await client.setSimulationConfig({realTimeRate:factor==='switch'?1:factor});await client.run({startPaused:true});
      const key='disk-'+factor,subscription=new ElectricalHistorySubscription(client,audio.instanceId,key,message=>{throw new Error(message);});
      await subscription.read({maxRows:1});let syncs=0,blocked=false,acks=0,firstSeq:number|undefined;
      const gate=new Promise<void>(resolve=>{releaseGate=resolve;});
      const file=path.join(out,key+'.lqaudio');journal=await AudioJournal.create(file,async name=>{
        const handle=await fs.open(name,'wx');return{write:(b,o,l,p)=>handle.write(b,o,l,p),truncate:n=>handle.truncate(n),close:()=>handle.close(),sync:async()=>{if(++syncs===2){blocked=true;await gate;}await handle.sync();}};
      });
      const recording=journal;
      const flow:ElectricalHistoryFlow=new ElectricalHistoryFlow(key,{
        read:request=>subscription.read(request),decode:chunk=>({componentId:audio.instanceId,audio:decodeAudioHistory(chunk)}),
        acknowledge:async(generation,toSeq)=>{++acks;await subscription.acknowledge(generation,toSeq);},release:()=>subscription.release(),
        post:async batch=>{firstSeq??=batch.fromSeq;await recording.append(batch);flow.processed(electricalHistoryReceipt(batch));return true;},
        error:message=>{if(!message.startsWith('Captura encerrada'))throw new Error(message);},current:()=>true,
      },5000,4096);active=flow;await client.resume();const until=Date.now()+15000;
      let held;
      for(;;){await flow.poll();held=await subscription.read({maxRows:1});if(blocked && held && held.bufferedSamples>=8191)break;assert.ok(Date.now()<until);await delay(2);}
      assert.equal(acks,0);assert.equal(recording.status.rows,0,'sync is still blocked');
      const at=held.latestNs;await delay(20);assert.equal((await subscription.read({maxRows:1}))!.latestNs,at,'unsynchronized storage must hold Core time');
      if(factor==='switch'){await client.setSimulationConfig({realTimeRate:3});await delay(10);assert.equal((await subscription.read({maxRows:1}))!.latestNs,at);await client.setSimulationConfig({realTimeRate:0});}
      releaseGate!();releaseGate=undefined;
      while(recording.status.rows<16384){await flow.poll();assert.ok(Date.now()<until);await delay(2);}
      await client.pause();await client.stopSimulation();const final=await subscription.read({maxRows:1});assert.ok(final && final.closed && firstSeq!==undefined);
      const target=final.availableToSeq-firstSeq;await flow.freeze();
      await flow.drainFrozen();assert.equal(recording.status.rows,target);
      flow.dispose();active=undefined;await recording.close();journal=undefined;
      const scan=await scanAudioJournal(file);assert.equal(scan.rows,target);assert.equal(scan.ignoredTailBytes,0);assert.ok(scan.rows>8192);
      const csv=path.join(out,key+'.csv');await exportAudioJournal(file,csv,0,'csv');const rows=(await fs.readFile(csv,'utf8')).trim().split('\n').slice(1);assert.equal(rows.length,target);
      for(let i=0;i<rows.length;++i){const [ns,value]=rows[i]!.split(',');assert.equal(BigInt(ns!),(BigInt(i)*1000000000n+47999n)/48000n);assert.ok(Math.abs(Number(value)-1)<1e-6);}
      const prefix=createHash('sha256').update(rows.slice(0,8191).join('\n')).digest('hex');golden ||= prefix;assert.equal(prefix,golden);
      cases.push({factor,rows:scan.rows,heldUntilSync:true,exactTimes:true,prefix});console.log('AUDIO_DISK_CORE '+JSON.stringify(cases.at(-1)));
    }
    await fs.writeFile(path.join(out,'report.json'),JSON.stringify({passed:true,cases,realCoreFactors:7},null,2)+'\n');
  }catch(error){console.error(log);throw error;}
  finally{releaseGate?.();active?.dispose();await journal?.close();await client.stop();const code=await Promise.race([exited,delay(3000).then(()=>'timeout')]);if(code==='timeout'){server.kill();await exited;throw new Error('Core shutdown timeout');}assert.equal(code,0);}
  console.log('Audio disk/Core: PASS');
})().catch(error=>{console.error(error);process.exitCode=1;});
