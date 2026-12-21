"""Verify frozen Core/Scheduler observations and package reviewable evidence.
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
    p.add_argument('--campaign',type=Path,action='append',required=True)
    p.add_argument('--library',type=Path,required=True)
    p.add_argument('--project',type=Path,required=True)
    p.add_argument('--output-prefix',type=Path,required=True)
    a=p.parse_args();items={};reports=[]
    library=json.loads(a.library.read_text());assert library['passed']
    assert sha(library['dll'])==library['dllSha256']
    for path,digest in library['sourceBindings'].items():assert sha(path)==digest,path
    for i,path in enumerate(a.campaign):
        report=json.loads(path.read_text());dist=Path(report['executable']).parent
        manifest=json.loads((dist/'prebuild-sources.json').read_text())
        members=json.loads((dist/'prebuild-source-members.json').read_text())
        assert manifest==report['sourceBindings'] and len(manifest)==len(members)
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            assert set(z.namelist())==set(members.values())
            for source,digest in manifest.items():assert hashlib.sha256(z.read(members[source])).hexdigest()==digest
        assert sha(dist/'prebuild-sources.zip')==report['sourceZipSha256']
        assert sha(report['executable'])==report['executableSha256']
        assert report['dllSha256']==library['dllSha256'] and sha(report['dll'])==library['dllSha256']
        assert len(report['runs'])==14
        keys={(r['clock'],r['rate'],r['mode']) for r in report['runs']}
        expected={(clock,rate,'normal') for clock in ('legacy','rational') for rate in ('1','1.5','2','2.5','3','0')}
        expected|={(clock,'0','throw') for clock in ('legacy','rational')}
        assert keys==expected
        for j,run in enumerate(report['runs']):
            log=dist/f'case-{j}.log';assert sha(log)==run['logSha256']
            assert log.read_bytes().decode(errors='replace')==run['output']
            assert run['timedOut'] is False
            if i==0:
                assert not run['passed'] and run['returncode']==1
                assert 'cleanup quarantined: status=-1' in run['output']
            else:
                assert run['passed'] and run['returncode']==0
                assert 'RCU callbacks drained and thread joined; pending=0' in run['output']
                assert 'worker=1 closed=1 leases=retired foreign=checked' in run['output']
                if run['mode']=='normal':
                    assert 'instructions=12 callbackFailure=0 trace=write@438;input@450;read@500;irq@750;' in run['output']
                else:assert 'instructions=7 callbackFailure=1 trace=' in run['output']
        assert report['passed']==all(r['passed'] for r in report['runs'])
        for source,digest in report['preserved'].items():assert sha(source)==digest,source
        if i==len(a.campaign)-1:
            assert report['passed']
            for source,digest in manifest.items():assert sha(source)==digest,source
            for source in manifest:
                # The Core client uses the public ABI, not native internals.
                if source.endswith(('.cpp','.hpp','.h')):
                    text=Path(source).read_text(encoding='utf-8')
                    assert '#include "qemu/' not in text and '#include "target/arm/' not in text
        reports.append(dict(report=str(path),reportSha256=sha(path),passed=report['passed'],runs=len(report['runs']),
                            executable=report['executable'],executableSha256=report['executableSha256']))
        items[f'{i}/report.json']=path.read_bytes()
        for name in ('prebuild-sources.json','prebuild-source-members.json','prebuild-sources.zip','build-0.log','build-1.log'):
            items[f'{i}/{name}']=(dist/name).read_bytes()
        for j in range(14):items[f'{i}/case-{j}.log']=(dist/f'case-{j}.log').read_bytes()
    assert len(reports)==3 and not reports[0]['passed'] and all(r['passed'] for r in reports[1:])
    project=a.project.read_text(encoding='utf-8-sig')
    assert '<PlatformToolset>v143</PlatformToolset>' in project
    assert 'lqemu_checked_host.vcxproj' in project and 'QEMU' not in project
    main_project=(a.project.parent/'lasecsimul-core.vcxproj').read_text(encoding='utf-8-sig')
    assert 'lqemu_checked_host.vcxproj' in main_project
    items['checked_cpu_scheduler_test.vcxproj']=a.project.read_bytes()
    items['lasecsimul-core.vcxproj']=(a.project.parent/'lasecsimul-core.vcxproj').read_bytes()
    items['analyzer.py']=Path(__file__).read_bytes()
    out=a.output_prefix;archive=out.with_name(out.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,value in items.items():z.writestr(name,value)
    result=dict(passed=True,reports=reports,finalCases=14,historicalFailedCases=14,intermediatePassedCases=14,
                libraryReport=str(a.library),libraryReportSha256=sha(a.library),dllSha256=library['dllSha256'],
                analyzerSha256=sha(__file__),archive=archive.name,archiveSha256=sha(archive),
                members={name:hashlib.sha256(value).hexdigest() for name,value in items.items()},
                limitations=['Fixed 16MHz M4F grants, not arbitrary circuit scheduling or rate throughput acceptance',
                             'No default McuComponent selection, production rebuild, native library redistribution, restart or unload',
                             'The provider must first load on its owner thread; a foreign preloaded module is unsupported'])
    report_path=out.with_name(out.name+'-campaign.json');report_path.write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(dict(passed=True,finalCases=14,retainedRuns=42,archiveBytes=archive.stat().st_size)))
if __name__=='__main__':main()
