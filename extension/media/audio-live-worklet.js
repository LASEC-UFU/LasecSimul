// SPDX-License-Identifier: GPL-3.0-or-later
import {LivePcmQueue} from '../out-webview/electrical/LivePcmQueue.js';
class LasecLiveAudio extends AudioWorkletProcessor {
  constructor(){super();this.queue=new LivePcmQueue(48000,sampleRate);this.rate=1;this.active=false;this.epoch='';this.starved=false;this.warming=true;
    this.port.onmessage=({data:m})=>{try{
      if(m.type==='reset'){this.epoch=m.epoch;this.queue=new LivePcmQueue(m.sampleRateHz??48000,sampleRate);this.starved=false;this.warming=true;}
      else if(m.type==='control'){if(!Number.isFinite(m.rate)||m.rate<0)throw Error('Velocidade inválida');this.rate=m.rate;this.active=!!m.running;}
      else if(m.type==='pcm'&&m.epoch===this.epoch){
        const accepted=this.queue.push(m.id,m.values);this.port.postMessage({type:accepted?'accepted':'full',epoch:this.epoch,id:m.id,queuedRows:this.queue.queuedRows});
      }
      else if(m.type==='finish')this.queue.finish();
    }catch(error){this.port.postMessage({type:'error',message:String(error),epoch:this.epoch});}};
  }
  process(_inputs,outputs){const output=outputs[0]?.[0];if(!output)return true;output.fill(0);
    if(this.active){
      const target=this.rate===0?1:Math.min(6144,Math.max(1,Math.ceil(this.queue.inputRate*Math.max(1,this.rate)*.04)));
      if(this.warming&&this.queue.queuedRows<target)return true;this.warming=false;
      const rendered=this.queue.render(output,this.rate),completed=this.queue.takeCompleted();
      if(completed.length)this.port.postMessage({type:'consumed',epoch:this.epoch,ids:completed,queuedRows:this.queue.queuedRows,consumedRows:this.queue.consumedRows});
      if(rendered<output.length&&!this.starved){this.starved=true;this.warming=true;this.port.postMessage({type:'starved',epoch:this.epoch});}
      else if(rendered===output.length)this.starved=false;
    }return true;
  }
}
registerProcessor('lasec-live-audio',LasecLiveAudio);
