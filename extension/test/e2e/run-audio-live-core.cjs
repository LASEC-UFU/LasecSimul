// SPDX-License-Identifier: GPL-3.0-or-later
const fs=require('fs'),fsp=require('fs/promises'),path=require('path'),http=require('http'),vm=require('vm'),assert=require('assert/strict'),{spawn}=require('child_process');
const {chromium}=require('@playwright/test');
const {sampleTime,cadenceBetween}=require('./audio-live-timing.cjs');
const root=path.resolve(__dirname,'../..'),output=process.argv[2],executable=process.env.LASECSIMUL_TEST_AUDIO_SERVER;assert(output&&executable);
fs.mkdirSync(output,{recursive:true});
const {CoreClient}=require(path.join(root,'out/ipc/CoreClient.js')),{decodeAudioHistory}=require(path.join(root,'out/core/audioHistoryDecoder.js'));
const {ElectricalHistoryFlow}=require(path.join(root,'out/visual/ElectricalHistoryFlow.js')),{ElectricalHistorySubscription}=require(path.join(root,'out/visual/ElectricalHistorySubscription.js'));
const {electricalHistoryReceipt}=require(path.join(root,'out/ui/webview/electrical/historyProtocol.js'));
let base='',page,panel,receive,dispose,events,errors=[],active=true,control={status:'paused',rate:1},polls=[];
const fake={webview:{html:'',cspSource:"'self'",asWebviewUri:uri=>base+'/'+path.relative(root,uri.fsPath).replaceAll('\\','/'),onDidReceiveMessage:fn=>{receive=fn;},postMessage:async message=>{if(!events)return false;events.write('data: '+JSON.stringify(message,(_key,value)=>value instanceof ArrayBuffer?{lqArrayBuffer:Buffer.from(value).toString('base64')}:value)+'\n\n');return true;}},reveal(){},onDidDispose(fn){dispose=fn;}};
const server=http.createServer((req,res)=>{
  if(req.url==='/'){res.writeHead(200,{'Content-Type':'text/html; charset=utf-8'});res.end(fake.webview.html.replace("default-src 'none';","default-src 'none'; connect-src 'self';"));}
  else if(req.url==='/events'){events=res;res.writeHead(200,{'Content-Type':'text/event-stream','Cache-Control':'no-cache','Connection':'keep-alive'});res.flushHeaders();req.on('close',()=>{if(events===res)events=undefined;});}
  else if(req.url==='/host'&&req.method==='POST'){let text='';req.on('data',chunk=>{text+=chunk;if(text.length>4096)req.destroy();});req.on('end',()=>{try{receive(JSON.parse(text));res.writeHead(204);res.end();}catch(error){errors.push(String(error));res.writeHead(500);res.end();}});}
  else if(/^\/out-webview\/electrical\/(AudioCaptureBuffer|historyProtocol|LiveAudioMonitor|LivePcmQueue)\.js$/.test(req.url)||req.url==='/media/audio-live-worklet.js'){
    res.writeHead(200,{'Content-Type':'text/javascript'});res.end(fs.readFileSync(path.join(root,req.url.slice(1))));
  }else{res.writeHead(404);res.end();}
});
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
(async()=>{
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));base=`http://127.0.0.1:${server.address().port}`;
  const pipe='live-browser-'+process.pid,core=spawn(executable,['--pipe',pipe],{windowsHide:true,stdio:['ignore','pipe','pipe']});let coreLog='';
  core.stdout.on('data',b=>{coreLog+=b.toString();});core.stderr.on('data',b=>{coreLog+=b.toString();});
  const exited=new Promise((resolve,reject)=>{core.once('exit',resolve);core.once('error',reject);});
  const client=new CoreClient(pipe,{connectTimeoutMs:10000,requestTimeoutMs:5000});const browser=await chromium.launch({headless:true,args:['--autoplay-policy=no-user-gesture-required']});
  try{
    await client.start();
    const source=await client.addComponent('sources.wave_gen',{freqHz:40}),audio=await client.addComponent('outputs.audio_out',{frequency:48000,impedance:8}),ground=await client.addComponent('other.ground',{});
    await client.connectWire(source.instanceId,'out',audio.instanceId,'in');await client.connectWire(source.instanceId,'gnd',ground.instanceId,'pin');await client.connectWire(audio.instanceId,'gnd',ground.instanceId,'pin');
    await client.run({startPaused:true});await client.setProperty(source.instanceId,'bipolar',true);await client.setProperty(source.instanceId,'semiAmplitude',.5);
    const exported={};vm.runInNewContext(fs.readFileSync(path.join(root,'out/ui/panels/ElectricalInstrumentPanel.js'),'utf8'),{exports:exported,module:{exports:exported},console,Buffer,require:name=>{
      if(name==='vscode')return{window:{createWebviewPanel:()=>fake},ViewColumn:{Active:1},Uri:{file:fsPath=>({fsPath})}};
      if(['fs','path','crypto','os'].includes(name))return require(name);
      if(name.endsWith('ElectricalHistoryFlow'))return{ElectricalHistoryFlow};if(name.endsWith('ElectricalHistorySubscription'))return{ElectricalHistorySubscription};
      if(name.endsWith('AudioHistoryPump'))return require(path.join(root,'out/visual/AudioHistoryPump.js'));
      if(name.endsWith('AudioJournal'))return require(path.join(root,'out/audio/AudioJournal.js'));if(name.endsWith('historyProtocol'))return{electricalHistoryReceipt};
      if(name.endsWith('LiveAudioEncoder'))return require(path.join(root,'out/audio/LiveAudioEncoder.js'));
      if(name.endsWith('extensionRoot'))return{extensionRoot:()=>root};if(name.endsWith('standaloneWebview'))return{showInAuxiliaryWindow:async()=>{}};
      if(name.endsWith('scopeMirror'))return{mergeScopeHistory:()=>{throw Error('legacy history is forbidden');}};throw Error('unexpected require '+name);
    }});
    panel=exported.ElectricalInstrumentPanel;
    let reading=false;
    const request=()=>{if(reading)return;reading=true;const task=panel.readNativeHistory('live-audio',client,audio.instanceId,chunk=>({componentId:'live-audio',audio:decodeAudioHistory(chunk)}),()=>true,()=>{},active,control);polls.push(task);task.catch(error=>errors.push(String(error))).finally(()=>{reading=false;});};
    panel.open('live-audio','Áudio Core real','audio',request,()=>{},()=>{});panel.updateAudioControl(control);
    page=await browser.newPage();page.on('pageerror',error=>errors.push(String(error)));
    await page.addInitScript(()=>{
      window.sent=[];window.workletMessages=[];window.acquireVsCodeApi=()=>({postMessage:m=>{window.sent.push(m);void fetch('/host',{method:'POST',body:JSON.stringify(m)});}});
      const eventSource=new EventSource('/events');eventSource.onmessage=event=>window.postMessage(JSON.parse(event.data,(_key,value)=>value?.lqArrayBuffer?Uint8Array.from(atob(value.lqArrayBuffer),c=>c.charCodeAt(0)).buffer:value),'*');
      const Native=window.AudioWorkletNode;window.AudioWorkletNode=class extends Native{constructor(...args){super(...args);window.liveNode=this;this.port.addEventListener('message',({data})=>window.workletMessages.push(data));this.port.start();}};
    });
    await page.goto(base);await page.waitForFunction(()=>window.sent.some(m=>m.type==='ready'));await page.locator('#liveStart').click();
    await page.waitForFunction(()=>window.sent.some(m=>m.type==='audioLiveStart'));
    await page.evaluate(()=>{const context=window.liveNode.context,analyser=context.createAnalyser(),mute=context.createGain();analyser.fftSize=8192;analyser.smoothingTimeConstant=0;mute.gain.value=0;window.liveNode.connect(analyser);analyser.connect(mute);mute.connect(context.destination);window.liveAnalyser=analyser;});
    const frequency=()=>page.evaluate(()=>{const analyser=window.liveAnalyser,a=new Float32Array(analyser.frequencyBinCount);analyser.getFloatFrequencyData(a);let peak=1;for(let i=2;i<a.length;++i)if(a[i]>a[peak])peak=i;return peak*window.liveNode.context.sampleRate/analyser.fftSize;});
    const cases=[];
    for(const rate of [1,1.5,2,2.5,3,0]){
      await client.setSimulationConfig({realTimeRate:rate});control={status:'running',rate};panel.updateAudioControl(control);await client.resume();
      await page.waitForFunction(()=>window.liveNode.context.state==='running');await delay(150);
      const starvedBefore=await page.evaluate(()=>window.workletMessages.filter(m=>m.type==='starved').length),startTime=await sampleTime(client),wallStart=performance.now();await delay(650);
      const time=await sampleTime(client),cadence=cadenceBetween(startTime,time),beforeAnalysis=performance.now(),probe=await frequency(),stats=await page.evaluate(()=>({status:document.querySelector('#liveStatus').textContent,completed:window.workletMessages.filter(m=>m.type==='consumed').length,receipts:window.sent.filter(m=>m.type==='audioLiveProcessed').length}));
      assert.ok(stats.receipts>0&&stats.completed>0,JSON.stringify(stats));
      const {achievedRate}=cadence,achievedRateWithAnalysis=(time.simulatedNs-startTime.simulatedNs)/1e6/(performance.now()-wallStart),analysisMs=performance.now()-beforeAnalysis,starvedAfter=await page.evaluate(()=>window.workletMessages.filter(m=>m.type==='starved').length);
      const continuous=starvedAfter===starvedBefore;
      if(rate && continuous)assert.ok(Math.abs(probe-40*rate)<15,JSON.stringify({rate,probe,stats,time,achievedRate}));
      cases.push({rate,frequencyHz:probe,simulatedNs:time.simulatedNs,...cadence,achievedRateWithAnalysis,analysisMs,continuous,starvations:starvedAfter-starvedBefore,...stats});console.log('LIVE_CORE '+JSON.stringify(cases.at(-1)));
      await client.pause();control={status:'paused',rate};panel.updateAudioControl(control);await page.waitForFunction(()=>window.liveNode.context.state==='suspended');
      const before=await page.evaluate(()=>window.liveNode.context.currentTime);await delay(100);const after=await page.evaluate(()=>window.liveNode.context.currentTime);assert.equal(after,before,'pause must freeze the audio clock');
    }
    await client.stopSimulation();active=false;control={status:'stopped',rate:0};panel.updateAudioControl(control);
    await page.waitForFunction(()=>window.liveNode.context.state==='suspended');await page.locator('#liveStop').click();await page.waitForFunction(()=>window.liveNode.context.state==='closed');
    dispose();await Promise.allSettled(polls);assert.deepEqual(errors,[]);
    const maxQueued=await page.evaluate(()=>Math.max(0,...window.workletMessages.filter(m=>Number.isFinite(m.queuedRows)).map(m=>m.queuedRows)));
    assert.ok(maxQueued<=8192);fs.writeFileSync(path.join(output,'report.json'),JSON.stringify({passed:true,browser:browser.version(),coreExecutable:executable,sourceHz:40,cases,pauseClockFrozen:true,closed:true,maxQueued,shortWindowCadenceGatePassed:cases.filter(c=>c.rate).every(c=>c.continuous&&c.achievedRateLowerBound>=c.rate*.9),errors},null,2)+'\n');
    console.log('Live audio Core/browser: PASS (real Core, IPC, panel adapter, Webview and AudioWorklet, six rates, pause/resume/Stop)');
  }catch(error){fs.writeFileSync(path.join(output,'core.log'),coreLog);throw error;}
  finally{dispose?.();await client.stop();const code=await Promise.race([exited,delay(5000).then(()=> 'timeout')]);if(code==='timeout'){core.kill();await exited;}else assert.equal(code,0);await browser.close();}
})().catch(error=>{console.error(error);process.exitCode=1;}).finally(()=>server.close());
