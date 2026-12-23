// SPDX-License-Identifier: GPL-3.0-or-later
const fs=require('fs'),path=require('path'),http=require('http'),assert=require('assert/strict'),crypto=require('crypto');
const {chromium}=require('@playwright/test');
const root=path.resolve(__dirname,'../..'),output=process.argv[2];assert(output);fs.mkdirSync(output,{recursive:true});
const html=fs.readFileSync(path.join(root,'media/audio-capture.html'),'utf8').replaceAll('{{CSP}}',"'self'").replaceAll('{{NONCE}}','audio-test').replaceAll('{{TITLE}}','Áudio de teste').replaceAll('{{AUDIO_MODULE}}','/out-webview/electrical/AudioCaptureBuffer.js').replaceAll('{{LIVE_MODULE}}','/out-webview/electrical/LiveAudioMonitor.js').replaceAll('{{LIVE_WORKLET}}','/media/audio-live-worklet.js');
const server=http.createServer((req,res)=>{
  if(req.url==='/'){res.writeHead(200,{'Content-Type':'text/html; charset=utf-8'});res.end(html);}
  else if(/^\/out-webview\/electrical\/(AudioCaptureBuffer|historyProtocol|LiveAudioMonitor|LivePcmQueue)\.js$/.test(req.url)||req.url==='/media/audio-live-worklet.js'){
    res.writeHead(200,{'Content-Type':'text/javascript'});res.end(fs.readFileSync(path.join(root,req.url.slice(1))));
  }else{res.writeHead(404);res.end();}
});
(async()=>{
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));const browser=await chromium.launch({headless:true,args:['--autoplay-policy=no-user-gesture-required']});
  try{
    const page=await browser.newPage(),errors=[];page.on('pageerror',e=>errors.push(String(e)));
    await page.addInitScript(()=>{window.sent=[];window.acquireVsCodeApi=()=>({postMessage:message=>window.sent.push(message)});});
    await page.goto(`http://127.0.0.1:${server.address().port}/`);await page.waitForFunction(()=>window.sent.some(m=>m.type==='ready'));
    await page.evaluate(()=>window.postMessage({type:'historyInit',captureId:'real-ui'},'*'));
    const rate=48000,total=96000,origin=9007199254740993n;let batches=0;
    for(let from=0;from<total;from+=1024){const count=Math.min(1024,total-from),batch={type:'historyBatch',captureId:'real-ui',batchId:++batches,generation:7,fromSeq:from,toSeq:from+count,reset:from===0,
      payload:{componentId:'audio',audio:{sampleRateHz:rate,timestampsNs:Array.from({length:count},(_,i)=>(origin+(BigInt(from+i)*1000000000n+47999n)/48000n).toString()),values:Array.from({length:count},(_,i)=>Math.sin(2*Math.PI*400*(from+i)/rate)*.5)}}};
      await page.evaluate(b=>window.postMessage(b,'*'),batch);
      await page.waitForFunction(id=>window.sent.some(m=>m.type==='historyProcessed'&&m.batchId===id),batches);
    }
    assert.match(await page.locator('#stats').textContent(),/96\.000 amostras/);await page.locator('#prepare').click();
    await page.waitForFunction(()=>document.querySelector('#player').readyState>=1);
    const metadata=await page.locator('#player').evaluate(p=>({duration:p.duration,rate:p.playbackRate,pitch:p.preservesPitch}));assert.equal(metadata.duration,2);assert.equal(metadata.pitch,true);
    await page.evaluate(async()=>{const context=new AudioContext({sampleRate:48000}),analyser=context.createAnalyser();analyser.fftSize=8192;analyser.smoothingTimeConstant=0;context.createMediaElementSource(document.querySelector('#player')).connect(analyser);analyser.connect(context.destination);await context.resume();window.audioProbe={context,analyser};});
    const elapsed=[],frequencies=[];
    for(const factor of [1,3]){
      await page.locator('#rate').selectOption(String(factor));
      const result=await page.locator('#player').evaluate(async p=>{p.currentTime=0;const at=performance.now();const ended=new Promise(resolve=>p.addEventListener('ended',()=>resolve(performance.now()-at),{once:true}));await p.play();await new Promise(resolve=>setTimeout(resolve,300));const {context,analyser}=window.audioProbe,values=new Float32Array(analyser.frequencyBinCount);analyser.getFloatFrequencyData(values);let peak=1;for(let i=2;i<values.length;++i)if(values[i]>values[peak])peak=i;return {elapsed:await ended,frequency:peak*context.sampleRate/analyser.fftSize};});
      elapsed.push(result.elapsed);frequencies.push(result.frequency);
    }
    assert.ok(elapsed[0]/elapsed[1]>2.3 && elapsed[0]/elapsed[1]<3.7,JSON.stringify(elapsed));
    for(const frequency of frequencies)assert.ok(Math.abs(frequency-400)<20,JSON.stringify(frequencies));
    await page.locator('#pitch').uncheck();
    const shifted=await page.locator('#player').evaluate(async p=>{p.currentTime=0;await p.play();await new Promise(resolve=>setTimeout(resolve,300));const {context,analyser}=window.audioProbe,values=new Float32Array(analyser.frequencyBinCount);analyser.getFloatFrequencyData(values);let peak=1;for(let i=2;i<values.length;++i)if(values[i]>values[peak])peak=i;p.pause();return peak*context.sampleRate/analyser.fftSize;});
    assert.ok(Math.abs(shifted-1200)<20,String(shifted));
    await page.locator('#export').click();await page.waitForFunction(()=>window.sent.some(m=>m.type==='exportAudio'));
    const base64=await page.evaluate(()=>window.sent.find(m=>m.type==='exportAudio').base64),wav=Buffer.from(base64,'base64');
    assert.equal(wav.length,56+total*4);assert.equal(wav.readUInt32LE(24),48000);assert.equal(wav.readUInt32LE(44),total);
    for(let i=0;i<total;++i)assert.ok(Math.abs(wav.readFloatLE(56+4*i)-Math.sin(2*Math.PI*400*i/rate)*.5)<3e-8);
    await page.locator('#diskStart').click();assert.ok(await page.evaluate(()=>window.sent.some(m=>m.type==='startAudioDisk')));
    await page.evaluate(()=>window.postMessage({type:'audioDiskStatus',statusId:1,active:true,path:'capture.lqaudio',rows:17000000,epochs:1,bytes:272000000},'*'));
    await page.waitForFunction(()=>document.querySelector('#diskStart').disabled);
    assert.match(await page.locator('#stats').textContent(),/96\.000 amostras/,'disk mode must not discard a previous memory recording');
    assert.match(await page.locator('#diskStatus').textContent(),/17000000 amostras/);
    assert.ok(await page.evaluate(()=>window.sent.some(m=>m.type==='audioDiskStatusSeen'&&m.statusId===1)));
    await page.locator('#diskExport').click();assert.ok(await page.evaluate(()=>window.sent.some(m=>m.type==='exportAudioDisk'&&m.value===1)));
    await page.locator('#diskStop').click();assert.ok(await page.evaluate(()=>window.sent.some(m=>m.type==='stopAudioDisk')));
    await page.evaluate(()=>window.postMessage({type:'audioDiskStatus',active:false,path:'capture.lqaudio',rows:17000000,epochs:1,bytes:272000000},'*'));
    await page.evaluate(()=>window.postMessage({type:'historyInit',captureId:'next-ui'},'*'));
    const next={type:'historyBatch',captureId:'next-ui',batchId:1,generation:8,fromSeq:0,toSeq:1,reset:true,payload:{componentId:'audio',audio:{sampleRateHz:48000,timestampsNs:['0'],values:[.25]}}};
    await page.evaluate(b=>window.postMessage(b,'*'),next);await page.waitForTimeout(50);
    assert.equal(await page.evaluate(()=>window.sent.filter(m=>m.type==='historyProcessed'&&m.captureId==='next-ui').length),0);
    assert.match(await page.locator('#stats').textContent(),/96\.000 amostras/);
    await page.locator('#discard').click();await page.evaluate(b=>window.postMessage(b,'*'),next);
    await page.waitForFunction(()=>window.sent.some(m=>m.type==='historyProcessed'&&m.captureId==='next-ui'));
    assert.match(await page.locator('#stats').textContent(),/^1 amostras/);assert.deepEqual(errors,[]);
    fs.writeFileSync(path.join(output,'report.json'),JSON.stringify({passed:true,browser:browser.version(),rows:total,batches,rate,metadata,playbackWallMs:elapsed,pitchPreservedHz:frequencies,pitchShiftedHz:shifted,wavSha256:crypto.createHash('sha256').update(wav).digest('hex'),exactWavValues:true,newExecutionHeld:true,explicitDiscard:true,diskControls:true,memoryPreservedInDiskMode:true,errors},null,2)+'\n');
    console.log('Audio browser: PASS (actual HTML/modules, 96k samples, WAV decode, 1x/3x playback, receipts and retained previous execution)');
  }finally{await browser.close();}
})().catch(error=>{console.error(error);process.exitCode=1;}).finally(()=>server.close());
