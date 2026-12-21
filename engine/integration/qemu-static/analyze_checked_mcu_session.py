"""Audit the full Core session path, retained failures and immutable inputs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,zipfile
from collections import Counter
from fractions import Fraction
from pathlib import Path
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--history',action='append',type=Path,required=True);p.add_argument('--final',type=Path,required=True)
    p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    final=json.loads(a.final.read_text());assert final['passed'] and len(final['runs'])==76
    items={};reports=[];frozen=[];rc={};total=0
    for i,path in enumerate([*a.history,a.final]):
        r=json.loads(path.read_text());dist=Path(r['executables']['checked_mcu_session_test']['path']).parent
        manifest=json.loads((dist/'prebuild-sources.json').read_text());assert manifest==r['sourceBindings']
        members=json.loads((dist/'prebuild-source-members.json').read_text())
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            assert set(z.namelist())==set(members.values())
            for name,digest in manifest.items():assert hashlib.sha256(z.read(members[name])).hexdigest()==digest,name
        assert sha(dist/'prebuild-sources.zip')==r['sourceZipSha256']
        if path==a.final:
            for name,digest in manifest.items():assert sha(name)==digest,name
            for name,digest in r['objects'].items():assert sha(name)==digest,name
        for exe in r['executables'].values():assert sha(exe['path'])==exe['sha256']
        assert sha(r['dll'])==r['dllSha256']==final['dllSha256']
        for name,digest in r['preserved'].items():assert sha(name)==digest,name
        before=json.loads((dist/'prebuild-objects.json').read_text())
        assert r['unchangedObjects']=={name:digest for name,digest in before.items() if r['objects'].get(name)==digest}
        if i==0:assert not r['passed'] and len(r['runs'])==1
        else:assert r['passed'] and len(r['runs'])==76
        for j,run in enumerate(r['runs']):
            log=dist/f'case-{j}.log';assert sha(log)==run['logSha256']
            assert log.read_bytes().decode(errors='replace')==run['output'] and not run['timedOut']
            if i==0:
                assert run['returncode']==1 and 'removeComponent requer simulacao parada' in run['output']
            else:
                assert run['passed'] and run['returncode']==0
                if run['kind']=='mcu':
                    if run['mode']=='bad-width':assert 'unsupportedWidth=refused health=faulted closed=1 leases=retired' in run['output']
                    else:
                        edge=lambda n:run['origin']+(n*10**9+run['hz']-1)//run['hz']
                        marker=f"hz={run['hz']} origin={run['origin']} write={edge(3)} read={edge(4)} echo={edge(5)} value=1 pins=3.3V arena=absent"
                        assert marker in run['output']
                        assert 'ownerStop=1 removed=1 staleCallbacks=0 leases=retired' in run['output']
                        if path==a.final:assert 'readIrq=deferred' in run['output']
                    assert 'RCU callbacks drained and thread joined; pending=0' in run['output']
                elif run['kind']=='continuous':
                    m=re.search(r'hz=(\d+) sample=(\d+) readNs=(\d+) writeNs=(\d+) cycles=3 instructions=3 rejected=1 closed=1 accepted=([\d,]+)',run['output']);assert m
                    hz,value,read,write=map(int,m.groups()[:4]);times=list(map(int,filter(None,m[5].split(','))))
                    v=Fraction(0);last=0
                    for at in times:
                        if at>read:break
                        dt=at-last;v=(100*v+dt)/(100+dt);last=at
                    assert int(v*10**6)==value and times[-1]==write
                    if hz in rc:assert rc[hz]==value
                    rc[hz]=value
                elif run['kind']=='scheduler':
                    for marker in ('OWNER_TASK paused=1 unlocked=1 worker=1 futureError=1 timeUnchanged=1',
                                   'OWNER_TASK stopCancelsPending=1 brokenPromise=1','SETTLED_TIMER accepted=1',
                                   'SETTLED_TIMER pause=retained','SETTLED_TIMER convergenceInputBehindTimer=1','OK: Scheduler ordered events'):
                        assert marker in run['output']
                elif run['kind']=='legacy-mcu':assert 'Todos os testes de McuComponent passaram.' in run['output']
                else:assert 'RCU callbacks drained and thread joined; pending=0' in run['output']
            items[f'{i}/case-{j}.log']=log.read_bytes()
        for name in ('prebuild-sources.json','prebuild-source-members.json','prebuild-objects.json','build-0.log','build-1.log'):
            items[f'{i}/{name}']=(dist/name).read_bytes()
        items[f'{i}/report.json']=path.read_bytes()
        if (dist/'early-session.json').exists():
            early=json.loads((dist/'early-session.json').read_text());assert sha(dist/'early-session.exe')==early['sha256']
            assert early['sha256']==r['executables']['checked_mcu_session_test']['sha256'] and early['returncode']==1
            items[f'{i}/early-session.json']=(dist/'early-session.json').read_bytes();items[f'{i}/early-session.log']=(dist/'early-session.log').read_bytes()
        frozen.append(dict(path=str(dist/'prebuild-sources.zip'),sha256=r['sourceZipSha256'],distributed=False))
        reports.append(dict(path=str(path),sha256=sha(path),passed=r['passed'],runs=len(r['runs']),unchangedObjects=len(r['unchangedObjects'])));total+=len(r['runs'])
    assert len(a.history)>=2 and total==1+76*len(a.history)
    assert Counter(r['kind'] for r in final['runs'])=={'mcu':18,'continuous':14,'driver':28,'session':14,'scheduler':1,'legacy-mcu':1}
    expected={(clock,rate,'normal',16000000,0) for clock in ('legacy','rational') for rate in ('1','1.5','2','2.5','3','0')}
    expected|={(clock,'0',mode,16000000,1000 if mode=='origin' else 0) for clock in ('legacy','rational') for mode in ('origin','bad-width')}
    expected|={('rational',rate,'normal',168000000,0) for rate in ('0','3')}
    assert {(r['clock'],r['rate'],r['mode'],r['hz'],r['origin']) for r in final['runs'] if r['kind']=='mcu'}==expected
    items['analyzer.py']=Path(__file__).read_bytes();archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,value in items.items():z.writestr(name,value)
    result=dict(passed=True,finalCases=76,fullSessionCases=18,regressions=58,retainedCases=total,reports=reports,
                localFrozenInputs=frozen,independentRcSamples=rc,dllSha256=final['dllSha256'],
                archive=archive.name,archiveSha256=sha(archive),analyzerSha256=sha(__file__),
                members={name:hashlib.sha256(value).hexdigest() for name,value in items.items()},
                limitations=['Explicit C++ owned-image session API, fixed-frequency M4F and compatible 32-bit modules',
                             'No frontend/ELF loading, automatic guest-register IRQ translation, full STM32 peripheral acceptance or throughput acceptance',
                             'Native timers/one terminal runtime remain; no license or production binary promotion'])
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(dict(passed=True,finalCases=76,retainedCases=total,unchangedObjects=len(final['unchangedObjects']),archiveBytes=archive.stat().st_size)))
if __name__=='__main__':main()
