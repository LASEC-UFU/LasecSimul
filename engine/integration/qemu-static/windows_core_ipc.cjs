// SPDX-License-Identifier: GPL-3.0-or-later
// Public newline-JSON protocol against the official executable, without a test server.
const assert=require('node:assert/strict'),net=require('node:net'),{spawn}=require('node:child_process');
const executable=process.argv[2],pipe=`lasecsimul-portability-${process.pid}`;
const server=spawn(executable,['--pipe',pipe,'--resource-profile','shared-host'],{windowsHide:true,stdio:['ignore','pipe','pipe']});
let output='',exitCode;server.stdout.on('data',b=>output+=b);server.stderr.on('data',b=>output+=b);
const exited=new Promise((resolve,reject)=>{server.once('exit',code=>{exitCode=code;resolve(code);});server.once('error',reject);});
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));let socket,id=0,buffer='',pending=new Map();
function request(type,payload={}){return new Promise((resolve,reject)=>{
  const key=String(++id),timeout=setTimeout(()=>{pending.delete(key);reject(new Error(`timeout ${type}`));},10000);
  pending.set(key,r=>{clearTimeout(timeout);r.ok?resolve(r.payload):reject(new Error(`${type}: ${JSON.stringify(r)}`));});
  socket.write(JSON.stringify({id:key,type,payload,protocolVersion:2})+'\n');
});}
(async()=>{try{
  for(let tries=0;tries<200;++tries){
    try{socket=await new Promise((resolve,reject)=>{const s=net.createConnection(`\\\\.\\pipe\\${pipe}`);s.once('connect',()=>resolve(s));s.once('error',reject);});break;}
    catch(error){assert.equal(exitCode,undefined,output);if(tries===199)throw error;await delay(50);}
  }
  socket.setEncoding('utf8');socket.on('data',part=>{buffer+=part;for(;;){const end=buffer.indexOf('\n');if(end<0)break;
    const row=JSON.parse(buffer.slice(0,end));buffer=buffer.slice(end+1);if(row.id && pending.has(row.id)){pending.get(row.id)(row);pending.delete(row.id);}}});
  assert.equal((await request('hello',{clientVersion:'portability-test'})).protocolVersion,2);
  const pins=names=>names.map(id=>({id,x:0,y:0}));
  const scope=await request('addComponent',{typeId:'meters.oscope',properties:{},pins:pins(['ch1','ch2','ch3','ch4','G'])});
  const rail=await request('addComponent',{typeId:'sources.rail',properties:{voltage:3.3},pins:pins(['out'])});
  const ground=await request('addComponent',{typeId:'other.ground',properties:{},pins:pins(['pin'])});
  const connect=(a,pa,b,pb)=>request('connectWire',{from:{componentId:a.instanceId,pinId:pa},to:{componentId:b.instanceId,pinId:pb}});
  await connect(scope,'G',ground,'pin');await connect(rail,'out',scope,'ch1');
  let expectedNs=0;
  for(const factor of [1,1.5,2,2.5,3,5,0]){
    await request('setSimulationConfig',{realTimeRate:factor,maximumStepNs:5000,initialStepNs:5000,adaptiveTimeStep:false});
    await request('step',{deltaNs:5000});expectedNs+=5000;
    const voltage=(await request('getNodeVoltage',{instanceId:scope.instanceId,pinId:'ch1'})).voltage;
    assert.ok(Math.abs(voltage-3.3)<1e-6,`voltage ${voltage}`);
    assert.equal((await request('getSimulationTime')).simulatedNs,expectedNs);
  }
  await request('shutdown');assert.equal(await exited,0,output);
  console.log('WINDOWS OFFICIAL CORE IPC protocol=2 circuit=3.3V factors=7 steps=35000ns shutdown=clean');
}finally{socket?.destroy();if(exitCode===undefined)server.kill();}})().catch(error=>{console.error(error,output);process.exitCode=1;});
