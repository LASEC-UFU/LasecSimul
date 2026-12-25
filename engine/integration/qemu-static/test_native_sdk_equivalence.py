"""Compare a relocated-SDK native rebuild with the accepted ARM/Core corpus.
Existing hash-bound client binaries are replayed; no Core rebuild is implied.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import Counter
from datetime import datetime,timezone
import json
import os
from pathlib import Path
import re
import subprocess
import time
from zipfile import ZipFile
from native_packet_sdk import sha,save
from provider_resource_info import inspect
from test_context_retirement import verify


def idle_trace(raw):
    pattern=rb'(?m)^(Checked DLL client complete: checks=)([0-9]+)( guest=39 mmio=2 systick=1 idle=bounded snapshot=1 handleCleared=1 abi=32/40/176)(\r?)$'
    found=list(re.finditer(pattern,raw));assert len(found)==1 and int(found[0][2])>0
    return re.sub(pattern,lambda m:m[1]+b'<diagnostic>'+m[3]+m[4],raw),int(found[0][2])


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','parent-native','core-baseline','baseline-archive','sdk-root','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();sdk=a.sdk_root.resolve();native=json.loads(a.native.read_text(encoding='utf-8'));parent=json.loads(a.parent_native.read_text(encoding='utf-8'))
    assert native['passed'] and native['sdkRelocated'] and native['sourceUnits']==len(native['commands'])==len(native['objectHashes']) and not native['nativeObjectReuse'];verify(native);verify(parent)
    provider=Path(native['provider']).resolve();old=Path(parent['provider']).resolve();assert provider!=old
    core=json.loads(a.core_baseline.read_text(encoding='utf-8'));assert core['passed'] and core['providerSha256']==parent['providerSha256']
    with ZipFile(a.baseline_archive) as archive:
        archived_core=archive.read('reports/core.json');assert archived_core==a.core_baseline.read_bytes()
        hal=json.loads(archive.read('reports/hal.json'));assert hal['passed'] and hal['providerSha256']==parent['providerSha256'] and len(hal['cases'])==67
        hal_traces={row['name']:archive.read('logs/hal/'+row['log']) for row in hal['cases']}
    out.mkdir(parents=True,exist_ok=False);commands=[];runs=[];protected={};artifacts={}
    inputs={str(Path(__file__).resolve()):sha(__file__),str(a.native.resolve()):sha(a.native),str(a.parent_native.resolve()):sha(a.parent_native),
        str(a.core_baseline.resolve()):sha(a.core_baseline),str(a.baseline_archive.resolve()):sha(a.baseline_archive)}
    for name in ('native_packet_sdk.py','provider_resource_info.py','test_context_retirement.py'):f=Path(__file__).with_name(name).resolve();inputs[str(f)]=sha(f)
    client_source=Path(__file__).resolve().parents[2]/'tests/cpu_checked_dll_client.c';inputs[str(client_source)]=sha(client_source)
    def run(name,argv,env=None):
        started=datetime.now(timezone.utc).isoformat();wall=time.perf_counter();r=subprocess.run(list(map(str,argv)),env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=180)
        log=out/(name+'.log');log.write_bytes(r.stdout);commands.append(dict(name=name,command=list(map(str,argv)),returncode=r.returncode,startedUtc=started,
            elapsedSeconds=time.perf_counter()-wall,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands);assert r.returncode==0,(name,r.stdout.decode(errors='replace')[-3000:]);return r.stdout
    objdump=sdk/'bin/objdump.exe';inputs[str(objdump)]=sha(objdump)
    env=dict(os.environ);env['PATH']=str(sdk/'bin')+';'+env['PATH']
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    exports={};imports={}
    for name,dll in (('parent',old),('rebuilt',provider)):
        text=run('exports-'+name,[objdump,'-p',dll],env).decode(errors='replace')
        imports[name]=sorted(set(re.findall(r'DLL Name:\s*(\S+)',text)))
        assert '[Ordinal/Name Pointer] Table' in text
        section=text.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        exports[name]=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M)
    assert len(exports['parent'])==203 and exports['parent']==exports['rebuilt']
    assert imports['parent'] and imports['parent']==imports['rebuilt']
    resources={name:inspect(dll) for name,dll in (('parent',old),('rebuilt',provider))}
    assert {k:v for k,v in resources['parent'].items() if k!='path'}=={k:v for k,v in resources['rebuilt'].items() if k!='path'}
    original_resource=next(row['output'] for row in parent['commands'] if row['resource']);new_resource=next(row['output'] for row in native['commands'] if row['resource'])
    assert sha(original_resource)==sha(new_resource);protected[original_resource]=sha(original_resource);artifacts[new_resource]=sha(new_resource)
    save(out/'metadata.json',dict(passed=True,exports=exports,imports=imports,resources=resources,resourceObjectEqual=True,parentResourceSha256=sha(original_resource),rebuiltResourceSha256=sha(new_resource)))
    indexes={}
    def bind(report,file):
        file=Path(file).resolve()
        if id(report) not in indexes:indexes[id(report)]={Path(f).resolve():h for group in ('inputs','tools','protected','artifacts') for f,h in report.get(group,{}).items()}
        index=indexes[id(report)];assert file in index and sha(file)==index[file],file;protected[str(file)]=index[file]
    def replay(report,row,command,expected,kind):
        argv=list(command['command']);assert sum(Path(x).resolve()==old for x in argv if x.lower().endswith('.dll'))==1,row['name']
        for i,value in enumerate(argv):
            if Path(value).is_file():
                if Path(value).resolve()==old:argv[i]=str(provider)
                else:bind(report,value)
        current=dict(env);settings=command.get('environment',{})
        if kind=='hal':settings=dict(LASECSIMUL_LQEMU_CLOCK=row['clock'])
        current.update(settings);name=kind+'-'+row['name'];actual=run(name,argv,current);diagnostic=None
        if kind=='client' and Path(argv[0]).name=='idle-client.exe':
            actual_trace,count=idle_trace(actual);expected_trace,old_count=idle_trace(expected);assert actual_trace==expected_trace,('observable trace mismatch',name)
            diagnostic=dict(field='CHECK total includes retry/poll checks',actual=count,baseline=old_count)
        else:assert actual==expected,('trace mismatch',name)
        runs.append(dict(name=name,kind=kind,passed=True,traceEqual=True,rawTraceEqual=actual==expected,diagnostic=diagnostic,
            compiler=row.get('compiler'),epochs=row.get('epochs',0),environment=settings));save(out/'runs.json',runs)
    core_commands={row['name']:row for row in core['commands']}
    # Prove the diagnostic is not a fixed oracle on either unchanged provider.
    witness_case=next(row for row in core['runs'] if row['kind']=='client' and Path(core_commands[row['name']]['command'][0]).name=='idle-client.exe')
    witness_command=core_commands[witness_case['name']];argv=witness_command['command'];bind(core,argv[0]);bind(core,argv[2])
    expected=(a.core_baseline.parent/witness_command['log']).read_bytes();canonical,_=idle_trace(expected);witness=[]
    current=dict(env);current.update(witness_command['environment'])
    for i in range(16):
        label='parent' if i%2==0 else 'rebuilt';command=list(argv);command[1]=str(old if label=='parent' else provider)
        body=run('counter-witness-'+str(i)+'-'+label,command,current);trace,count=idle_trace(body);assert trace==canonical
        witness.append(dict(provider=label,checks=count,rawSha256=__import__('hashlib').sha256(body).hexdigest()))
    assert all(len({r['checks'] for r in witness if r['provider']==label})>1 for label in ('parent','rebuilt'))
    # Normalization is restricted to that single counter, not guest state,
    # protocol output, cleanup records or the client exit status.
    controls=[]
    defects={'guest':(b'guest=39',b'guest=38'),'mmio':(b'mmio=2',b'mmio=3'),'systick':(b'systick=1',b'systick=0'),
        'snapshot':(b'snapshot=1',b'snapshot=0'),'handle':(b'handleCleared=1',b'handleCleared=0'),
        'abi':(b'abi=32/40/176',b'abi=32/40/175'),'idle':(b'idle=bounded',b'idle=unbounded'),
        'cleanup':(b'TCG executable cache released',b'TCG executable cache leaked')}
    for name,(before,after) in defects.items():
        assert expected.count(before)==1;mutant=expected.replace(before,after)
        try:accepted=idle_trace(mutant)[0]==canonical
        except AssertionError:accepted=False
        assert not accepted,name;controls.append(dict(name=name,rejected=True))
    save(out/'counter-witness.json',dict(passed=True,observations=witness,normalizerControls=controls,normalizedField='CHECK total only',allOtherBytesEqual=True))
    for row in core['runs']:
        command=core_commands[row['name']];file=a.core_baseline.parent/command['log'];assert sha(file)==command['logSha256'];expected=file.read_bytes()
        replay(core,row,command,expected,row['kind'])
    for row in hal['cases']:
        expected=hal_traces[row['name']];assert __import__('hashlib').sha256(expected).hexdigest()==row['logSha256']
        replay(hal,row,row,expected,'hal')
    assert Counter(row['kind'] for row in runs)==dict(client=20,scheduler=12,arduino=48,hal=67)
    for group in (inputs,protected,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    verify(native);verify(parent)
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,runs=runs,provider=str(provider),providerSha256=sha(provider),
        parentProviderSha256=sha(old),exports=203,providerImportsEqual=True,resourceObjectEqual=True,clientProcesses=20,schedulerProcesses=12,arduinoProcesses=48,halProcesses=67,
        coreClientsRecompiled=False,allObservableTracesEqual=True,exactRawTraces=sum(r['rawTraceEqual'] for r in runs),
        diagnosticCases=sum(r['diagnostic'] is not None for r in runs),diagnosticWitnessProcesses=16,normalizerNegativeControls=len(controls),
        performanceGainMeasured=False,fullProductBuild=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,processes=len(runs),observableTracesEqual=True,exactRawTraces=sum(r['rawTraceEqual'] for r in runs),exports=203)))


if __name__=='__main__':main()
