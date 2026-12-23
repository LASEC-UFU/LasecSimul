"""Exercise canonical audio creation, native pages and ACK through real Core IPC.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,ctypes,json,math,msvcrt,struct,subprocess,time,uuid
from pathlib import Path
from test_service_api import ROOT,sha,save
def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--server',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    manifest=ROOT/'devices/simulide-complex/audio_out.lsdevice';dll=manifest.parent/'build/win-x64/device.dll'
    inputs={str(f.resolve()):sha(f) for f in (a.server,manifest,dll,Path(__file__).resolve())};save(out/'inputs.json',inputs)
    library=out/'library.json';save(library,dict(schemaVersion=1,devices=[dict(typeId='outputs.audio_out',manifest=str(manifest))]))
    pipe='audio-ipc-'+uuid.uuid4().hex;commands=[];stream=None;process=None
    with (out/'server.log').open('wb') as log:
        try:
            process=subprocess.Popen([str(a.server),'--pipe',pipe],cwd=ROOT,stdout=log,stderr=subprocess.STDOUT)
            deadline=time.monotonic()+10
            while stream is None:
                try:stream=open('\\\\.\\pipe\\'+pipe,'r+b',buffering=0)
                except OSError:
                    assert process.poll() is None,'server exited before pipe connection';assert time.monotonic()<deadline,'pipe timeout';time.sleep(.01)
            handle=ctypes.c_void_p(msvcrt.get_osfhandle(stream.fileno()));pending=b''
            def request(kind,payload=None,expected=True):
                nonlocal pending
                identity=str(len(commands)+1);msg=dict(id=identity,type=kind,payload=payload or {},protocolVersion=2)
                commands.append(msg);save(out/'commands.json',commands);data=(json.dumps(msg)+'\n').encode();written=0
                while written<len(data):written+=stream.write(data[written:])
                until=time.monotonic()+15
                while True:
                    while b'\n' not in pending:
                        available=ctypes.c_ulong()
                        assert ctypes.windll.kernel32.PeekNamedPipe(handle,None,0,None,ctypes.byref(available),None),'pipe disconnected'
                        if available.value:pending+=stream.read(min(65536,available.value))
                        else:
                            assert time.monotonic()<until,('response timeout',kind)
                            time.sleep(.001)
                    line,pending=pending.split(b'\n',1);r=json.loads(line)
                    if r.get('id')!=identity:continue
                    assert bool(r.get('ok'))==expected,(kind,r)
                    return r.get('payload',{}) if expected else r
            request('hello',dict(clientVersion='0.1.0'))
            schemas=request('getPropertySchemas')
            assert schemas['pinIdsByTypeId']['outputs.audio_out']==['in','gnd']
            assert schemas['readoutFormatByTypeId']['outputs.audio_out']['channels']==1
            request('loadDeviceLibrary',dict(path=str(library)))
            schemas=request('getPropertySchemas');assert schemas['readoutFormatByTypeId']['outputs.audio_out']['kind']=='channelHistory'
            def add(kind,properties=None,pins=None):
                body=dict(typeId=kind,properties=properties or {})
                if pins:body['pins']=[dict(id=x) for x in pins]
                return request('addComponent',body)['instanceId']
            source=add('sources.dc_voltage',dict(voltage=2.0),['p1','p2']);resistor=add('passive.resistor',dict(resistance=8.0));ground=add('other.ground')
            audio=add('outputs.audio_out',dict(frequency=48000.0,impedance=8.0))
            def wire(c,p,d,q):request('connectWire',dict(**{'from':dict(componentId=c,pinId=p),'to':dict(componentId=d,pinId=q)}))
            wire(source,'p1',resistor,'p1');wire(resistor,'p2',audio,'in');wire(source,'p2',ground,'pin');wire(audio,'gnd',ground,'pin')
            request('setSimulationConfig',dict(realTimeRate=0));lease=request('subscribeInstrumentHistory',dict(instanceId=audio,captureKey='audio-ipc'))['subscriptionId']
            request('start',dict(startPaused=True));request('resume')
            def read(cursor=0,generation=None):
                body=dict(subscriptionId=lease,sinceSeq=cursor,maxRows=512)
                if generation is not None:body['generation']=generation
                return request('readInstrumentHistory',body)
            until=time.monotonic()+10
            while True:
                page=read()
                if page.get('ready') and page['availableToSeq']>=8190:break
                assert time.monotonic()<until,'audio did not reach retention fence';time.sleep(.01)
            assert page['channels']==1 and page['sampleRateHz']==48000 and page['kind']=='channelHistory' and not page['lost']
            generation=page['generation'];available=page['availableToSeq'];last=page['latestNs'];time.sleep(.02);again=read(0,generation)
            assert again['availableToSeq']==available and again['latestNs']==last and again['stateHex']==page['stateHex'],'read released retention'
            assert not request('acknowledgeInstrumentHistory',dict(subscriptionId=lease,generation=generation,toSeq=available))['accepted'],'undelivered ACK accepted'
            request('setSimulationConfig',dict(realTimeRate=3));time.sleep(.02);assert read(0,generation)['availableToSeq']==available
            request('pause')
            rejected=request('setProperty',dict(instanceId=audio,name='frequency',value=44100.0),False)
            assert 'pare a captura antes de reconfigurar o audio' in rejected.get('error',''),rejected
            cursor=0;pages=0
            def consume(p):
                nonlocal cursor,pages
                assert p['ready'] and p['generation']==generation and p['fromSeq']==cursor and not p['lost'] and p['sampleRateHz']==48000
                raw=bytes.fromhex(p['stateHex']);count=struct.unpack_from('<I',raw,8)[0];assert count==p['toSeq']-cursor and len(raw)==12+count*16
                for n in range(count):
                    ns,v=struct.unpack_from('<Qd',raw,12+n*16);index=cursor+n
                    assert ns==(index*1000000000+47999)//48000 and math.isfinite(v) and abs(v-1)<1e-6,(index,ns,v)
                cursor=p['toSeq'];pages+=1
            while cursor<again['sealedToSeq']:consume(read(cursor,generation))
            request('stop')
            final=read(cursor,generation);assert final['closed']
            while True:
                consume(final)
                if cursor==final['availableToSeq']:break
                final=read(cursor,generation)
            assert cursor>=8190
            assert request('acknowledgeInstrumentHistory',dict(subscriptionId=lease,generation=generation,toSeq=cursor))['accepted']
            assert request('acknowledgeInstrumentHistory',dict(subscriptionId=lease,generation=generation,toSeq=cursor))['accepted']
            assert not request('acknowledgeInstrumentHistory',dict(subscriptionId=lease,generation=generation+1,toSeq=cursor))['accepted']
            assert request('unsubscribeInstrumentHistory',dict(subscriptionId=lease))['removed']
            request('shutdown');process.wait(timeout=10);assert process.returncode==0
            for f,h in inputs.items():assert sha(f)==h,f
            save(out/'report.json',dict(passed=True,inputs=inputs,rows=cursor,pages=pages,pluginFactory='native-Core',backpressure=True,readIsNotAck=True,rateChangesDoNotRelease=True))
            print('Audio IPC passed: '+str(out))
        finally:
            if stream:stream.close()
            if process and process.poll() is None:process.terminate();process.wait(timeout=10)
if __name__=='__main__':main()
