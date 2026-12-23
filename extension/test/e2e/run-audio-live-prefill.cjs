// SPDX-License-Identifier: GPL-3.0-or-later
const fs=require('fs'),path=require('path'),http=require('http'),assert=require('assert/strict');
const {chromium}=require('@playwright/test');
const root=path.resolve(__dirname,'../..'),output=process.argv[2];assert(output);fs.mkdirSync(output,{recursive:true});
const source=fs.readFileSync(path.join(root,'media/audio-live-worklet.js'),'utf8');
const oldTarget='this.rate===0?1:Math.min(6144,Math.max(1,Math.ceil(this.queue.inputRate*Math.max(1,this.rate)*.04)))';
assert.equal(source.split('this.queue.warmupRows(this.rate)').length,2);
const negative=source.replace('this.queue.warmupRows(this.rate)',oldTarget);
const server=http.createServer((req,res)=>{
  if(req.url==='/'){res.writeHead(200,{'Content-Type':'text/html'});res.end('<!doctype html><title>Live prefill regression</title>');}
  else if(req.url==='/worklet.js'||req.url==='/negative-worklet.js'){res.writeHead(200,{'Content-Type':'text/javascript'});res.end(req.url==='/worklet.js'?source:negative);}
  else if(req.url==='/out-webview/electrical/LivePcmQueue.js'){res.writeHead(200,{'Content-Type':'text/javascript'});res.end(fs.readFileSync(path.join(root,'out-webview/electrical/LivePcmQueue.js')));}
  else{res.writeHead(404);res.end();}
});
(async()=>{
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));const browser=await chromium.launch({headless:true,args:['--autoplay-policy=no-user-gesture-required']});
  try{
    const page=await browser.newPage();await page.goto(`http://127.0.0.1:${server.address().port}`);const cases=[];
    for(const negativeControl of [true,false])for(const rewarm of [false,true]){
      const result=await page.evaluate(async({negativeControl,rewarm})=>{
        const context=new AudioContext(),messages=[];let node;
        const wait=async predicate=>{const until=performance.now()+2000;while(!predicate()){if(performance.now()>until)throw Error('Worklet message timeout '+JSON.stringify(messages));await new Promise(resolve=>setTimeout(resolve,5));}};
        try{
          await context.audioWorklet.addModule(negativeControl?'/negative-worklet.js':'/worklet.js');
          node=new AudioWorkletNode(context,'lasec-live-audio');const mute=context.createGain();mute.gain.value=0;node.connect(mute);mute.connect(context.destination);
          node.port.onmessage=event=>messages.push(event.data);await context.resume();let id=0;
          const control=running=>node.port.postMessage({type:'control',running,rate:3});
          const push=async count=>{const packet=++id;node.port.postMessage({type:'pcm',epoch:'prefill',id:packet,values:new Float32Array(count).fill(.25)});await wait(()=>messages.some(m=>m.id===packet&&(m.type==='accepted'||m.type==='full')));return packet;};
          node.port.postMessage({type:'reset',epoch:'prefill',sampleRateHz:48000});control(false);
          if(rewarm){await push(4096);await push(4096);control(true);await wait(()=>messages.some(m=>m.type==='starved'));control(false);}
          const before=messages.filter(m=>m.type==='consumed').length;
          await push(3000);await push(1500);const queuedBefore=messages.filter(m=>m.type==='accepted').at(-1).queuedRows;
          const pending=await push(4096),initiallyFull=messages.some(m=>m.type==='full'&&m.id===pending);control(true);
          if(negativeControl)await new Promise(resolve=>setTimeout(resolve,250));
          else{
            await wait(()=>messages.filter(m=>m.type==='consumed').length>before);
            node.port.postMessage({type:'pcm',epoch:'prefill',id:pending,values:new Float32Array(4096).fill(.25)});
            await wait(()=>messages.some(m=>m.type==='accepted'&&m.id===pending));
          }
          control(false);await context.suspend();
          return{negativeControl,rewarm,queuedBefore,initiallyFull,consumedAfter:messages.filter(m=>m.type==='consumed').length-before,pendingAccepted:messages.some(m=>m.type==='accepted'&&m.id===pending),errors:messages.filter(m=>m.type==='error')};
        }finally{node?.disconnect();await context.close();}
      },{negativeControl,rewarm});
      assert.ok(result.initiallyFull);assert.ok(result.queuedBefore>=4500&&result.queuedBefore<5760);assert.deepEqual(result.errors,[]);
      if(negativeControl){assert.equal(result.consumedAfter,0);assert.equal(result.pendingAccepted,false);}else{assert.ok(result.consumedAfter>0);assert.equal(result.pendingAccepted,true);}
      cases.push(result);console.log('PREFILL '+JSON.stringify(result));
    }
    fs.writeFileSync(path.join(output,'report.json'),JSON.stringify({passed:true,browser:browser.version(),actualWorklet:true,negativeControl:'Restore the previous 6144-capped warmup expression; all other source bytes unchanged',cases},null,2)+'\n');
  }finally{await browser.close();}
})().catch(error=>{console.error(error);process.exitCode=1;}).finally(()=>server.close());
