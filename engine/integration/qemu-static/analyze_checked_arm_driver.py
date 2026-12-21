"""Verify automatic-grant campaigns, exact traces and isolated controls.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
ROOT=Path(__file__).resolve().parents[3]
def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--history',type=Path,action='append',required=True)
    p.add_argument('--final',type=Path,required=True)
    p.add_argument('--control',type=Path,action='append',required=True)
    p.add_argument('--project',type=Path,required=True)
    p.add_argument('--output-prefix',type=Path,required=True)
    a=p.parse_args();items={};summary=[];total=0;controls=set()
    final=json.loads(a.final.read_text());assert final['passed'] and len(final['runs'])==42 and not final['control']
    baseline=(ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp').read_text(encoding='utf-8')
    required={(kind,clock,rate,mode,16000000) for clock in ('legacy','rational')
              for kind,modes,rates in [('driver',('normal',),('1','1.5','2','2.5','3','0')),('session',('normal',),('1','1.5','2','2.5','3','0'))]
              for mode in modes for rate in rates}
    required|={('driver',clock,'0',mode,16000000) for clock in ('legacy','rational') for mode in ('boundary','small','read-throw','write-throw','commit-throw','cancel')}
    required|={('session',clock,'0','throw',16000000) for clock in ('legacy','rational')}
    required|={('driver','rational',rate,'normal',168000000) for rate in ('0','1','3')}
    required.add(('driver','rational','0','small',168000000))
    observed=set()
    paths=[*a.history,a.final,*a.control]
    for i,path in enumerate(paths):
        r=json.loads(path.read_text());assert r['passed']
        dist=Path(r['executables']['checked_cpu_driver_test']['path']).parent
        manifest=json.loads((dist/'prebuild-sources.json').read_text())
        members=json.loads((dist/'prebuild-source-members.json').read_text())
        assert manifest==r['sourceBindings'] and len(members)==len(manifest)
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            assert set(z.namelist())==set(members.values())
            for source,digest in manifest.items():assert hashlib.sha256(z.read(members[source])).hexdigest()==digest,source
        assert sha(dist/'prebuild-sources.zip')==r['sourceZipSha256']
        for exe in r['executables'].values():assert sha(exe['path'])==exe['sha256']
        assert r['dllSha256']==final['dllSha256'] and sha(r['dll'])==final['dllSha256']
        for source,digest in r['preserved'].items():assert sha(source)==digest,source
        control=r.get('control')
        if control:
            controls.add(control);assert len(r['runs'])==1
            variant=dist/'project/CheckedCpuScheduler.cpp'
            expected=baseline
            if control=='equal-deadline':expected=expected.replace('lq_clock_budget_before(&m_clock,deadline)','lq_clock_budget(&m_clock,deadline)')
            elif control=='eager-write':expected=expected.replace('commit(ns,[this,a,v,s,ns]{m_board.write(a,v,s,ns);});out.exit=true;','m_board.write(a,v,s,ns);out.exit=true;')
            elif control=='ignore-due-input':
                expected=expected.replace('const uint64_t horizon=m_scheduler.nextLoudEventSnapshotNs();','uint64_t horizon=m_scheduler.nextLoudEventSnapshotNs();')
                expected=expected.replace('if(horizon<=now){arm(now);return;}','if(horizon<=now)horizon=UINT64_MAX;')
            else:raise AssertionError(control)
            assert variant.read_text(encoding='utf-8')==expected and expected!=baseline
        if path==a.final:
            for source,digest in manifest.items():assert sha(source)==digest,source
        for j,run in enumerate(r['runs']):
            assert run['passed'] and not run['timedOut']
            log=dist/f'case-{j}.log';assert sha(log)==run['logSha256']
            assert log.read_bytes().decode(errors='replace')==run['output']
            assert 'RCU callbacks drained and thread joined; pending=0' in run['output']
            assert run['returncode']==(1 if control else 0)
            if control:assert 'Core automatic grants:' not in run['output'] and 'line ' in run['output']
            elif run['kind']=='driver':
                fractional=Path(run['descriptor'])!=Path(r['runs'][0]['descriptor'])
                hz=168000000 if fractional else 16000000
                if run['mode'] in ('normal','boundary','small'):
                    assert f'cycles=15 instructions=12 closed=1 hz={hz}' in run['output']
                    w=(7*1000000000+hz-1)//hz;rd=(8*1000000000+hz-1)//hz;irq=(12*1000000000+hz-1)//hz
                    inp=rd if run['mode']=='boundary' else w+(rd-w)//5
                    assert f'trace=write@{w};input@{inp};read@{rd};irq@{irq};' in run['output']
                else:
                    n=7 if run['mode'] in ('write-throw','cancel') else 8
                    assert f'cycles={n} instructions={n} closed=1 hz={hz}' in run['output']
                if path==a.final:observed.add((run['kind'],run['clock'],run['rate'],run['mode'],hz))
            else:
                assert 'worker=1 closed=1 leases=retired foreign=checked' in run['output']
                if run['mode']=='normal':assert 'instructions=12 callbackFailure=0 trace=write@438;input@450;read@500;irq@750;' in run['output']
                else:assert 'instructions=7 callbackFailure=1' in run['output']
                if path==a.final:observed.add((run['kind'],run['clock'],run['rate'],run['mode'],16000000))
            items[f'{i}/case-{j}.log']=log.read_bytes()
        total+=len(r['runs']);summary.append(dict(path=str(path),sha256=sha(path),runs=len(r['runs']),control=control,passed=True))
        items[f'{i}/report.json']=path.read_bytes()
        for name in ('prebuild-sources.json','prebuild-source-members.json','prebuild-sources.zip','build-0.log','build-1.log'):
            items[f'{i}/{name}']=(dist/name).read_bytes()
    assert observed==required and len(required)==42
    assert controls=={'equal-deadline','eager-write','ignore-due-input'}
    assert len(a.history)==2 and total==88
    project=a.project.read_text(encoding='utf-8-sig');assert '<PlatformToolset>v143</PlatformToolset>' in project
    assert 'lqemu_checked_host.vcxproj' in project
    main=a.project.parent/'lasecsimul-core.vcxproj';assert 'lqemu_checked_host.vcxproj' in main.read_text(encoding='utf-8-sig')
    items['checked_cpu_driver_test.vcxproj']=a.project.read_bytes();items['lasecsimul-core.vcxproj']=main.read_bytes()
    items['analyzer.py']=Path(__file__).read_bytes()
    prefix=a.output_prefix;archive=prefix.with_name(prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,value in items.items():z.writestr(name,value)
    result=dict(passed=True,finalPositiveCases=42,driverCases=28,sessionRegressions=14,negativeControls=3,
                retainedObservations=total,reports=summary,dllSha256=final['dllSha256'],
                archive=archive.name,archiveSha256=sha(archive),analyzerSha256=sha(__file__),
                members={name:hashlib.sha256(value).hexdigest() for name,value in items.items()},
                limitations=['Discrete fixed-frequency boards; input producers serialized on worker; native timers retained',
                             'No continuous-solver input frontier, default McuComponent selection, RCC change, restart or unload',
                             'No sustained rate acceptance, license promotion or production executable update'])
    prefix.with_name(prefix.name+'-campaign.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(dict(passed=True,positive=42,negative=3,retained=total,archiveBytes=archive.stat().st_size)))
if __name__=='__main__':main()
