// SPDX-License-Identifier: GPL-3.0-or-later
import {strict as assert} from 'assert';
import * as fs from 'fs/promises';
import * as path from 'path';
import * as os from 'os';
import {spawn} from 'child_process';
import {createHash} from 'crypto';
import {AudioJournal,scanAudioJournal,exportAudioJournal,type AudioJournalFile} from './AudioJournal';
import {AudioCaptureBuffer} from '../ui/webview/electrical/AudioCaptureBuffer';
import type {ElectricalHistoryBatch} from '../ui/webview/electrical/historyProtocol';

const origin=9007199254740993n;
function batch(id:number,from:number,count:number,rate=48000,captureId='disk'):ElectricalHistoryBatch {
  return {type:'historyBatch',captureId,batchId:id,generation:3,fromSeq:from,toSeq:from+count,reset:id===1,payload:{componentId:'audio',audio:{sampleRateHz:rate,
    timestampsNs:Array.from({length:count},(_,i)=>(origin+(BigInt(from+i)*1000000000n+BigInt(rate)-1n)/BigInt(rate)).toString()),values:Array.from({length:count},(_,i)=>((from+i)%5)-2)}}};
}
void(async()=>{
  const out=process.env.LASECSIMUL_AUDIO_JOURNAL_TEST_OUTPUT??await fs.mkdtemp(path.join(os.tmpdir(),'lqemu-journal-test-'));await fs.mkdir(out,{recursive:true});
  const file=path.join(out,'capture.lqaudio'),writer=await AudioJournal.create(file),memory=new AudioCaptureBuffer();memory.bind('disk');
  for(let from=0;from<5000;from+=1000){const page=batch(from/1000+1,from,1000);memory.ingest(page);await writer.append(page);await writer.append(page);}
  const modified=batch(5,4000,1000);modified.payload.audio!.values[0]=.125;await assert.rejects(writer.append(modified),/repetido/);
  assert.equal(writer.status.rows,5000);await writer.close();await writer.close();await assert.rejects(writer.append(batch(6,5000,1)),/encerrada/);
  const before=await fs.readFile(file),scan=await scanAudioJournal(file);assert.equal(scan.rows,5000);assert.equal(scan.pages,5);assert.equal(scan.epochs[0]!.firstNs,origin.toString());
  await assert.rejects(AudioJournal.create(file));assert.deepEqual(await fs.readFile(file),before);
  const csv=path.join(out,'raw.csv'),wav=path.join(out,'audio.wav');await exportAudioJournal(file,csv,0,'csv');await exportAudioJournal(file,wav,0,'wav',1);
  const lines=(await fs.readFile(csv,'utf8')).trim().split('\n');assert.equal(lines.length,5001);
  const raw=[...memory.rawRows()];for(let i=0;i<raw.length;++i)assert.equal(lines[i+1],raw[i]!.timestampNs+','+raw[i]!.volts);
  assert.deepEqual(await fs.readFile(wav),Buffer.from(memory.wav(1).bytes));assert.deepEqual(await fs.readFile(file),before);
  await assert.rejects(exportAudioJournal(file,wav,0,'wav'));assert.deepEqual(await fs.readFile(wav),Buffer.from(memory.wav(1).bytes));
  // Every possible torn byte position in the final short record preserves the same verified prefix.
  const short=path.join(out,'short.lqaudio'),w=await AudioJournal.create(short);await w.append(batch(1,0,2));const prefix=w.status.bytes;await w.append(batch(2,2,3));await w.close();
  const complete=await fs.readFile(short),cutFile=path.join(out,'torn.lqaudio');let cuts=0;
  for(let at=prefix;at<complete.length;++at){await fs.writeFile(cutFile,complete.subarray(0,at));const got=await scanAudioJournal(cutFile);assert.equal(got.rows,2);assert.equal(got.validBytes,prefix);assert.equal(got.ignoredTailBytes,at-prefix);++cuts;}
  await exportAudioJournal(cutFile,path.join(out,'recovered.csv'),0,'csv');assert.deepEqual(await fs.readFile(cutFile),complete.subarray(0,complete.length-1));
  const corrupt=Buffer.from(complete);corrupt[corrupt.length-1]=corrupt[corrupt.length-1]!^1;await fs.writeFile(path.join(out,'corrupt.lqaudio'),corrupt);await assert.rejects(scanAudioJournal(path.join(out,'corrupt.lqaudio')),/Integridade/);
  // Short writes and a failed sync: no progress/ACK can escape; the identical page can be retried.
  let syncs=0;
  const faulty=await AudioJournal.create(path.join(out,'retry.lqaudio'),async name=>{
    const handle=await fs.open(name,'wx');return {write:(b,o,l,p)=>handle.write(b,o,Math.min(l,7),p),truncate:n=>handle.truncate(n),close:()=>handle.close(),sync:async()=>{if(++syncs===2)throw new Error('ENOSPC injected before sync');await handle.sync();}} satisfies AudioJournalFile;
  });
  const first=batch(1,0,4);await assert.rejects(faulty.append(first),/ENOSPC/);assert.equal(faulty.status.rows,0);
  await assert.rejects(faulty.append(batch(2,4,1)),/escrita falhou/);await faulty.append(first);assert.equal(faulty.status.rows,4);await faulty.append(batch(2,4,1));await faulty.close();assert.equal((await scanAudioJournal(faulty.path)).rows,5);
  let flushes=0,signal!:()=>void,release!:()=>void;
  const entered=new Promise<void>(resolve=>{signal=resolve;}),gate=new Promise<void>(resolve=>{release=resolve;});
  const waiting=await AudioJournal.create(path.join(out,'closing.lqaudio'),async name=>{const h=await fs.open(name,'wx');return{write:(b,o,l,p)=>h.write(b,o,l,p),truncate:n=>h.truncate(n),close:()=>h.close(),sync:async()=>{if(++flushes===2){signal();await gate;}await h.sync();}};});
  const inflight=waiting.append(first);await entered;await assert.rejects(waiting.append(batch(2,4,1)),/Aguarde/);
  let closed=false;const closing=waiting.close().then(()=>{closed=true;});await new Promise(resolve=>setImmediate(resolve));assert.equal(closed,false);release();await inflight;await closing;assert.equal((await scanAudioJournal(waiting.path)).rows,4);
  // V2 carries complete 4096-row transport pages; V1 remains read-only compatible
  // and retains its original 1024-row frame limit.
  const large=await AudioJournal.create(path.join(out,'large.lqaudio'));const largeBatch=batch(1,0,4096);largeBatch.payload.audio!.values[0]=-0;
  await large.append(largeBatch);const largePrefix=large.status.bytes;await large.append(batch(2,4096,1));await large.close();assert.equal((await scanAudioJournal(large.path)).rows,4097);
  const largeBytes=await fs.readFile(large.path);assert.equal(largeBytes.toString('ascii',0,8),'LSAUD002');assert.equal(largeBytes.readUInt32LE(8),2);
  const golden=JSON.parse(await fs.readFile(path.resolve(__dirname,'../../../test/fixtures/audio-journal-v1.json'),'utf8')) as {sha256:string;base64:string};
  const legacy=Buffer.from(golden.base64,'base64');assert.equal(createHash('sha256').update(legacy).digest('hex'),golden.sha256);const legacyPath=path.join(out,'legacy-v1.lqaudio');await fs.writeFile(legacyPath,legacy);
  assert.equal((await scanAudioJournal(legacyPath)).rows,5);await exportAudioJournal(legacyPath,path.join(out,'legacy.csv'),0,'csv');assert.deepEqual(await fs.readFile(legacyPath),legacy);
  const legacyMemory=new AudioCaptureBuffer();legacyMemory.bind('disk');legacyMemory.ingest(batch(1,0,2));legacyMemory.ingest(batch(2,2,3));await exportAudioJournal(legacyPath,path.join(out,'legacy.wav'),0,'wav');assert.deepEqual(await fs.readFile(path.join(out,'legacy.wav')),Buffer.from(legacyMemory.wav(1).bytes));
  const invalidLegacy=Buffer.from(largeBytes);invalidLegacy.write('LSAUD001');invalidLegacy.writeUInt32LE(1,8);await fs.writeFile(path.join(out,'invalid-v1-large.lqaudio'),invalidLegacy);await assert.rejects(scanAudioJournal(path.join(out,'invalid-v1-large.lqaudio')),/Bloco/);
  await exportAudioJournal(large.path,path.join(out,'large.csv'),0,'csv');assert.ok((await fs.readFile(path.join(out,'large.csv'),'utf8')).includes(',-0\n'));
  const tornLarge=path.join(out,'torn-large.lqaudio');for(const cut of [32,33,79,80,100,1000,largePrefix-1,largePrefix,largePrefix+1,largeBytes.length-1]){await fs.writeFile(tornLarge,largeBytes.subarray(0,cut));const scan=await scanAudioJournal(tornLarge);assert.equal(scan.rows,cut<largePrefix?0:4096);}
  let largeSyncs=0;const retryLarge=await AudioJournal.create(path.join(out,'retry-large.lqaudio'),async name=>{const h=await fs.open(name,'wx');return{write:(b,o,l,p)=>h.write(b,o,Math.min(l,503),p),truncate:n=>h.truncate(n),close:()=>h.close(),sync:async()=>{if(++largeSyncs===2)throw Error('large sync failure');await h.sync();}};});
  await assert.rejects(retryLarge.append(largeBatch),/large sync/);assert.equal(retryLarge.status.rows,0);await retryLarge.append(largeBatch);await retryLarge.append(largeBatch);await retryLarge.close();assert.equal((await scanAudioJournal(retryLarge.path)).rows,4096);
  const continuity=await AudioJournal.create(path.join(out,'continuity.lqaudio'));await continuity.append(batch(1,0,1));const gap=batch(2,1,1);gap.payload.audio!.timestampsNs[0]=(origin+2000000000n).toString();await assert.rejects(continuity.append(gap),/Grade temporal/);await continuity.close();
  const multi=await AudioJournal.create(path.join(out,'epochs.lqaudio'));await multi.append(batch(1,0,2,44100,'one'));
  const second=batch(1,0,2,48000,'two');second.payload.audio!.values[0]=-0;await multi.append(second);await multi.close();
  assert.equal((await scanAudioJournal(multi.path)).epochs.length,2);
  await exportAudioJournal(multi.path,path.join(out,'second.csv'),1,'csv');assert.ok((await fs.readFile(path.join(out,'second.csv'),'utf8')).includes(',-0\n'));
  // A real child is killed with a partial fourth frame. The first three synchronized frames survive.
  const killed=path.join(out,'killed.lqaudio');
  const script=`const fs=require('fs/promises'),{AudioJournal}=require(${JSON.stringify(path.join(__dirname,'AudioJournal.js'))});(async()=>{const b=${JSON.stringify(batch(1,0,4))};let writes=0;const w=await AudioJournal.create(${JSON.stringify(killed)},async name=>{const h=await fs.open(name,'wx');return{truncate:n=>h.truncate(n),sync:()=>h.sync(),close:()=>h.close(),write:async(buf,o,l,p)=>{if(++writes===5){await h.write(buf,o,Math.floor(l/2),p);setInterval(()=>{},1000);process.stdout.write('partial\\n');await new Promise(()=>{});}return h.write(buf,o,l,p);}};});for(let i=0;i<4;i++){b.batchId=i+1;b.fromSeq=i*4;b.toSeq=(i+1)*4;b.reset=i===0;b.payload.audio.timestampsNs=Array.from({length:4},(_,j)=>(BigInt(${JSON.stringify(origin.toString())})+(BigInt(i*4+j)*1000000000n+47999n)/48000n).toString());await w.append(b);}})().catch(e=>{console.error(e);process.exit(2);});`;
  const child=spawn(process.execPath,['-e',script],{windowsHide:true,stdio:['ignore','pipe','pipe']});let childLog='',killSent=false;
  child.stdout.on('data',(b:Buffer)=>{childLog+=b.toString();if(childLog.includes('partial')&&!killSent)killSent=child.kill();});child.stderr.on('data',(b:Buffer)=>{childLog+=b.toString();});
  const childExit=await new Promise<{code:number|null;signal:NodeJS.Signals|null}>((resolve,reject)=>{const timeout=setTimeout(()=>{child.kill();reject(new Error('kill test timeout: '+childLog));},10000);child.once('error',reject);child.once('exit',(code,signal)=>{clearTimeout(timeout);resolve({code,signal});});});
  assert.ok(childLog.includes('partial') && killSent && (childExit.code!==0 || childExit.signal!==null),JSON.stringify({childLog,killSent,childExit}));
  const recovered=await scanAudioJournal(killed);assert.equal(recovered.rows,12);assert.ok(recovered.ignoredTailBytes>0);
  const longRows=Number(process.env.LASECSIMUL_AUDIO_LONG_ROWS??0);let retainedBuffers=0;
  if(longRows){assert.ok(Number.isSafeInteger(longRows)&&longRows>16000000);const long=await AudioJournal.create(path.join(out,'long.lqaudio'));const started=Date.now();
    for(let from=0,id=1;from<longRows;from+=4096,++id){await long.append(batch(id,from,Math.min(4096,longRows-from),48000,'long'));if(id%1024===0){global.gc?.();retainedBuffers=Math.max(retainedBuffers,process.memoryUsage().arrayBuffers);}}
    await long.close();const scanned=await scanAudioJournal(long.path);assert.equal(scanned.rows,longRows);assert.equal(scanned.epochs[0]!.lastNs,(origin+(BigInt(longRows-1)*1000000000n+47999n)/48000n).toString());assert.ok(retainedBuffers<8*1024*1024,'retained arrays should be bounded after GC');console.log(`AUDIO_LONG rows=${longRows} secondsVirtual=${longRows/48000} wallMs=${Date.now()-started} retainedBuffers=${retainedBuffers}`);
  }
  const result={passed:true,rows:5000,tornPositions:cuts,failedSyncRetried:true,corruptionRejected:true,shortWrites:true,killSent,childExit,killedChildRecoveredRows:12,longRows,longPageRows:4096,retainedBuffers,journalVersion:2,legacyV1GoldenRead:true,largePageRows:4096,largeFailedSyncRetried:true};await fs.writeFile(path.join(out,'report.json'),JSON.stringify(result,null,2)+'\n');
  console.log('Audio journal: PASS '+JSON.stringify(result));
})().catch(error=>{console.error(error);process.exitCode=1;});
