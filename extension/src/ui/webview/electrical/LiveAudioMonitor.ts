// SPDX-License-Identifier: GPL-3.0-or-later
import {electricalHistoryReceipt,type ElectricalHistoryReceipt} from './historyProtocol.js';
import type {LiveAudioControl,LivePcmBatch} from './liveAudioProtocol.js';

export class LiveAudioMonitor {
  private context?:AudioContext;
  private node?:AudioWorkletNode;
  private gain?:GainNode;
  private version=0;
  private control:LiveAudioControl={status:'stopped',rate:1};
  private controls:Promise<void>=Promise.resolve();
  private captureId='';private inputRate?:number;
  private cursor?:{generation:number;nextSeq:number;rate:number;first:bigint|undefined;last:bigint|undefined;count:number};
  private pending?:{batch:LivePcmBatch;values:Float32Array;sent:boolean;cursor:NonNullable<LiveAudioMonitor['cursor']>};
  private last?:ElectricalHistoryReceipt;
  private rows=0;private consumed=0;private clipped=0;private starvations=0;private queued=0;
  fullScaleVolts=1;
  constructor(private readonly receipt:(receipt:ElectricalHistoryReceipt)=>void,private readonly changed:(stats:ReturnType<LiveAudioMonitor['statistics']>)=>void,
    private readonly error:(message:string)=>void){}
  statistics():{acceptedRows:number;consumedRows:number;queuedRows:number;clipped:number;starvations:number;state:LiveAudioControl['status'];rate:number}{return{acceptedRows:this.rows,consumedRows:this.consumed,queuedRows:this.queued,clipped:this.clipped,starvations:this.starvations,state:this.control.status,rate:this.control.rate};}
  get enabled():boolean{return !!this.node;}
  async start(workletUrl:string):Promise<void>{
    await this.stop();const version=++this.version,context=new AudioContext({latencyHint:'interactive'});this.context=context;
    try{
      await context.audioWorklet.addModule(workletUrl);if(version!==this.version){await context.close();return;}
      const node=new AudioWorkletNode(context,'lasec-live-audio',{numberOfInputs:0,numberOfOutputs:1,outputChannelCount:[1]});
      const gain=context.createGain();gain.gain.value=.1;node.connect(gain);gain.connect(context.destination);this.node=node;this.gain=gain;
      node.port.onmessage=({data:m}:MessageEvent)=>{if(version!==this.version||m.epoch!==this.captureId)return;
        if(m.type==='accepted'&&this.pending&&this.pending.batch.batchId===m.id){
          const batch=this.pending.batch;this.last=electricalHistoryReceipt(batch);this.rows+=batch.toSeq-batch.fromSeq;this.queued=m.queuedRows;
          this.cursor=this.pending.cursor;this.pending=undefined;this.receipt(this.last);
        }else if(m.type==='full'&&this.pending&&this.pending.batch.batchId===m.id){this.pending.sent=false;this.queued=m.queuedRows;}
        else if(m.type==='consumed'){this.queued=m.queuedRows;this.consumed=m.consumedRows;this.sendPending();}
        else if(m.type==='starved')++this.starvations;
        else if(m.type==='error')this.error(m.message);
        this.changed(this.statistics());
      };
      node.onprocessorerror=()=>{if(version===this.version)this.error('O processador de áudio parou. Desative e ative o monitor novamente.');};
      await context.resume();await this.setControl(this.control);
    }catch(error){await this.stop();throw error;}
  }
  async stop():Promise<void>{
    ++this.version;this.pending=undefined;this.captureId='';this.node?.disconnect();this.node=undefined;this.gain=undefined;
    const context=this.context;this.context=undefined;if(context && context.state!=='closed')await context.close();
  }
  bind(captureId:string):void{
    this.captureId=captureId;this.inputRate=undefined;this.pending=undefined;this.last=undefined;this.cursor=undefined;
    this.rows=this.consumed=this.clipped=this.starvations=this.queued=0;this.node?.port.postMessage({type:'reset',epoch:captureId});this.changed(this.statistics());
  }
  setControl(control:LiveAudioControl):Promise<void>{
    if(!Number.isFinite(control.rate)||control.rate<0)throw new Error('Velocidade de áudio inválida');
    this.control=control;
    if(control.status==='stopped'){this.bind('');this.node?.port.postMessage({type:'control',running:false,rate:control.rate});}
    this.controls=this.controls.catch(()=>undefined).then(async()=>{
      const context=this.context,node=this.node;if(!context||!node||context.state==='closed')return;
      const current=this.control;node.port.postMessage({type:'control',running:current.status==='running',rate:current.rate});
      if(current.status==='running')await context.resume();else await context.suspend();
      this.changed(this.statistics());
    });return this.controls;
  }
  setVolume(value:number):void{if(!Number.isFinite(value)||value<0||value>1)throw new Error('Volume inválido');if(this.gain)this.gain.gain.value=value;}
  ingest(batch:LivePcmBatch):void{
    if(!this.node||batch.captureId!==this.captureId)return;
    if(this.last && batch.batchId===this.last.batchId && batch.generation===this.last.generation && batch.toSeq===this.last.toSeq){this.receipt(this.last);return;}
    if(this.pending){if(this.pending.batch.batchId!==batch.batchId)throw new Error('Mais de um lote PCM pendente');return;}
    const count=batch.toSeq-batch.fromSeq;
    if(batch.format!=='float64-le'||typeof batch.reset!=='boolean'||!(batch.values instanceof ArrayBuffer)||batch.values.byteLength!==count*8||count<0||count>4096||
      ![batch.batchId,batch.generation,batch.fromSeq,batch.toSeq,batch.sampleRateHz].every(Number.isSafeInteger)||batch.batchId<1||batch.generation<1||batch.fromSeq<0||batch.sampleRateHz<1||batch.sampleRateHz>192000||
      (this.last&&batch.batchId<=this.last.batchId))throw new Error('Página PCM compacta inválida');
    const fresh=!this.cursor||this.cursor.generation!==batch.generation;
    if((!fresh&&(batch.reset||batch.fromSeq!==this.cursor!.nextSeq||batch.sampleRateHz!==this.cursor!.rate))||(fresh&&this.cursor&&!batch.reset))throw new Error('Lacuna no monitor ao vivo');
    const origin=fresh?undefined:this.cursor!.first,previous=fresh?undefined:this.cursor!.last,total=fresh?0:this.cursor!.count;
    let first=origin,last=previous;
    if(count){
      if(typeof batch.firstNs!=='string'||typeof batch.lastNs!=='string'||!/^(0|[1-9][0-9]*)$/.test(batch.firstNs)||!/^(0|[1-9][0-9]*)$/.test(batch.lastNs))throw new Error('Timestamp PCM inválido');
      const a=BigInt(batch.firstNs),b=BigInt(batch.lastNs);first??=a;last=b;
      if(a>=0xffffffffffffffffn||b>=0xffffffffffffffffn||b<a||(previous!==undefined&&a<=previous))throw new Error('Ordem PCM inválida');
      for(const [time,index] of [[a,total],[b,total+count-1]] as const){const phase=(time-first)*BigInt(batch.sampleRateHz)-BigInt(index)*1000000000n;if(phase<=-BigInt(batch.sampleRateHz)||phase>=BigInt(batch.sampleRateHz))throw new Error('Grade PCM incompatível');}
    }
    const cursor={generation:batch.generation,nextSeq:batch.toSeq,rate:batch.sampleRateHz,first,last,count:total+count};
    if(!Number.isFinite(this.fullScaleVolts)||this.fullScaleVolts<=0)throw new Error('Escala de áudio inválida');
    if(this.inputRate===undefined){this.inputRate=batch.sampleRateHz;this.node.port.postMessage({type:'reset',epoch:this.captureId,sampleRateHz:this.inputRate});}
    if(!count){this.cursor=cursor;this.last=electricalHistoryReceipt(batch);this.receipt(this.last);return;}
    const values=new Float32Array(count),raw=new DataView(batch.values);let clipped=0;
    for(let i=0;i<values.length;++i){const voltage=raw.getFloat64(i*8,true);if(!Number.isFinite(voltage))throw new Error('Tensão PCM inválida');const value=voltage/this.fullScaleVolts;if(Math.abs(value)>1)++clipped;values[i]=Math.max(-1,Math.min(1,value));}
    this.clipped+=clipped;this.pending={batch,values,sent:false,cursor};this.sendPending();
  }
  private sendPending():void{
    const pending=this.pending;if(!this.node||!pending||pending.sent||this.queued+pending.values.length>8192)return;
    const values=pending.values.slice();pending.sent=true;this.node.port.postMessage({type:'pcm',epoch:this.captureId,id:pending.batch.batchId,values},[values.buffer]);
  }
}
