// SPDX-License-Identifier: GPL-3.0-or-later
// Sequential, real-main cadence probe. No browser, audio device or MCU workload.
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),vm=require('node:vm'),crypto=require('node:crypto');
const {spawn}=require('node:child_process');
const {sampleTime,cadenceBetween}=require('./audio-live-timing.cjs');
const repo=path.resolve(__dirname,'../../..'),extension=path.join(repo,'extension');
const {CoreClient}=require(path.join(extension,'out/ipc/CoreClient.js'));
const pair=require(path.join(repo,'scripts/fpga-runtime-pair.js'));
const profiling=process.argv.includes('--profile');
const productionPoll=process.argv.includes('--production-poll');
const directAudio=process.argv.includes('--direct-audio');
const soak=process.argv.includes('--soak');
const soakSeconds=Number(process.argv.find(arg=>arg.startsWith('--soak-seconds='))?.split('=')[1]??120);
assert(Number.isInteger(soakSeconds)&&soakSeconds>=10&&soakSeconds<=3600&&soakSeconds%2===0);
const warmupMs=soak?5000:500,windowMs=soak?2000:1000,windowCount=soak?soakSeconds/2:3;
const monitorFile=path.join(repo,'engine/integration/qemu-static/monitor_simulation_processes.py');
const monitorPython=path.join(repo,'build/qemu/windows/python/bin/python.exe');
const pumpFile=path.join(extension,'out/visual/AudioHistoryPump.js');
const {audioHistoryPollMs}=require(pumpFile);
const assemblyFile=path.resolve(process.argv[2]),assembly=JSON.parse(fs.readFileSync(assemblyFile,'utf8')),output=path.resolve(process.argv[3]);
assert(assembly.passed&&assembly.realApplicationEntrypoint);fs.mkdirSync(output);
const pairSourceRoot=assembly.sourceRoot?path.resolve(assembly.sourceRoot):repo;
pair.verifyPair(pairSourceRoot,assembly.core,assembly.vpi);
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms)),digest=data=>crypto.createHash('sha256').update(data).digest('hex');
const resolverFile=path.join(extension,'out/fpga/fpgaToolchain.js');
const watched=[__filename,require.resolve('./audio-live-timing.cjs'),assemblyFile,assembly.core,assembly.vpi,require.resolve(path.join(repo,'scripts/fpga-runtime-pair.js')),resolverFile,pumpFile,path.join(extension,'src/visual/AudioHistoryPump.ts'),path.join(extension,'out/ipc/CoreClient.js'),path.join(extension,'out/pathUtils.js'),...pair.SOURCES.map(file=>path.join(pairSourceRoot,file))];
if(soak)watched.push(monitorFile,monitorPython);
const inputs=Object.fromEntries(watched.map(file=>[file,digest(fs.readFileSync(file))]));
fs.mkdirSync(path.join(output,'source'));fs.copyFileSync(__filename,path.join(output,'source',path.basename(__filename)));
if(soak)fs.copyFileSync(monitorFile,path.join(output,'source',path.basename(monitorFile)));
const results=[];
function toolchain(project){
  const exports={};
  vm.runInNewContext(fs.readFileSync(resolverFile,'utf8'),{exports,console,process,Buffer,require:name=>{
    if(name==='vscode')return{workspace:{getConfiguration:()=>({get:(_key,fallback)=>fallback})}};
    if(name==='../state')return{state:{extensionContext:{extensionPath:assembly.extensionRoot},currentProjectFilePath:project}};
    if(name==='../pathUtils')return require(path.join(extension,'out/pathUtils.js'));
    return require(name);
  }},{filename:resolverFile});
  const cfg=exports.resolveFpgaToolchainConfig();assert.equal(path.resolve(cfg.vpiModulePath),path.resolve(assembly.vpi));return cfg;
}
async function scenario(rate,audioEnabled){
  const pollMs=productionPoll?audioHistoryPollMs(rate,48000):1;
  const directory=path.join(output,(audioEnabled?'audio-':'fpga-')+rate);fs.mkdirSync(directory);
  const source=path.join(directory,'cadence.vhd');
  fs.writeFileSync(source,'library ieee; use ieee.std_logic_1164.all; entity cadence is port(a: in std_logic; y: out std_logic); end; architecture test of cadence is begin y <= a; end;\n');
  const cfg=toolchain(path.join(directory,'probe.lsproj')),pipe='fpga-cadence-'+process.pid+'-'+audioEnabled+'-'+rate;
  const core=spawn(assembly.core,['--pipe',pipe],{windowsHide:true,stdio:['ignore','pipe','pipe']});
  let logs='',pumping=false,pump,pumpError,monitor,monitorExit,monitorLogs='';
  const monitorStop=path.join(directory,'resource-stop');
  async function stopMonitor(){
    if(!monitor)return;
    const child=monitor;monitor=undefined;
    fs.writeFileSync(monitorStop,'stop\n');
    let timer;
    try{
      const code=await Promise.race([monitorExit,new Promise((_,reject)=>{timer=setTimeout(()=>reject(Error('Resource monitor did not stop')),5000);})]);
      assert.equal(code,0,monitorLogs);
    }finally{
      clearTimeout(timer);if(child.exitCode===null){child.kill();await monitorExit;}
      fs.writeFileSync(path.join(directory,'resource-monitor.log'),monitorLogs);
    }
  }
  core.stdout.on('data',data=>logs+=data);core.stderr.on('data',data=>logs+=data);
  const exited=new Promise(resolve=>core.once('exit',resolve));
  const client=new CoreClient(pipe,{connectTimeoutMs:10000,requestTimeoutMs:10000});
  try{
    await client.start();
    let fpga;
    if(!directAudio){
      const analyzed=await client.analyzeFpga({...cfg,sources:[source],topEntity:'cadence',standard:'08'});
      fpga=await client.addComponent('digital.generic_fpga',{},[],'',[],{...cfg,sources:[source],top:'cadence',standard:'08',ports:analyzed.ports});
    }
    const clock=await client.addComponent('sources.clock',{freqHz:50,voltage:3.3,alwaysOn:true});
    if(fpga)await client.connectWire(clock.instanceId,'out',fpga.instanceId,'a');
    let audio;
    if(audioEnabled){
      const ground=await client.addComponent('sources.rail',{voltage:0});
      audio=await client.addComponent('outputs.audio_out',{frequency:48000,impedance:1000000});
      await client.connectWire(fpga?fpga.instanceId:clock.instanceId,fpga?'y':'out',audio.instanceId,'in');
      await client.connectWire(ground.instanceId,'out',audio.instanceId,'gnd');
    }
    await client.setSimulationConfig({maximumStepNs:100000,initialStepNs:100000,adaptiveTimeStep:false,targetStepUs:0,realTimeRate:rate,performanceProfiling:profiling});
    if(fpga)await client.runFpga(fpga.instanceId);await client.run({startPaused:true});
    const id=audioEnabled?await client.subscribeInstrumentHistory(audio.instanceId,'cadence'):undefined;
    let cursor=0,generation,reads=0,empty=0,maxUnread=0,high=0,low=0;
    const hash=crypto.createHash('sha256');
    async function read(){
      const page=await client.readInstrumentHistory(id,{generation,sinceSeq:cursor,maxRows:4096});++reads;
      if(!page.ready)return false;
      assert.equal(page.lost,0);assert.equal(page.fromSeq,cursor);assert.equal(page.sampleRateHz,48000);
      assert.equal(page.state.length,12+16*(page.toSeq-page.fromSeq));
      maxUnread=Math.max(maxUnread,page.availableToSeq-page.toSeq);
      if(generation!==undefined)assert.equal(page.generation,generation);generation=page.generation;
      for(let i=0;i<page.toSeq-page.fromSeq;++i){
        assert.equal(page.state.readBigUInt64LE(12+16*i),(BigInt(cursor+i)*1000000000n+47999n)/48000n);
        const voltage=page.state.readDoubleLE(20+16*i);assert(Number.isFinite(voltage));
        if(voltage>2.5)++high;if(Math.abs(voltage)<.1)++low;
      }
      hash.update(page.state.subarray(12));const count=page.toSeq-cursor;cursor=page.toSeq;
      assert(await client.acknowledgeInstrumentHistory(id,generation,cursor));
      if(!count)++empty;return page.more;
    }
    if(audioEnabled){pumping=true;pump=(async()=>{while(pumping){if(!await read())await delay(pollMs);}})().catch(error=>{pumpError=error;pumping=false;});}
    if(soak){
      monitor=spawn(monitorPython,['-B',monitorFile,'--pid',String(core.pid),'--output',path.join(directory,'resources'),'--stop-file',monitorStop,'--max-seconds',String(soakSeconds+60)],{windowsHide:true,stdio:['ignore','pipe','pipe']});
      monitor.stdout.on('data',data=>monitorLogs+=data);monitor.stderr.on('data',data=>monitorLogs+=data);
      monitorExit=new Promise(resolve=>monitor.once('exit',resolve));
      const deadline=Date.now()+10000;
      while(!fs.existsSync(path.join(directory,'resources/ready'))){assert(monitor.exitCode===null&&Date.now()<deadline,monitorLogs||'Resource monitor startup failed');await delay(10);}
    }
    await client.resume();await delay(warmupMs);
    if(profiling)await client.resetPerformanceMetrics();
    const windows=[];let start=await sampleTime(client);
    for(let i=0;i<windowCount;++i){
      await delay(windowMs);if(pumpError)throw pumpError;const end=await sampleTime(client);windows.push(cadenceBetween(start,end));start=end;
      if(soak&&(i+1)%10===0)console.log(JSON.stringify({rate,audioEnabled,completedWindows:i+1,lastRate:windows.at(-1).achievedRate,rows:cursor}));
    }
    const metrics=profiling?await client.getPerformanceMetrics():null;
    if(soak)await stopMonitor();
    pumping=false;if(pump)await pump;if(pumpError)throw pumpError;
    await client.pause();await client.stopSimulation();
    if(audioEnabled){while(await read()){}assert(high>100&&low>100);await client.unsubscribeInstrumentHistory('cadence');}
    const resources=soak?JSON.parse(fs.readFileSync(path.join(directory,'resources/report.json'),'utf8')):null;
    if(resources){
      assert(resources.passed&&resources.samples.length>=windowCount);assert(resources.samples.every(sample=>sample.processes.some(p=>p.role==='core')&&sample.processes.some(p=>p.role==='ghdl')));
      const journal=fs.readFileSync(path.join(directory,'resources/samples.jsonl'),'utf8').trim().split('\n').map(line=>JSON.parse(line));
      assert.deepEqual(journal,resources.samples);
    }
    const row={rate,audioEnabled,directAudio,pollMs,productionPoll,profiling,metrics,soak,resourcesFile:resources?'resources/report.json':null,passed:true,warmupMs,windows,rows:cursor,reads,empty,maxUnread,high,low,audioSha256:audioEnabled?hash.digest('hex'):null};
    results.push(row);console.log(JSON.stringify({rate,audioEnabled,rates:windows.map(w=>w.achievedRate),rows:cursor}));
  }finally{
    try{if(monitor)await stopMonitor();}
    finally{
      pumping=false;if(pump)await pump;
      try{await client.stop();}
      finally{
        await Promise.race([exited,delay(3000)]);if(core.exitCode===null){core.kill();await exited;}
        fs.writeFileSync(path.join(directory,'core.log'),logs);
      }
    }
  }
}
(async()=>{
  for(const rate of (process.argv.includes('--free-only')?[0]:soak?[3,0]:[1,1.5,2,2.5,3,0]))for(const audio of (directAudio||soak?[true]:[false,true])){
    await scenario(rate,audio);fs.writeFileSync(path.join(output,'runs.json'),JSON.stringify(results,null,2)+'\n');
  }
  for(const [file,hash] of Object.entries(inputs))assert.equal(digest(fs.readFileSync(file)),hash,file);
  fs.writeFileSync(path.join(output,'report.json'),JSON.stringify({passed:true,inputs,results,realCoreEntrypoint:true,productionVpiResolver:true,guiTested:false,fullSystemAcceptance:false},null,2)+'\n');
})().catch(error=>{console.error(error);process.exitCode=1;});
