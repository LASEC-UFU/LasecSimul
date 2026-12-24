// SPDX-License-Identifier: GPL-3.0-or-later
export interface AudioPumpTimer {unref?():unknown}
export interface AudioPumpClock {set(callback:()=>void,ms:number):AudioPumpTimer;clear(timer:AudioPumpTimer):void}
export interface AudioPumpState {status:'running'|'paused'|'stopped';rate:number;sampleRateHz?:number}

/** Reserve three quarters of the native ring's wall horizon for transport and
 * consumer latency. Unknown rates use the highest supported acquisition rate. */
export function audioHistoryPollMs(rate:number,sampleRateHz=192000):number{
  if(!Number.isFinite(rate)||rate<0||!Number.isSafeInteger(sampleRateHz)||sampleRateHz<1||sampleRateHz>192000)throw new Error('Cadência de áudio inválida');
  return rate===0?1:Math.max(1,Math.min(40,Math.floor(8192*1000/(sampleRateHz*rate)/4)));
}

/** One host timer, independent of browser rendering. The flow still owns read
 * coalescing, bounded pages and ACKs; requesting history never grants credit. */
export class AudioHistoryPump {
  private timer?:AudioPumpTimer;
  private interval?:number;
  private version=0;
  private disposed=false;
  constructor(private readonly request:()=>void|PromiseLike<void>,private readonly failure:(error:unknown)=>void,
    private readonly clock:AudioPumpClock={set:(callback,ms)=>setTimeout(callback,ms),clear:timer=>clearTimeout(timer as ReturnType<typeof setTimeout>)}){}
  update(state:AudioPumpState):void{
    if(this.disposed)return;
    const interval=state.status==='running'?audioHistoryPollMs(state.rate,state.sampleRateHz):undefined;
    if(interval===this.interval)return;
    this.stop();this.interval=interval;if(interval!==undefined)this.schedule(this.version);
  }
  stop():void{++this.version;if(this.timer)this.clock.clear(this.timer);this.timer=undefined;this.interval=undefined;}
  dispose():void{this.stop();this.disposed=true;}
  private schedule(version:number):void{
    this.timer=this.clock.set(()=>{
      if(this.disposed||version!==this.version||this.interval===undefined)return;this.timer=undefined;
      try{
        const task=this.request();
        if(task&&typeof task.then==='function')Promise.resolve(task).then(()=>this.finished(version),error=>this.failed(version,error));
        else this.finished(version);
      }catch(error){this.failed(version,error);}
    },this.interval!);this.timer.unref?.();
  }
  private finished(version:number):void{if(!this.disposed&&version===this.version&&this.interval!==undefined)this.schedule(version);}
  private failed(version:number,error:unknown):void{if(!this.disposed&&version===this.version){this.stop();this.failure(error);}}
}
