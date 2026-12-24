// SPDX-License-Identifier: GPL-3.0-or-later
const fs=require('fs'),path=require('path'),{spawn,execFileSync}=require('child_process'),assert=require('assert/strict');
const {chromium}=require('@playwright/test');
const {cadenceBetween}=require('./audio-live-timing.cjs');
const root=path.resolve(__dirname,'../..'),output=process.argv[2],core=process.env.LASECSIMUL_TEST_AUDIO_SERVER;
assert(output&&core);fs.mkdirSync(output,{recursive:true});const fixture=path.join(output,'fixture');fs.mkdirSync(fixture);
fs.cpSync(path.join(root,'out'),path.join(fixture,'out'),{recursive:true,filter:file=>!file.endsWith('.map')});
fs.cpSync(path.join(root,'out-webview/electrical'),path.join(fixture,'out-webview/electrical'),{recursive:true,filter:file=>!file.endsWith('.map')});
fs.mkdirSync(path.join(fixture,'media'));for(const name of ['audio-capture.html','audio-live-worklet.js'])fs.copyFileSync(path.join(root,'media',name),path.join(fixture,'media',name));
const pumpMode=process.env.LASECSIMUL_AUDIO_PUMP_EXPERIMENT??'production';assert.ok(['production','legacy-ui'].includes(pumpMode));
const htmlFile=path.join(fixture,'media/audio-capture.html');
if(pumpMode==='legacy-ui'){
  const source=fs.readFileSync(htmlFile,'utf8'),current="setInterval(()=>api.postMessage({type:'historyRequest'}),60);api.postMessage({type:'ready'});";
  assert.equal(source.split(current).length,2);
  const previous="let nextRequest=0;setInterval(()=>{if(performance.now()<nextRequest)return;nextRequest=performance.now()+(live.enabled?10:60);api.postMessage({type:'historyRequest'});},10);api.postMessage({type:'ready'});";
  fs.writeFileSync(htmlFile,source.replace(current,previous));
  assert.equal(require('crypto').createHash('sha256').update(fs.readFileSync(htmlFile)).digest('hex'),process.env.LASECSIMUL_AUDIO_PUMP_LEGACY_HTML_SHA256,'legacy polling HTML must match the accepted previous source');
}
fs.copyFileSync(path.join(__dirname,'audio-live-timing.cjs'),path.join(fixture,'audio-live-timing.cjs'));
fs.writeFileSync(path.join(fixture,'package.json'),JSON.stringify({name:'lqemu-audio-fixture',publisher:'lqemu-test',version:'1.0.0',engines:{vscode:'^1.85.0'},activationEvents:['*'],main:'fixture.cjs'}));
const recordingExperiment=process.env.LASECSIMUL_AUDIO_RECORDING_EXPERIMENT??'production',recordingRows=recordingExperiment==='production'?4096:Number(recordingExperiment),profileOnly=process.env.LASECSIMUL_AUDIO_PROFILE_ONLY==='1';
assert.ok(['production','0','1024','4096'].includes(recordingExperiment));
const nativeProfile=process.env.LASECSIMUL_AUDIO_NATIVE_PROFILE==='1',windowMs=Number(process.env.LASECSIMUL_AUDIO_PROFILE_WINDOW_MS??650);
assert.ok(Number.isSafeInteger(windowMs)&&windowMs>=650&&windowMs<=10000);
const configuration={fixture,output,core,recordingRows,recordingOverride:recordingExperiment!=='production',pumpMode,nativeProfile};
async function activate(context){
  const fs=require('fs'),path=require('path'),vscode=require('vscode'),{spawn}=require('child_process');
  const config=CONFIG,pipe='audio-vscode-'+process.pid;
  const child=spawn(config.core,['--pipe',pipe],{windowsHide:true,stdio:['ignore','pipe','pipe']});
  child.stdout.on('data',b=>fs.appendFileSync(path.join(config.output,'core.log'),b));child.stderr.on('data',b=>fs.appendFileSync(path.join(config.output,'core.log'),b));
  const {CoreClient}=require('./out/ipc/CoreClient'),{decodeAudioHistory}=require('./out/core/audioHistoryDecoder');
  const position=require.resolve('./out/ui/panels/standaloneWebview');require.cache[position]={id:position,filename:position,loaded:true,exports:{showInAuxiliaryWindow:async()=>{}}};
  // Diagnostic fixture only: isolate recording transport/consumer cost without
  // altering the production module or using omitted recording as a product fix.
  if(config.recordingOverride){
    const flows=require('./out/visual/ElectricalHistoryFlow'),Original=flows.ElectricalHistoryFlow;
    flows.ElectricalHistoryFlow=class extends Original{constructor(id,consumer,retry,rows){
      const recording=id.startsWith('electrical-');super(id,recording&&config.recordingRows===0?{...consumer,read:async()=>undefined}:consumer,retry,recording&&config.recordingRows?config.recordingRows:rows);
    }};
  }
  if(config.pumpMode==='legacy-ui')require('./out/visual/AudioHistoryPump').AudioHistoryPump=class{update(){}stop(){}dispose(){}};
  const {ElectricalInstrumentPanel:Panel}=require('./out/ui/panels/ElectricalInstrumentPanel');
  const {sampleTime,instrumentHistory}=require('./audio-live-timing.cjs');
  const client=new CoreClient(pipe,{connectTimeoutMs:10000,requestTimeoutMs:5000});let active=true,control={status:'paused',rate:1},last=-1,processing=false;
  const historyMetrics=instrumentHistory(client);
  global.fixtureStop=async()=>{await client.stop();};
  try{
    await client.start();await client.setSimulationConfig({performanceProfiling:config.nativeProfile});
    const source=await client.addComponent('sources.wave_gen',{freqHz:40}),audio=await client.addComponent('outputs.audio_out',{frequency:48000,impedance:8}),ground=await client.addComponent('other.ground',{});
    await client.connectWire(source.instanceId,'out',audio.instanceId,'in');await client.connectWire(source.instanceId,'gnd',ground.instanceId,'pin');await client.connectWire(audio.instanceId,'gnd',ground.instanceId,'pin');
    await client.run({startPaused:true});await client.setProperty(source.instanceId,'bipolar',true);await client.setProperty(source.instanceId,'semiAmplitude',.5);
    const request=()=>{void Panel.readNativeHistory('audio',client,audio.instanceId,chunk=>({componentId:'audio',audio:decodeAudioHistory(chunk)}),()=>true,()=>{},active,control).catch(error=>fs.appendFileSync(path.join(config.output,'fixture-errors.log'),String(error)+'\n'));};
    fs.writeFileSync(path.join(config.output,'activated.json'),JSON.stringify({ready:true,version:vscode.version}));
    const timer=setInterval(async()=>{
      if(processing)return;let command;try{command=JSON.parse(fs.readFileSync(path.join(config.output,'control.json'),'utf8'));}catch{return;}
      if(command.seq<=last)return;processing=true;last=command.seq;
      try{
        if(command.action==='open'){Panel.open('audio','LQEMU áudio ao vivo','audio',request,()=>{},()=>{});Panel.updateAudioControl(control);}
        else if(command.action==='run'){await client.setSimulationConfig({realTimeRate:command.rate});await client.resume();control={status:'running',rate:command.rate};Panel.updateAudioControl(control);}
        else if(command.action==='pause'){await client.pause();control={...control,status:'paused'};Panel.updateAudioControl(control);}
        else if(command.action==='stop'){await client.stopSimulation();active=false;control={...control,status:'stopped'};Panel.updateAudioControl(control);}
        else if(command.action==='close'){await client.stop();clearInterval(timer);}
        const time=client.connected?await sampleTime(client):{};
        const metrics=command.action==='time'?await client.getPerformanceMetrics():undefined;
        const coreMetrics=metrics?Object.fromEntries(['enabled','simulatedNanoseconds','advanceLimitWaitCount','advanceLimitWaitNanoseconds','pacingSleepNanoseconds','timeSteps','eventsProcessed','settleIterations','settleNanoseconds','deviceStampNanoseconds','componentStamps','solverCalls','solverNanoseconds','acceptedTransientSteps','rejectedTransientSteps','ipc'].map(key=>[key,metrics[key]])):undefined;
        fs.writeFileSync(path.join(config.output,'status.json'),JSON.stringify({seq:last,control,time,coreMetrics,historyMetrics:historyMetrics()}));
      }catch(error){fs.writeFileSync(path.join(config.output,'status.json'),JSON.stringify({seq:last,error:String(error)}));}finally{processing=false;}
    },25);
    context.subscriptions.push({dispose(){clearInterval(timer);void client.stop();}});
  }catch(error){fs.writeFileSync(path.join(config.output,'activated.json'),JSON.stringify({error:String(error)}));await client.stop();}
}
fs.writeFileSync(path.join(fixture,'fixture.cjs'),'const CONFIG='+JSON.stringify(configuration)+';exports.activate='+activate.toString()+';exports.deactivate=async()=>{await global.fixtureStop?.();};');
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
let child,browser,seq=0;
async function command(action,rate){const id=++seq;fs.writeFileSync(path.join(output,'control.json'),JSON.stringify({seq:id,action,rate}));const until=Date.now()+15000;
  while(Date.now()<until){try{const result=JSON.parse(fs.readFileSync(path.join(output,'status.json'),'utf8'));if(result.seq===id){assert.ok(!result.error,result.error);return result;}}catch(error){if(error.code!=='ENOENT'&&!(error instanceof SyntaxError))throw error;}await delay(25);}throw Error('fixture command timeout '+action);
}
(async()=>{
  const executable=process.env.VSCODE_EXECUTABLE_PATH??path.join(root,'.vscode-test/vscode-win32-x64-archive-1.128.0/Code.exe');assert.ok(fs.existsSync(executable));
  const profile=path.join(output,'profile'),extensions=path.join(output,'extensions');fs.mkdirSync(path.join(profile,'User'),{recursive:true});fs.mkdirSync(extensions);
  fs.writeFileSync(path.join(profile,'User/settings.json'),JSON.stringify({'workbench.startupEditor':'none','chat.disableAIFeatures':true,'telemetry.telemetryLevel':'off','window.restoreWindows':'none'}));
  const port=12000+Math.floor(Math.random()*1000),env={...process.env};delete env.ELECTRON_RUN_AS_NODE;
  child=spawn(executable,[`--remote-debugging-port=${port}`,`--user-data-dir=${profile}`,`--extensions-dir=${extensions}`,`--extensionDevelopmentPath=${fixture}`,'--disable-workspace-trust','--disable-updates','--skip-welcome','--new-window',fixture],{env,windowsHide:true,stdio:['ignore','pipe','pipe']});
  child.stdout.on('data',b=>fs.appendFileSync(path.join(output,'code.stdout.log'),b));child.stderr.on('data',b=>fs.appendFileSync(path.join(output,'code.stderr.log'),b));
  const until=Date.now()+45000;while(!browser){assert.ok(Date.now()<until,'CDP timeout');try{browser=await chromium.connectOverCDP('http://127.0.0.1:'+port);}catch{await delay(250);}}
  await browser.contexts()[0].addInitScript(()=>{if(typeof window.AudioWorkletNode==='function'){const Original=window.AudioWorkletNode;window.AudioWorkletNode=class extends Original{constructor(...args){super(...args);window.liveNode=this;window.workletMessages=[];this.port.addEventListener('message',({data})=>window.workletMessages.push(data));this.port.start();}};}});
  while(!fs.existsSync(path.join(output,'activated.json'))){assert.ok(Date.now()<until,'extension activation timeout');await delay(100);}
  const activation=JSON.parse(fs.readFileSync(path.join(output,'activated.json'),'utf8'));assert.ok(activation.ready,JSON.stringify(activation));await command('open');
  let frame;while(!frame){assert.ok(Date.now()<until,'audio frame timeout');for(const page of browser.contexts().flatMap(c=>c.pages()))for(const candidate of page.frames()){try{if(await candidate.locator('#liveStart').count()){frame=candidate;break;}}catch{}}if(!frame)await delay(100);}
  await frame.locator('#liveStart').click();await frame.waitForFunction(()=>!!window.liveNode,{timeout:15000});
  await frame.evaluate(()=>{const c=window.liveNode.context,a=c.createAnalyser(),mute=c.createGain();a.fftSize=8192;a.smoothingTimeConstant=0;mute.gain.value=0;window.liveNode.connect(a);a.connect(mute);mute.connect(c.destination);window.liveAnalyser=a;});
  const cases=[];
  for(const rate of profileOnly?[]:[1,1.5,2,2.5,3,0]){
    await command('run',rate);await frame.waitForFunction(()=>window.liveNode.context.state==='running');await delay(150);const consumedBefore=await frame.evaluate(()=>window.workletMessages.filter(m=>m.type==='consumed').length);const start=await command('time'),at=performance.now();await delay(650);const end=await command('time');
    const beforeAnalysis=performance.now(),cadence=cadenceBetween(start.time,end.time);
    const measured=await frame.evaluate(()=>{const a=window.liveAnalyser,v=new Float32Array(a.frequencyBinCount);a.getFloatFrequencyData(v);let peak=1;for(let i=2;i<v.length;++i)if(v[i]>v[peak])peak=i;return{frequencyHz:peak*window.liveNode.context.sampleRate/a.fftSize,status:document.querySelector('#liveStatus').textContent,queued:Math.max(0,...window.workletMessages.filter(m=>Number.isFinite(m.queuedRows)).map(m=>m.queuedRows)),consumed:window.workletMessages.filter(m=>m.type==='consumed').length};});
    assert.ok(measured.consumed>consumedBefore&&measured.queued<=8192,JSON.stringify(measured));cases.push({rate,...cadence,achievedRateWithAnalysis:(end.time.simulatedNs-start.time.simulatedNs)/1e6/(performance.now()-at),analysisMs:performance.now()-beforeAnalysis,profileStart:{core:start.coreMetrics,history:start.historyMetrics},profileEnd:{core:end.coreMetrics,history:end.historyMetrics},...measured});console.log('LIVE_VSCODE '+JSON.stringify(cases.at(-1)));
    await command('pause');await frame.waitForFunction(()=>window.liveNode.context.state==='suspended');const clock=await frame.evaluate(()=>window.liveNode.context.currentTime);await delay(100);assert.equal(await frame.evaluate(()=>window.liveNode.context.currentTime),clock);
  }
  const cadence=[];
  for(const enabled of [false,true,false,true]){
    if(enabled){await frame.locator('#liveStart').click();await frame.waitForFunction(()=>!document.querySelector('#liveStop').disabled);}
    else{await frame.locator('#liveStop').click();await frame.waitForFunction(()=>window.liveNode.context.state==='closed');}
    for(const rate of [3,0]){await command('run',rate);await delay(250);const start=await command('time'),wall=performance.now();await delay(windowMs);const end=await command('time');
      assert.equal(start.coreMetrics.enabled,nativeProfile);assert.equal(end.coreMetrics.enabled,nativeProfile);
      cadence.push({enabled,rate,...cadenceBetween(start.time,end.time),controllerElapsedMs:performance.now()-wall,profileStart:{core:start.coreMetrics,history:start.historyMetrics},profileEnd:{core:end.coreMetrics,history:end.historyMetrics}});console.log('LIVE_CADENCE '+JSON.stringify(cadence.at(-1)));}
    await command('pause');
  }
  await command('stop');await frame.waitForFunction(()=>window.liveNode.context.state==='suspended');await frame.locator('#liveStop').click();await frame.waitForFunction(()=>window.liveNode.context.state==='closed');
  fs.writeFileSync(path.join(output,'report.json'),JSON.stringify({passed:true,vscode:activation.version,realCore:true,realWebview:true,realWorklet:true,recordingRows,recordingExperiment,pumpMode,nativeProfile,windowMs,fixtureHtmlSha256:require('crypto').createHash('sha256').update(fs.readFileSync(htmlFile)).digest('hex'),profileOnly,productionRecording:recordingExperiment==='production',cases,cadence,pauseClockFrozen:cases.length===6,closed:true},null,2)+'\n');console.log('Live audio VS Code: PASS');
})().catch(error=>{console.error(error);process.exitCode=1;}).finally(async()=>{
  try{if(fs.existsSync(path.join(output,'activated.json')))await command('close');}catch{}
  try{await browser?.close();}catch{}
  if(child&&child.exitCode===null){try{execFileSync('taskkill',['/PID',String(child.pid),'/T','/F'],{windowsHide:true,stdio:'ignore'});}catch{}}
});
