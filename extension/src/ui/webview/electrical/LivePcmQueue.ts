// SPDX-License-Identifier: GPL-3.0-or-later
/** Bounded streaming linear resampler. Audio preview never modifies raw capture. */
export class LivePcmQueue {
  private blocks:Array<{id:number;data:Float32Array;offset:number}>=[];
  private fraction=0;
  private debt=0;
  private lastId=0;
  private completed:number[]=[];
  private ended=false;
  queuedRows=0;
  consumedRows=0;
  renderedFrames=0;
  underflowFrames=0;
  constructor(readonly inputRate:number,readonly outputRate:number,readonly capacity=8192){
    if(!Number.isInteger(inputRate)||inputRate<1||inputRate>192000||!Number.isInteger(outputRate)||outputRate<8000||outputRate>192000||!Number.isInteger(capacity)||capacity<1024||capacity>65536)throw new Error('Configuração PCM inválida');
  }
  /** Leave enough admission space for a whole maximum-size packet while warming.
   * Otherwise an intermediate fill can neither render nor accept its next page. */
  warmupRows(rate:number):number{
    if(!Number.isFinite(rate)||rate<0)throw new Error('Velocidade PCM inválida');
    return rate===0?1:Math.min(this.capacity-Math.min(this.capacity,4096)+1,Math.max(1,Math.ceil(this.inputRate*Math.max(1,rate)*.04)));
  }
  push(id:number,data:Float32Array):boolean{
    if(!Number.isSafeInteger(id)||id<1||id<this.lastId||this.ended||!data.length||data.length>4096||!data.every(Number.isFinite))throw new Error('Bloco PCM inválido');
    if(id===this.lastId)return true;
    if(this.queuedRows+data.length>this.capacity)return false;
    this.lastId=id;this.blocks.push({id,data,offset:0});this.queuedRows+=data.length;
    if(this.debt){const n=Math.min(this.debt,this.queuedRows);this.advance(n);this.debt-=n;}
    return true;
  }
  finish():void{this.ended=true;}
  takeCompleted():number[]{const result=this.completed;this.completed=[];return result;}
  private peek(offset:number):number|undefined{
    for(const block of this.blocks){const available=block.data.length-block.offset;if(offset<available)return block.data[block.offset+offset];offset-=available;}return undefined;
  }
  private advance(count:number):number{
    let consumed=0;
    while(count && this.blocks.length){const b=this.blocks[0]!,n=Math.min(count,b.data.length-b.offset);b.offset+=n;count-=n;consumed+=n;this.queuedRows-=n;this.consumedRows+=n;
      if(b.offset===b.data.length){this.completed.push(b.id);this.blocks.shift();}}
    return consumed;
  }
  /** rate=0 (Livre) compresses the current queue into one output quantum.
   * Fixed rates retain a fractional cursor and skipped-sample debt across pages. */
  render(output:Float32Array,rate:number):number{
    if(!Number.isFinite(rate)||rate<0)throw new Error('Velocidade PCM inválida');
    output.fill(0);const step=rate===0?this.queuedRows/output.length:this.inputRate/this.outputRate*rate;
    if(!Number.isFinite(step))throw new Error('Velocidade PCM excedeu a precisão');
    if(!step){if(!this.ended)this.underflowFrames+=output.length;return 0;}
    let written=0;
    for(let i=0;i<output.length;++i){
      const a=this.peek(0),next=this.peek(1);
      if(a===undefined || this.debt || (rate!==0 && this.fraction>1e-12 && next===undefined&&!this.ended))break;
      output[i]=a+((next??a)-a)*this.fraction;++written;++this.renderedFrames;
      this.fraction+=step;const whole=Math.floor(this.fraction);this.fraction-=whole;
      const taken=this.advance(whole);this.debt+=whole-taken;
    }
    if(!this.ended)this.underflowFrames+=output.length-written;
    return written;
  }
}
