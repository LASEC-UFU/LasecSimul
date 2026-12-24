// SPDX-License-Identifier: GPL-3.0-or-later
import {strict as assert} from 'assert';
import {AudioHistoryPump,audioHistoryPollMs,type AudioPumpTimer,type AudioPumpClock} from './AudioHistoryPump';
class Clock implements AudioPumpClock {
  now=0;jobs=new Map<AudioPumpTimer,{at:number;callback:()=>void}>();
  set(callback:()=>void,ms:number):AudioPumpTimer{const timer={};this.jobs.set(timer,{at:this.now+ms,callback});return timer;}
  clear(timer:AudioPumpTimer):void{this.jobs.delete(timer);}
  advance(ms:number):void{const end=this.now+ms;for(;;){const next=[...this.jobs].sort((a,b)=>a[1].at-b[1].at)[0];if(!next||next[1].at>end)break;this.now=next[1].at;this.jobs.delete(next[0]);next[1].callback();assert.ok(this.jobs.size<=1);}this.now=end;}
}
for(const hz of [44100,48000,192000])for(const rate of [1,1.5,2,2.5,3])assert.ok(audioHistoryPollMs(rate,hz)<=8192*1000/(hz*rate)/4);
assert.equal(audioHistoryPollMs(3,48000),14);assert.equal(audioHistoryPollMs(3,192000),3);assert.equal(audioHistoryPollMs(0,48000),1);
for(const rate of [-1,NaN,Infinity])assert.throws(()=>audioHistoryPollMs(rate));
const clock=new Clock(),errors:unknown[]=[];let calls=0;
const pump=new AudioHistoryPump(()=>{++calls;},error=>errors.push(error),clock);
pump.update({status:'paused',rate:3});clock.advance(100);assert.equal(calls,0);
pump.update({status:'running',rate:1,sampleRateHz:48000});for(let i=0;i<100;++i)pump.update({status:'running',rate:1,sampleRateHz:48000});assert.equal(clock.jobs.size,1);
clock.advance(40);assert.equal(calls,1);assert.equal(clock.jobs.size,1);
pump.update({status:'running',rate:3,sampleRateHz:48000});clock.advance(13);assert.equal(calls,1);clock.advance(1);assert.equal(calls,2);
pump.update({status:'paused',rate:3});clock.advance(1000);assert.equal(calls,2);assert.equal(clock.jobs.size,0);
pump.update({status:'running',rate:3,sampleRateHz:192000});clock.advance(9);assert.equal(calls,5);
pump.stop();clock.advance(50);assert.equal(calls,5);pump.update({status:'running',rate:0});clock.advance(2);assert.equal(calls,7);
pump.dispose();pump.update({status:'running',rate:1});clock.advance(100);assert.equal(calls,7);assert.equal(clock.jobs.size,0);assert.equal(errors.length,0);
const nestedClock=new Clock();let nested!:AudioHistoryPump;
nested=new AudioHistoryPump(()=>nested.update({status:'stopped',rate:1}),error=>{throw error;},nestedClock);nested.update({status:'running',rate:1});nestedClock.advance(100);assert.equal(nestedClock.jobs.size,0);
const failing=new AudioHistoryPump(()=>{throw Error('request failed');},error=>errors.push(error),clock);failing.update({status:'running',rate:0});clock.advance(100);assert.equal(errors.length,1);assert.equal(clock.jobs.size,0);
const staleClock=new Clock(),stale=new AudioHistoryPump(()=>{},error=>{throw error;},staleClock);stale.update({status:'running',rate:1});const oldCallback=[...staleClock.jobs.values()][0]!.callback;
stale.update({status:'running',rate:3});oldCallback();assert.equal(staleClock.jobs.size,1);stale.dispose();assert.equal(staleClock.jobs.size,0);
void(async()=>{
  const asyncClock=new Clock();let release!:()=>void,asyncCalls=0;
  const asyncPump=new AudioHistoryPump(()=>{++asyncCalls;return new Promise<void>(resolve=>{release=resolve;});},error=>{throw error;},asyncClock);
  asyncPump.update({status:'running',rate:0});asyncClock.advance(100);assert.equal(asyncCalls,1);assert.equal(asyncClock.jobs.size,0);
  asyncPump.update({status:'running',rate:0});assert.equal(asyncClock.jobs.size,0);release();await Promise.resolve();await Promise.resolve();assert.equal(asyncClock.jobs.size,1);
  asyncClock.advance(1);assert.equal(asyncCalls,2);asyncPump.dispose();release();await Promise.resolve();await Promise.resolve();assert.equal(asyncClock.jobs.size,0);
  let reject!:(error:Error)=>void;const late=new AudioHistoryPump(()=>new Promise<void>((_,fail)=>{reject=fail;}),error=>errors.push(error),asyncClock);
  late.update({status:'running',rate:0});asyncClock.advance(1);late.dispose();reject(Error('late failure'));await Promise.resolve();await Promise.resolve();assert.equal(errors.length,1);assert.equal(asyncClock.jobs.size,0);
  console.log('Audio history pump: PASS (ring horizon, one timer, pause/rate/resume, stop/dispose, reentrancy, async completion and failures)');
})().catch(error=>{console.error(error);process.exitCode=1;});
