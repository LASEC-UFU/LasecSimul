"""Replay shared LX6/LX7 GPIO circuits with managed firmware storage.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,subprocess,sys
from pathlib import Path
from test_service_api import ROOT,sha,save

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('core','reference','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--client',type=Path,help='Reuse an immutable already linked client after checking its complete receipt')
    a=p.parse_args();reference=json.loads(a.reference.read_text(encoding='utf-8'))
    assert reference['passed'];out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    source=ROOT/'core/test/core/mcu/CheckedXtensaGpioTest.cpp'
    header=ROOT/'core/test/core/mcu/CheckedMcuTestBoard.hpp'
    helper=Path(__file__).with_name('link_current_core_client.py')
    inputs={str(f.resolve()):sha(f) for f in (a.core,a.reference,source,header,helper,Path(__file__))}
    body=source.read_text(encoding='utf-8')
    old='auto profile=mcu::loadCheckedFirmwareFile(file);';assert body.count(old)==1
    body=body.replace(old,'file.managedMemory=true;'+old)
    old='map.bytes?std::shared_ptr<void>(map.bytes):map.owner';assert body.count(old)==1
    body=body.replace(old,'map.managed')
    fixture=out/source.name;fixture.write_bytes(body.encode('utf-8'))
    copied_header=out/header.name;copied_header.write_bytes(header.read_bytes())
    log=out/'build.log'
    if not a.client:
        command=[sys.executable,'-B',str(helper),'--core',str(a.core.resolve()),'--source',str(fixture),'--output',str(out/'client')]
        with log.open('wb') as stream:subprocess.run(command,cwd=ROOT,stdout=stream,stderr=subprocess.STDOUT,check=True,timeout=240)
    client_path=(a.client or out/'client/report.json').resolve();client=json.loads(client_path.read_text(encoding='utf-8'));inputs[str(client_path)]=sha(client_path)
    assert client['passed'] and client['currentCoreObjectGraph']
    assert sha(a.core) in client['inputs'].values()
    assert any(Path(file).name==source.name and digest==sha(fixture) for file,digest in client['inputs'].items())
    for group in ('inputs','protected','artifacts'):
        for file,digest in client[group].items():assert sha(file)==digest,file
    index={str(Path(file).resolve()):digest for group in ('inputs','protected','artifacts','external') for file,digest in reference.get(group,{}).items()}
    index[str(Path(reference['provider']).resolve())]=reference['providerSha256']
    artifacts={str(f):sha(f) for f in (fixture,copied_header,log) if f.exists()};commands=[];cases=[]
    rows=[row for row in reference['runs'] if row.get('kind')=='gpio'];assert len(rows)==48
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    for row in rows:
        assert row['passed'];old=next(c for c in reference['commands'] if c['name']==row['name'])
        command=old['command'].copy();command[0]=client['binaries']['normal']
        env['LASECSIMUL_LQEMU_IDLE_HORIZON']=row['idle']
        for file in command[1:4]:
            canonical=str(Path(file).resolve());assert canonical in index and sha(file)==index[canonical],file;inputs[canonical]=index[canonical]
        baseline=a.reference.parent/row['log'];assert sha(baseline)==row['logSha256'];inputs[str(baseline.resolve())]=sha(baseline)
        log=out/(row['name']+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=40)
        commands.append(dict(name=row['name'],command=command,returncode=r.returncode,log=str(log)));artifacts[str(log)]=sha(log);save(out/'commands.json',commands)
        assert not r.returncode,(row['name'],log)
        trace=lambda path:[line for line in path.read_text(encoding='utf-8').splitlines() if line.startswith(('GPIO TRACE ','ESP GPIO CORE '))]
        assert trace(log) and trace(log)==trace(baseline),row['name']
        cases.append(dict(name=row['name'],model=row['model'],factor=row['factor'],origin=row['origin'],baselineTraceEqual=True))
    for group in ('inputs','protected','artifacts'):
        for file,digest in client[group].items():assert sha(file)==digest,file
    for file,digest in inputs.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,cases=cases,
        functionalProcesses=48,managedMemory=True,currentCoreObjectGraph=True,baselineTracesEqual=True,
        sharedManagedMemory=True,futureTimeAccepted=False,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=48,managedMemory=True)))

if __name__=='__main__':main()
