"""Audit optional native clock ABI, Core phase continuity and old-provider compatibility.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,zipfile
from collections import Counter
from fractions import Fraction
from pathlib import Path

def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--root',type=Path,required=True);p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    items={};reports=[];frozen=[];total=0
    def frozen_inputs(dist,r,current=False):
        manifest=json.loads((dist/'prebuild-sources.json').read_text());members=json.loads((dist/'prebuild-source-members.json').read_text());assert manifest==r['sourceBindings']
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            assert set(z.namelist())==set(members.values())
            for name,digest in manifest.items():assert hashlib.sha256(z.read(members[name])).hexdigest()==digest,name
        if current:
            for name,digest in manifest.items():assert sha(name)==digest,name
        frozen.append(dict(path=str(dist/'prebuild-sources.zip'),sha256=sha(dist/'prebuild-sources.zip'),distributed=False))
        return manifest
    def collect(label,path,dist):
        nonlocal total
        r=json.loads(path.read_text());items[label+'/report.json']=path.read_bytes()
        for name in ('prebuild-sources.json','prebuild-source-members.json','prebuild-objects.json','prelink-objects.json','prebuild-inputs.json'):
            if (dist/name).exists():items[label+'/'+name]=(dist/name).read_bytes()
        for log in dist.glob('*.log'):items[label+'/'+log.name]=log.read_bytes()
        total+=len(r.get('runs',[]));reports.append(dict(label=label,sha256=sha(path),passed=r['passed'],cases=len(r.get('runs',[]))))
        return r
    native=None
    for label in ('first','final','snapshot'):
        dist=a.root/('arm-frequency-'+label);path=dist.with_suffix('.json');r=collect('native-'+label,path,dist)
        frozen_inputs(dist,r,label=='snapshot');assert r['publicFrequency'] and len(r['runs'])==2
        assert sha(dist/'core-test.exe')==r['executableSha256'] and sha(dist/'core-test.map')==r['linkMapSha256']
        assert all(run['passed'] and run['returncode']==0 for run in r['runs']) if label!='final' else not r['passed']
        if label=='final':assert r['runs'][0]['passed'] and r['runs'][1]['returncode']==0xc0000409 and 'save(public_cpu,NULL,0,&needed)==-ENOSPC' in r['runs'][1]['output']
        if label=='snapshot':
            native=r;assert 'snapshot=1' in r['runs'][1]['output'] and 'exactPhase=1 frequency=1 systick=1 refused=preserved owner=1' in r['runs'][1]['output']
        for run in r['runs']:assert not run['timedOut']
    dist=a.root/'arm-frequency-library';library=collect('library',dist.with_suffix('.json'),dist);frozen_inputs(dist,library,True)
    assert library['passed'] and sha(library['dll'])==library['dllSha256']
    assert library['sourceCandidateSha256']==sha(a.root/'arm-frequency-snapshot.json')
    assert {'lq_cpu_clock_api','lq_cpu_engine','lq_cpu_engine_checked'}<=set(library['exports']) and 'lqemu_main' not in library['exports']
    assert len(library['exports'])==199
    for name,digest in library['objectBindings'].items():assert sha(name)==digest,name
    for name,digest in library['dependencies'].items():assert sha(dist/name)==digest,name
    for label in ('first','final'):
        dist=a.root/('arm-core-frequency-'+label);path=dist.with_suffix('.json');r=collect('core-'+label,path,dist);frozen_inputs(dist,r,label=='final')
        assert r['passed'] and sha(r['dll'])==r['dllSha256']==library['dllSha256'] and sha(dist/'prebuild-sources.zip')==r['sourceZipSha256']
        for artifact in [*r['executables'].values(),r['frequencyFirmware'],r['gpioFirmware'],r['extiFirmware'],r['rccFirmware'],r['rccFaultFirmware']]:assert sha(artifact['path'])==artifact['sha256']
        for name,digest in r['preserved'].items():assert sha(name)==digest,name
        before=json.loads((dist/'prebuild-objects.json').read_text());assert r['unchangedObjects']=={n:d for n,d in before.items() if r['objects'].get(n)==d}
        if label=='final':
            assert len(r['runs'])==164 and Counter(run['kind'] for run in r['runs'])=={'frequency':14,'rcc-ip':1,'rcc':14,'exti-ip':1,'exti':14,'gpio-ip':1,'gpio':14,'cold':1,'file-mcu':16,'ipc':12,'mcu':18,'continuous':14,'driver':28,'session':14,'scheduler':1,'legacy-mcu':1}
            for name,digest in r['objects'].items():assert sha(name)==digest,name
            wanted={('rational',rate,'normal',origin) for origin in (0,1000) for rate in ('1','1.5','2','2.5','3','0')}|{('legacy','0','unsupported',origin) for origin in (0,1000)}
            assert {(x['clock'],x['rate'],x['mode'],x['origin']) for x in r['runs'] if x['kind']=='frequency'}==wanted
        for i,run in enumerate(r['runs']):
            log=dist/f'case-{i}.log';assert sha(log)==run['logSha256'] and log.read_bytes().decode(errors='replace')==run['output'] and run['passed'] and run['returncode']==0 and not run['timedOut']
            if run['kind']=='frequency':
                if run['mode']=='unsupported':assert f"origin={run['origin']} unsupported=1 trace= owner=1 counters=preserved leases=retired" in run['output']
                else:
                    at=Fraction(3*10**12,16000000);times=[at];at+=Fraction(3*10**12,168000000);times.append(at);at+=Fraction(3*10**12,8000000);times.append(at)
                    edges=[run['origin']+-(-t.numerator//(1000*t.denominator)) for t in times]
                    marker=f"origin={run['origin']} unsupported=0 trace="+''.join(f'{hz}@{ns},' for hz,ns in zip((168000000,8000000,16000000),edges))+' owner=1 counters=preserved leases=retired'
                    assert marker in run['output'] and times[-1].denominator!=1
    dist=a.root/'arm-frequency-client';r=collect('msvc-client',dist.with_suffix('.json'),dist);frozen_inputs(dist,r,True)
    assert r['passed'] and len(r['runs'])==9 and sha(r['executable'])==r['executableSha256'] and r['dllSha256']==library['dllSha256']
    for i,run in enumerate(r['runs']):assert run['passed'] and sha(dist/f'case-{i}.log')==run['logSha256']
    dist=a.root/'arm-frequency-old-compat';r=collect('old-provider',dist/'report.json',dist)
    assert r['passed'] and len(r['runs'])==2 and r['historicalProvider']
    for name,digest in r['sourceBindings'].items():assert sha(name)==digest,name
    for i,run in enumerate(r['runs']):assert run['passed'] and run['returncode']==0 and sha(dist/f'case-{i}.log')==run['logSha256'] and 'unsupported=1 trace= owner=1 counters=preserved leases=retired' in run['output']
    assert total==183
    items['analyzer.py']=Path(__file__).read_bytes();archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,data in items.items():z.writestr(name,data)
    result=dict(passed=True,finalCoreCases=164,frequencyCoreCases=14,regressions=150,nativeFinalCases=2,msvcCases=9,oldProviderCases=2,retainedCases=total,reports=reports,localFrozenInputs=frozen,
                dllSha256=library['dllSha256'],exports=len(library['exports']),independentEdgesNs=[188,206,581],archive=archive.name,archiveSha256=sha(archive),members={n:hashlib.sha256(b).hexdigest() for n,b in items.items()},
                limitations=['Optional rational single-runtime clock ABI; base checked v2 remains unchanged and legacy frequency changes are refused',
                             'RCC PLL/divider decoding and transaction publication are not wired to the new capability yet; existing RCC profile stays fixed HSI',
                             'Numerical common-denominator overflow is refused; no full-board, lifecycle/unload, license or sustained throughput acceptance'])
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(result,indent=2)+'\n');print(json.dumps(dict(passed=True,retainedCases=total,archiveBytes=archive.stat().st_size)))

if __name__=='__main__':main()
