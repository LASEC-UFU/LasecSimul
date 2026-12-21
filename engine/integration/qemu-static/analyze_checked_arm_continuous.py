"""Verify accepted RC samples independently with exact rational arithmetic.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from fractions import Fraction
import hashlib
import json
from pathlib import Path
import re
import zipfile
def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--history',type=Path,required=True);p.add_argument('--final',type=Path,required=True)
    p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    items={};reports=[];samples={};local=[]
    final=json.loads(a.final.read_text());assert final['passed'] and len(final['runs'])==57
    for i,path in enumerate((a.history,a.final)):
        r=json.loads(path.read_text());assert r['passed']
        dist=Path(r['executables']['checked_cpu_continuous_test']['path']).parent
        manifest=json.loads((dist/'prebuild-sources.json').read_text());assert manifest==r['sourceBindings']
        members=json.loads((dist/'prebuild-source-members.json').read_text())
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            assert set(z.namelist())==set(members.values())
            for name,digest in manifest.items():assert hashlib.sha256(z.read(members[name])).hexdigest()==digest,name
        assert sha(dist/'prebuild-sources.zip')==r['sourceZipSha256']
        if path==a.final:
            for name,digest in manifest.items():assert sha(name)==digest,name
        for exe in r['executables'].values():assert sha(exe['path'])==exe['sha256']
        assert sha(r['dll'])==r['dllSha256']==final['dllSha256']
        for name,digest in r['preserved'].items():assert sha(name)==digest,name
        for j,run in enumerate(r['runs']):
            assert run['passed'] and run['returncode']==0 and not run['timedOut']
            log=dist/f'case-{j}.log';assert sha(log)==run['logSha256']
            assert log.read_bytes().decode(errors='replace')==run['output']
            if run['kind']=='continuous':
                m=re.search(r'Core continuous RC: hz=(\d+) sample=(\d+) readNs=(\d+) writeNs=(\d+) cycles=3 instructions=3 rejected=1 closed=1 accepted=([\d,]+)',run['output'])
                assert m
                hz,sample,read,write=map(int,m.groups()[:4]);times=list(map(int,filter(None,m[5].split(','))))
                assert times==sorted(set(times)) and times[0]>0 and times[-1]==write
                assert read==(2*10**9+hz-1)//hz and write==(3*10**9+hz-1)//hz and read in times
                voltage=Fraction(0);previous=0
                for at in times:
                    if at>read:break
                    dt=at-previous;voltage=(100*voltage+dt)/(100+dt);previous=at
                assert int(voltage*10**6)==sample
                key=str(hz)
                if key in samples:assert samples[key]==dict(sample=sample,readNs=read,writeNs=write,accepted=times)
                else:samples[key]=dict(sample=sample,readNs=read,writeNs=write,accepted=times)
            elif run['kind']=='scheduler':
                for marker in ('SETTLED_TIMER accepted=1 rollback=1 inputsFirst=1 fifo=1 intermediateSettle=1 unlocked=1',
                               'SETTLED_TIMER pause=retained resume=1 reset=cleared',
                               'SETTLED_TIMER convergenceInputBehindTimer=1','OK: Scheduler ordered events'):
                    assert marker in run['output']
            else:
                assert 'RCU callbacks drained and thread joined; pending=0' in run['output']
                assert ('Core automatic grants:' if run['kind']=='driver' else 'Core checked CPU:') in run['output']
            items[f'{i}/case-{j}.log']=log.read_bytes()
        items[f'{i}/report.json']=path.read_bytes()
        for name in ('prebuild-sources.json','prebuild-source-members.json','build-0.log','build-1.log'):
            items[f'{i}/{name}']=(dist/name).read_bytes()
        reports.append(dict(path=str(path),sha256=sha(path),runs=len(r['runs'])))
        local.append(dict(path=str(dist/'prebuild-sources.zip'),sha256=r['sourceZipSha256'],distributed=False,
                          reason='Complete frozen input bytes, including established Eigen headers, retained locally'))
    from collections import Counter
    assert Counter(r['kind'] for r in final['runs'])=={'continuous':14,'driver':28,'session':14,'scheduler':1}
    assert {r['rate'] for r in final['runs'] if r['kind']=='continuous'}=={'1','1.5','2','2.5','3','0'}
    assert len(samples)==2
    items['analyzer.py']=Path(__file__).read_bytes()
    archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,value in items.items():z.writestr(name,value)
    result=dict(passed=True,continuousCases=14,driverRegressions=28,sessionRegressions=14,schedulerSuite=1,
                reports=reports,independentRationalSamples=samples,localFrozenInputs=local,dllSha256=final['dllSha256'],
                archive=archive.name,archiveSha256=sha(archive),analyzerSha256=sha(__file__),
                members={name:hashlib.sha256(value).hexdigest() for name,value in items.items()},
                limitations=['Production Capacitor/CircuitGroup and actual Scheduler; not full SimulationSession/McuComponent selection',
                             'Continuous mode advances one instruction/idle cycle per accepted frontier; sustained rate not accepted',
                             'Native timers retained; fixed frequency; no restart/unload, license or production binary promotion'])
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(dict(passed=True,cases=57,independentSamples=samples,archiveBytes=archive.stat().st_size)))
if __name__=='__main__':main()
