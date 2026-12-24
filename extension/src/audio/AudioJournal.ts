// SPDX-License-Identifier: GPL-3.0-or-later
import * as fs from "fs/promises";
import { createHash } from "crypto";
import { AudioCaptureBuffer, audioWavHeader } from "../ui/webview/electrical/AudioCaptureBuffer";
import type { ElectricalHistoryBatch } from "../ui/webview/electrical/historyProtocol";

const HEADER=32, FRAME=48, MAX_ROWS=4096, LEGACY_MAX_ROWS=1024, MAX_META=16384;
interface Meta { captureId:string;componentId:string;batchId:number;generation:number;fromSeq:number;toSeq:number;reset:boolean;sampleRateHz:number }
export interface AudioJournalProgress { path:string;rows:number;pages:number;bytes:number;epochs:number }
export interface AudioJournalFile {
  write(buffer:Buffer,offset:number,length:number,position:number):Promise<{bytesWritten:number}>;
  truncate(length:number):Promise<void>;sync():Promise<void>;close():Promise<void>;
}
function header(version:1|2=2):Buffer {const b=Buffer.alloc(HEADER);b.write('LSAUD00'+version);b.writeUInt32LE(version,8);b.writeUInt32LE(HEADER,12);b.writeUInt32LE(16,16);return b;}
async function writeAll(file:AudioJournalFile,bytes:Buffer,position:number):Promise<void>{
  let at=0;while(at<bytes.length){const {bytesWritten}=await file.write(bytes,at,bytes.length-at,position+at);if(bytesWritten<1)throw new Error('Escrita de áudio sem progresso');at+=bytesWritten;}
}
function metaOf(batch:ElectricalHistoryBatch):Meta {
  const rate=batch.payload.audio?.sampleRateHz;
  if(typeof batch.captureId!=='string' || !batch.captureId.length || batch.captureId.length>128 || typeof batch.payload.componentId!=='string' || !batch.payload.componentId.length || batch.payload.componentId.length>256 || typeof batch.reset!=='boolean' ||
      ![batch.batchId,batch.generation,batch.fromSeq,batch.toSeq,rate].every(n=>Number.isSafeInteger(n)) ||
      batch.batchId<1 || batch.generation<1 || batch.fromSeq<0 || batch.toSeq<batch.fromSeq || batch.toSeq-batch.fromSeq>MAX_ROWS || rate!<1 || rate!>192000)
    throw new Error('Metadados de áudio inválidos');
  return {captureId:batch.captureId,componentId:batch.payload.componentId,batchId:batch.batchId,generation:batch.generation,fromSeq:batch.fromSeq,toSeq:batch.toSeq,reset:batch.reset,sampleRateHz:rate!};
}
function encode(batch:ElectricalHistoryBatch):{bytes:Buffer;digest:string;meta:Meta}{
  const meta=metaOf(batch),p=batch.payload.audio!;
  if(p.values.length!==meta.toSeq-meta.fromSeq || p.timestampsNs.length!==p.values.length)throw new Error('Página de áudio truncada');
  const json=Buffer.from(JSON.stringify(meta)),prefix=Buffer.alloc(16),data=Buffer.alloc(json.length+p.values.length*16);
  json.copy(data);for(let i=0;i<p.values.length;++i){
    if(!/^(0|[1-9][0-9]*)$/.test(p.timestampsNs[i]!) || !Number.isFinite(p.values[i]))throw new Error('Amostra de áudio inválida');
    const time=BigInt(p.timestampsNs[i]!);if(time>=0xffffffffffffffffn)throw new Error('Timestamp de áudio inválido');
    data.writeBigUInt64LE(time,json.length+16*i);data.writeDoubleLE(p.values[i]!,json.length+16*i+8);
  }
  prefix.write('PAGE');prefix.writeUInt32LE(json.length,4);prefix.writeUInt32LE(p.values.length,8);prefix.writeUInt32LE(data.length,12);
  const digest=createHash('sha256').update(prefix).update(data).digest();
  return {bytes:Buffer.concat([prefix,digest,data]),digest:digest.toString('hex'),meta};
}
function epochKey(meta:Meta):string{return JSON.stringify([meta.captureId,meta.generation,meta.componentId]);}

/** One bounded page in flight. File creation is exclusive; existing recordings are never overwritten. */
export class AudioJournal {
  private validator=new AudioCaptureBuffer(MAX_ROWS);
  private key='';private lastDigest='';private lastMeta?:Meta;private pending?:ReturnType<typeof encode>;private inFlight=false;
  private tail:Promise<unknown>=Promise.resolve();private closing=false;private closeTask?:Promise<void>;
  private progress:AudioJournalProgress;
  private constructor(readonly path:string,private file:AudioJournalFile){this.progress={path,rows:0,pages:0,bytes:HEADER,epochs:0};}
  static async create(path:string,openFile:(path:string)=>Promise<AudioJournalFile>=p=>fs.open(p,'wx')):Promise<AudioJournal>{
    const file=await openFile(path);
    try{await writeAll(file,header(),0);await file.sync();return new AudioJournal(path,file);}
    catch(error){await file.close();throw error;}
  }
  get status():AudioJournalProgress{return {...this.progress};}
  async flush():Promise<AudioJournalProgress>{await this.tail;return this.status;}
  append(batch:ElectricalHistoryBatch):Promise<AudioJournalProgress>{
    if(this.closing)return Promise.reject(new Error('Gravação em disco encerrada'));
    if(this.inFlight)return Promise.reject(new Error('Aguarde a gravação do lote anterior'));
    this.inFlight=true;
    // Snapshot incoming arrays before asynchronous I/O; callers cannot mutate a queued page.
    let encoded:ReturnType<typeof encode>,snapshot:ElectricalHistoryBatch;
    try{encoded=encode(batch);snapshot=decode(encoded.bytes);}catch(error){this.inFlight=false;return Promise.reject(error);}
    const task=this.tail.catch(()=>undefined).then(async()=>{
      if(this.pending && this.pending.digest!==encoded.digest)throw new Error('Confirme novamente o lote de áudio cuja escrita falhou');
      if(this.lastDigest===encoded.digest)return this.status;
      if(this.lastMeta && this.lastMeta.captureId===encoded.meta.captureId && this.lastMeta.generation===encoded.meta.generation && this.lastMeta.batchId===encoded.meta.batchId)
        throw new Error('Lote de áudio repetido com dados diferentes');
      if(!this.pending){
        const key=epochKey(encoded.meta);
        if(key!==this.key){if(this.key && !snapshot.reset)throw new Error('Nova época de áudio sem reset');this.validator.bind(snapshot.captureId);}
        this.validator.ingest(snapshot);
        if(!Number.isSafeInteger(this.progress.rows+encoded.meta.toSeq-encoded.meta.fromSeq) || !Number.isSafeInteger(this.progress.bytes+encoded.bytes.length))throw new Error('Contador de áudio esgotado');
        this.pending=encoded;
      }
      // Only unacknowledged bytes from our own failed append can be truncated.
      await this.file.truncate(this.progress.bytes);
      await writeAll(this.file,this.pending.bytes,this.progress.bytes);
      await this.file.sync();
      const key=epochKey(encoded.meta);
      this.progress={...this.progress,rows:this.progress.rows+encoded.meta.toSeq-encoded.meta.fromSeq,pages:this.progress.pages+1,
        bytes:this.progress.bytes+encoded.bytes.length,epochs:this.progress.epochs+Number(this.key!==key)};
      this.key=key;this.lastDigest=encoded.digest;this.lastMeta=encoded.meta;this.pending=undefined;this.validator.discard();return this.status;
    });
    const result=task.finally(()=>{this.inFlight=false;});this.tail=result;return result;
  }
  close():Promise<void>{
    if(this.closeTask)return this.closeTask;this.closing=true;
    this.closeTask=this.tail.catch(()=>undefined).then(async()=>{try{await this.file.sync();}finally{await this.file.close();}});return this.closeTask;
  }
}

function decode(bytes:Buffer):ElectricalHistoryBatch{
  if(bytes.length<FRAME || bytes.toString('ascii',0,4)!=='PAGE')throw new Error('Bloco de áudio inválido');
  const metaSize=bytes.readUInt32LE(4),count=bytes.readUInt32LE(8),payload=bytes.readUInt32LE(12);
  if(metaSize>MAX_META || count>MAX_ROWS || payload!==metaSize+16*count || bytes.length!==FRAME+payload)throw new Error('Tamanho do bloco de áudio inválido');
  if(!createHash('sha256').update(bytes.subarray(0,16)).update(bytes.subarray(FRAME)).digest().equals(bytes.subarray(16,FRAME)))throw new Error('Integridade do bloco de áudio inválida');
  const meta=JSON.parse(bytes.toString('utf8',FRAME,FRAME+metaSize)) as Meta;
  const timestampsNs:string[]=[],values:number[]=[];
  for(let i=0;i<count;++i){timestampsNs.push(bytes.readBigUInt64LE(FRAME+metaSize+16*i).toString());values.push(bytes.readDoubleLE(FRAME+metaSize+16*i+8));}
  const batch:ElectricalHistoryBatch={type:'historyBatch',captureId:meta.captureId,batchId:meta.batchId,generation:meta.generation,fromSeq:meta.fromSeq,toSeq:meta.toSeq,reset:meta.reset,
    payload:{componentId:meta.componentId,audio:{sampleRateHz:meta.sampleRateHz,timestampsNs,values}}};
  metaOf(batch);if(meta.toSeq-meta.fromSeq!==count)throw new Error('Sequência do bloco de áudio inválida');return batch;
}
async function readAll(file:fs.FileHandle,bytes:Buffer,position:number):Promise<void>{
  let at=0;while(at<bytes.length){const {bytesRead}=await file.read(bytes,at,bytes.length-at,position+at);if(!bytesRead)throw new Error('Arquivo de áudio mudou durante a leitura');at+=bytesRead;}
}
interface FrameResult { batch:ElectricalHistoryBatch;end:number }
async function* frames(path:string,limit?:number):AsyncGenerator<FrameResult,number>{
  const file=await fs.open(path,'r');let offset=HEADER;
  try{
    const size=limit??(await file.stat()).size;if(!Number.isSafeInteger(size))throw new Error('Arquivo de áudio excede a precisão do contador');
    if(size<HEADER)throw new Error('Cabeçalho de áudio incompleto');
    const h=Buffer.alloc(HEADER);await readAll(file,h,0);
    const rowLimit=h.equals(header(1))?LEGACY_MAX_ROWS:h.equals(header(2))?MAX_ROWS:0;
    if(!rowLimit)throw new Error('Formato de áudio desconhecido');
    const validator=new AudioCaptureBuffer(MAX_ROWS);let key='',lastMeta:Meta|undefined;
    while(offset<size){
      if(size-offset<FRAME)return offset;
      const prefix=Buffer.alloc(FRAME);await readAll(file,prefix,offset);
      const metaSize=prefix.readUInt32LE(4),count=prefix.readUInt32LE(8),payload=prefix.readUInt32LE(12);
      if(prefix.toString('ascii',0,4)!=='PAGE' || metaSize>MAX_META || count>rowLimit || payload!==metaSize+16*count)throw new Error('Bloco de áudio inválido em '+offset);
      if(size-offset<FRAME+payload)return offset;
      const bytes=Buffer.alloc(FRAME+payload);prefix.copy(bytes);await readAll(file,bytes.subarray(FRAME),offset+FRAME);
      let batch:ElectricalHistoryBatch;try{batch=decode(bytes);}catch(error){throw new Error('Falha no áudio em '+offset+': '+String(error));}
      const meta=metaOf(batch),next=epochKey(meta);if(next!==key){if(key && !batch.reset)throw new Error('Época de áudio sem reset');validator.bind(batch.captureId);key=next;}
      else if(lastMeta && meta.batchId<=lastMeta.batchId)throw new Error('Bloco de áudio duplicado ou fora de ordem');
      lastMeta=meta;
      validator.ingest(batch);validator.discard();offset+=bytes.length;yield{batch,end:offset};
    }
    return offset;
  }finally{await file.close();}
}
export interface AudioJournalEpoch {captureId:string;componentId:string;generation:number;sampleRateHz:number;rows:number;firstNs?:string;lastNs?:string}
export interface AudioJournalScan {epochs:AudioJournalEpoch[];validBytes:number;ignoredTailBytes:number;rows:number;pages:number}
export async function scanAudioJournal(path:string):Promise<AudioJournalScan>{
  const size=(await fs.stat(path)).size,iterator=frames(path,size),epochs:AudioJournalEpoch[]=[];let rows=0,pages=0;
  for(;;){const item=await iterator.next();if(item.done)return{epochs,validBytes:item.value,ignoredTailBytes:size-item.value,rows,pages};
    const b=item.value.batch,p=b.payload.audio!,last=epochs.at(-1);let epoch=last;
    if(!epoch || epoch.captureId!==b.captureId || epoch.generation!==b.generation || epoch.componentId!==b.payload.componentId){epoch={captureId:b.captureId,componentId:b.payload.componentId,generation:b.generation,sampleRateHz:p.sampleRateHz,rows:0};epochs.push(epoch);}
    epoch.rows+=p.values.length;if(p.timestampsNs.length){epoch.firstNs??=p.timestampsNs[0];epoch.lastNs=p.timestampsNs.at(-1);}
    rows+=p.values.length;++pages;
  }
}
/** Read-only recovery/export of the complete verified prefix; source bytes are never modified. */
export async function exportAudioJournal(source:string,target:string,epochIndex:number,format:'csv'|'wav',fullScaleVolts=1):Promise<{rows:number;clipped:number;ignoredTailBytes:number}>{
  const scan=await scanAudioJournal(source),epoch=scan.epochs[epochIndex];if(!epoch || !epoch.rows)throw new Error('Trecho de áudio vazio ou inexistente');
  if(format==='wav' && (!Number.isFinite(fullScaleVolts) || fullScaleVolts<=0))throw new Error('Escala de áudio inválida');
  const initial=format==='wav'?Buffer.from(audioWavHeader(epoch.sampleRateHz,epoch.rows)):Buffer.from('tempo_ns,volts\n');
  const file=await fs.open(target,'wx');let offset=0,rows=0,clipped=0;
  try{
    await writeAll(file,initial,offset);offset+=initial.length;let index=-1,key='';
    for await(const {batch} of frames(source,scan.validBytes)){
      const meta=metaOf(batch),next=epochKey(meta);if(next!==key){++index;key=next;}if(index>epochIndex)break;if(index!==epochIndex)continue;
      const p=batch.payload.audio!;let bytes:Buffer;
      if(format==='csv')bytes=Buffer.from(p.values.map((value,i)=>p.timestampsNs[i]+','+(Object.is(value,-0)?'-0':String(value))+'\n').join(''));
      else{bytes=Buffer.alloc(4*p.values.length);for(let i=0;i<p.values.length;++i){const value=p.values[i]!/fullScaleVolts;if(Math.abs(value)>1)++clipped;bytes.writeFloatLE(Math.max(-1,Math.min(1,value)),4*i);}}
      await writeAll(file,bytes,offset);offset+=bytes.length;rows+=p.values.length;
    }
    if(rows!==epoch.rows)throw new Error('Arquivo de áudio mudou durante a exportação');await file.sync();
    return{rows,clipped,ignoredTailBytes:scan.ignoredTailBytes};
  }finally{await file.close();}
}
