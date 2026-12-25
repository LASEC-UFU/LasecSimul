// SPDX-License-Identifier: GPL-3.0-or-later
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),vm=require('node:vm'),crypto=require('node:crypto');
const {spawn}=require('node:child_process');
const repo=path.resolve(__dirname,'../../..'),extension=path.join(repo,'extension');
const {CoreClient}=require(path.join(extension,'out/ipc/CoreClient.js'));
const pair=require(path.join(repo,'scripts/fpga-runtime-pair.js'));
const assembly=JSON.parse(fs.readFileSync(process.argv[2],'utf8')),output=path.resolve(process.argv[3]);
assert(assembly.passed&&assembly.realApplicationEntrypoint);fs.mkdirSync(output);
pair.verifyPair(repo,assembly.core,assembly.vpi);
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const digest=data=>crypto.createHash('sha256').update(data).digest('hex');
const resolverFile=path.join(extension,'out/fpga/fpgaToolchain.js');
const watched=[__filename,process.argv[2],assembly.core,assembly.vpi,path.join(repo,'scripts/fpga-runtime-pair.js'),resolverFile,
  path.join(extension,'src/fpga/fpgaToolchain.ts'),path.join(extension,'out/ipc/CoreClient.js'),
  path.join(extension,'src/ipc/CoreClient.ts'),path.join(extension,'out/pathUtils.js')];
const inputs=Object.fromEntries(watched.map(file=>[path.resolve(file),digest(fs.readFileSync(file))]));
fs.mkdirSync(path.join(output,'source'));
fs.copyFileSync(__filename,path.join(output,'source',path.basename(__filename)));
const results=[];

function toolchain(project){
  const exports={};
  vm.runInNewContext(fs.readFileSync(resolverFile,'utf8'),{exports,console,process,Buffer,require:name=>{
    if(name==='vscode')return{workspace:{getConfiguration:()=>({get:(_key,fallback)=>fallback})}};
    if(name==='../state')return{state:{extensionContext:{extensionPath:assembly.extensionRoot},currentProjectFilePath:project}};
    if(name==='../pathUtils')return require(path.join(extension,'out/pathUtils.js'));
    return require(name);
  }},{filename:resolverFile});
  const resolved=exports.resolveFpgaToolchainConfig();assert.equal(path.resolve(resolved.vpiModulePath),path.resolve(assembly.vpi));return resolved;
}

async function scenario(rate){
  const name=String(rate),directory=path.join(output,name);fs.mkdirSync(directory);
  const source=path.join(directory,'paired.vhd');
  fs.writeFileSync(source,'library ieee; use ieee.std_logic_1164.all; entity paired is port(a: in std_logic; y: out std_logic); end; architecture test of paired is begin y <= a; end;\n');
  const cfg=toolchain(path.join(directory,'probe.lsproj'));
  const pipe='fpga-pair-'+process.pid+'-'+name;
  const core=spawn(assembly.core,['--pipe',pipe],{windowsHide:true,stdio:['ignore','pipe','pipe']});
  let logs='';core.stdout.on('data',data=>logs+=data);core.stderr.on('data',data=>logs+=data);
  const exited=new Promise(resolve=>core.once('exit',resolve));
  const client=new CoreClient(pipe,{connectTimeoutMs:10000,requestTimeoutMs:10000});
  try{
    await client.start();
    const analyzed=await client.analyzeFpga({...cfg,sources:[source],topEntity:'paired',standard:'08'});
    assert.deepEqual(analyzed.ports.map(p=>p.name),['a','y']);
    const fpga=await client.addComponent('digital.generic_fpga',{},[],'',[],{...cfg,sources:[source],top:'paired',standard:'08',ports:analyzed.ports});
    const clock=await client.addComponent('sources.clock',{freqHz:50,voltage:3.3,alwaysOn:true});
    const ground=await client.addComponent('sources.rail',{voltage:0});
    const audio=await client.addComponent('outputs.audio_out',{frequency:48000,impedance:1000000});
    await client.connectWire(clock.instanceId,'out',fpga.instanceId,'a');
    await client.connectWire(fpga.instanceId,'y',audio.instanceId,'in');
    await client.connectWire(ground.instanceId,'out',audio.instanceId,'gnd');
    await client.setSimulationConfig({maximumStepNs:100000,initialStepNs:100000,adaptiveTimeStep:false,targetStepUs:0,realTimeRate:rate==='switch'?1:rate});
    await client.runFpga(fpga.instanceId);await client.run({startPaused:true});
    const fast=await client.subscribeInstrumentHistory(audio.instanceId,'pair-fast'),slow=await client.subscribeInstrumentHistory(audio.instanceId,'pair-slow');
    await client.resume();
    let changed=false,peek;const deadline=Date.now()+15000;
    do{
      assert(Date.now()<deadline,'audio ring did not reach retention');
      peek=await client.readInstrumentHistory(fast,{sinceSeq:0,maxRows:1});
      if(rate==='switch'&&!changed&&peek.ready&&peek.availableToSeq>=2400){await client.setSimulationConfig({realTimeRate:3});changed=true;}
      if(!peek.ready||peek.availableToSeq<8191)await delay(3);
    }while(!peek.ready||peek.availableToSeq<8191);
    const captures=[{id:fast,cursor:0,parts:[]},{id:slow,cursor:0,parts:[]}];
    async function read(capture){
      const page=await client.readInstrumentHistory(capture.id,{generation:capture.generation,sinceSeq:capture.cursor,maxRows:4096});
      assert(page.ready&&page.lost===0&&page.fromSeq===capture.cursor&&page.sampleRateHz===48000);
      capture.generation=page.generation;const count=page.toSeq-page.fromSeq;assert.equal(page.state.length,12+16*count);
      for(let i=0;i<count;++i){const index=BigInt(page.fromSeq+i);assert.equal(page.state.readBigUInt64LE(12+16*i),(index*1000000000n+47999n)/48000n);assert(Number.isFinite(page.state.readDoubleLE(20+16*i)));}
      capture.parts.push(page.state.subarray(12));capture.cursor=page.toSeq;
      assert(await client.acknowledgeInstrumentHistory(capture.id,page.generation,page.toSeq));return page;
    }
    const held=peek.availableToSeq;
    const first=await read(captures[0]);assert.equal(first.toSeq,4096);
    await delay(15);const retained=await client.readInstrumentHistory(slow,{sinceSeq:0,maxRows:1});assert.equal(retained.availableToSeq,held);
    await client.pause();await read(captures[1]);await delay(15);
    assert.equal((await client.readInstrumentHistory(slow,{sinceSeq:4096,maxRows:1})).availableToSeq,held);
    await client.resume();await delay(5);await client.stopSimulation();
    for(const capture of captures){let page;do{page=await read(capture);assert(page.closed);}while(page.more);}
    const bytes=captures.map(c=>Buffer.concat(c.parts));assert(bytes[0].equals(bytes[1]));
    const prefix=bytes[0].subarray(0,4096*16);let high=0,low=0;
    for(let i=0;i<4096;++i){const value=prefix.readDoubleLE(i*16+8);if(value>2.5)++high;if(Math.abs(value)<.1)++low;}
    assert(high>100&&low>100);if(rate==='switch')assert(changed);
    await client.unsubscribeInstrumentHistory('pair-fast');await client.unsubscribeInstrumentHistory('pair-slow');
    results.push({rate,passed:true,prefixRows:4096,prefixSha256:digest(prefix),allRows:captures[0].cursor,fastSlowEqual:true,slowReaderRetained:true,pauseRespected:true,stopClosed:true,high,low});
  }finally{
    await client.stop();await Promise.race([exited,delay(3000)]);if(core.exitCode===null)core.kill();
    fs.writeFileSync(path.join(directory,'core.log'),logs);
  }
}
(async()=>{
  for(const rate of [1,1.5,2,2.5,3,0,'switch']){await scenario(rate);fs.writeFileSync(path.join(output,'runs.json'),JSON.stringify(results,null,2)+'\n');}
  assert(results.every(r=>r.prefixSha256===results[0].prefixSha256));
  for(const [file,hash] of Object.entries(inputs))assert.equal(digest(fs.readFileSync(file)),hash,file);
  fs.writeFileSync(path.join(output,'report.json'),JSON.stringify({passed:true,inputs,rows:results,realCoreEntrypoint:true,productionResolverUsed:true,packagedLayout:true,guiTested:false,fullReleaseComplete:false},null,2)+'\n');
  console.log(JSON.stringify({passed:true,cases:results.length,commonPrefixRows:4096}));
})().catch(error=>{console.error(error);process.exitCode=1;});
