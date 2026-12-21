"""Audit descriptor GPIO/Core bring-up and retained observations.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,re,struct,zipfile
from collections import Counter
from pathlib import Path

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--history',action='append',type=Path,default=[])
    p.add_argument('--final',type=Path,required=True)
    p.add_argument('--engine',type=Path,required=True)
    p.add_argument('--exti',action='store_true')
    p.add_argument('--rcc',action='store_true')
    p.add_argument('--dump',type=Path)
    p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    if a.rcc:a.exti=True
    items={};reports=[];frozen=[];total=0
    for i,path in enumerate([*a.history,a.final]):
        r=json.loads(path.read_text());dist=Path(r['gpioFirmware']['path']).parent
        if not r['passed']:
            assert len(r['runs'])==2 and r['runs'][0]['passed'] and not r['runs'][1]['timedOut']
            if a.exti:assert r['runs'][1]['returncode']==0xc0000005 and not r['runs'][1]['passed']
            else:assert r['runs'][1]['returncode']==1 and 'value==3' in r['runs'][1]['output']
        manifest=json.loads((dist/'prebuild-sources.json').read_text());assert manifest==r['sourceBindings']
        members=json.loads((dist/'prebuild-source-members.json').read_text())
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            assert set(z.namelist())==set(members.values())
            for name,digest in manifest.items():assert hashlib.sha256(z.read(members[name])).hexdigest()==digest,name
        assert sha(dist/'prebuild-sources.zip')==r['sourceZipSha256']
        if path==a.final:
            assert r['passed'] and len(r['runs'])==(150 if a.rcc else 135 if a.exti else 120)
            for name,digest in manifest.items():assert sha(name)==digest,name
            for name,digest in r['objects'].items():assert sha(name)==digest,name
            counts={'gpio-ip':1,'gpio':14,'cold':1,'file-mcu':16,'ipc':12,'mcu':18,'continuous':14,'driver':28,'session':14,'scheduler':1,'legacy-mcu':1}
            if a.exti:counts.update({'exti-ip':1,'exti':14})
            if a.rcc:counts.update({'rcc-ip':1,'rcc':14})
            assert Counter(x['kind'] for x in r['runs'])==counts
            wanted={(clock,rate,16000000) for clock in ('legacy','rational') for rate in ('1','1.5','2','2.5','3','0')}
            wanted|={('rational',rate,168000000) for rate in ('0','3')}
            assert {(x['clock'],x['rate'],x['hz']) for x in r['runs'] if x['kind']=='gpio'}==wanted
            if a.exti:assert {(x['clock'],x['rate'],x['hz']) for x in r['runs'] if x['kind']=='exti'}==wanted
            if a.rcc:
                rcc_wanted={(clock,rate,'normal',16000000) for clock in ('legacy','rational') for rate in ('1','1.5','2','2.5','3','0')}
                rcc_wanted|={(clock,'0','bad-clock',16000000) for clock in ('legacy','rational')}
                assert {(x['clock'],x['rate'],x['mode'],x['hz']) for x in r['runs'] if x['kind']=='rcc'}==rcc_wanted
        artifacts=[*r['executables'].values(),r['gpioFirmware']]
        if a.exti:artifacts.append(r['extiFirmware'])
        if a.rcc:artifacts.extend([r['rccFirmware'],r['rccFaultFirmware']])
        for artifact in artifacts:assert sha(artifact['path'])==artifact['sha256']
        assert sha(r['dll'])==r['dllSha256']
        for name,digest in r['preserved'].items():assert sha(name)==digest,name
        before=json.loads((dist/'prebuild-objects.json').read_text())
        assert r['unchangedObjects']=={n:d for n,d in before.items() if r['objects'].get(n)==d}
        for j,run in enumerate(r['runs']):
            log=dist/f'case-{j}.log';assert sha(log)==run['logSha256']
            assert log.read_bytes().decode(errors='replace')==run['output']
            if path==a.final or r['passed']:
                assert run['passed'] and run['returncode']==0 and not run['timedOut']
                if run['kind']=='gpio':
                    edge=lambda n:(n*10**9+run['hz']-1)//run['hz']
                    marker=f"ports=9 pins=51 hz={run['hz']} high={edge(4)} low={edge(9)} setWins={edge(11)} idr01=3 invalid=6 circuit=1 arena=absent leases=retired"
                    assert marker in run['output'] and 'RCU callbacks drained and thread joined; pending=0' in run['output']
                if run['kind']=='gpio-ip':
                    m=re.search(r'checks=(\d+) failures=0 modes=16 bsrr=set-priority lock=sequence lanes=preserved reset=pads-retained',run['output']);assert m and int(m[1])>500
                if run['kind']=='exti':
                    assert f"hz={run['hz']} input=PB1 rise=10000 fall=20000 handlers=2 ipsr=23 pr=2 ack=1 wfi=1 provisional=ignored grouped=last-clear invalid=6 arena=absent leases=retired" in run['output']
                    assert 'RCU callbacks drained and thread joined; pending=0' in run['output']
                if run['kind']=='exti-ip':
                    m=re.search(r'checks=(\d+) failures=0 pins=16 ports=9 masked=pending swier=w1s pr=w1c remap=1 reset=external-retained unsupported=refused',run['output']);assert m and int(m[1])>3000
                if run['kind']=='rcc':
                    if run['mode']=='bad-clock':assert 'unsupportedClock=refused health=faulted leases=retired' in run['output']
                    else:
                        edge=lambda n:(n*10**9+run['hz']-1)//run['hz']
                        assert f"hz={run['hz']} high={edge(9)} gatedWrite={edge(13)} reset={edge(19)} held={edge(21)} restored={edge(28)} syscfg=reset-only exti=pending-preserved gatedRead=0 heldRead=0 odr=1 arena=absent leases=retired" in run['output']
                    assert 'RCU callbacks drained and thread joined; pending=0' in run['output']
                if run['kind']=='rcc-ip':
                    m=re.search(r'checks=(\d+) failures=0 ports=9 gates=1 reset=edge held=blocked syscfg=1 unsupported=preserved hsi=16000000',run['output']);assert m and int(m[1])>200
            items[f'{i}/case-{j}.log']=log.read_bytes()
        for source in dist.glob('*.log'):items[f'{i}/{source.name}']=source.read_bytes()
        for name in ('prebuild-sources.json','prebuild-source-members.json','prebuild-objects.json'):
            items[f'{i}/{name}']=(dist/name).read_bytes()
        items[f'{i}/report.json']=path.read_bytes()
        reports.append(dict(path=str(path),passed=r['passed'],runs=len(r['runs']),sha256=sha(path),unchangedObjects=len(r['unchangedObjects'])))
        frozen.append(dict(path=str(dist/'prebuild-sources.zip'),sha256=r['sourceZipSha256'],distributed=False));total+=len(r['runs'])
    engine=json.loads(a.engine.read_text());assert engine['passed'] and len(engine['runs'])==3
    final=json.loads(a.final.read_text())
    for name,digest in engine['sourceBindings'].items():assert sha(name)==digest==final['sourceBindings'][name]
    for i,run in enumerate(engine['runs']):
        log=a.engine.parent/f'run-{i}.log';assert run['returncode']==0 and sha(log)==run['logSha256']
        items[f'engine/run-{i}.log']=log.read_bytes()
    engine_output=(a.engine.parent/'run-2.log').read_text();assert '100% tests passed' in engine_output
    if a.exti:assert 'st_exti_test' in engine_output and 'st_gpio_test' in engine_output
    if a.rcc:assert 'st_rcc_test' in engine_output
    engine_exe=a.engine.parent/('build/Release/st_rcc_test.exe' if a.rcc else 'build/Release/st_exti_test.exe' if a.exti else 'build/Release/st_gpio_test.exe')
    items['engine/report.json']=a.engine.read_bytes()
    items['engine/prebuild-sources.json']=(a.engine.parent/'prebuild-sources.json').read_bytes()
    crash=None
    if a.exti and a.dump:
        data=a.dump.read_bytes();assert data[:4]==b'MDMP'
        word=lambda at:struct.unpack_from('<I',data,at)[0]
        directory=word(12);streams={word(directory+i*12):word(directory+i*12+8) for i in range(word(8))}
        assert word(streams[6]+8)==0xc0000005
        at=streams[4];modules=[]
        for i in range(word(at)):
            name=word(at+4+i*108+20);modules.append(data[name+4:name+4+word(name)].decode('utf-16le'))
        assert not any(Path(m).name.lower()=='lqemu-cpu-arm.dll' for m in modules)
        crash=dict(path=str(a.dump),sha256=sha(a.dump),distributed=False,code='0xc0000005',nativeCpuModuleLoaded=False,modules=modules,
                   correction='IRQ descriptor records are peripheral index, external line, name; reader columns corrected before full campaign')
        items['initial-crash.json']=(json.dumps(crash,indent=2)+'\n').encode()
    items['analyzer.py']=Path(__file__).read_bytes()
    archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,data in items.items():z.writestr(name,data)
    result=dict(passed=True,finalCases=150 if a.rcc else 135 if a.exti else 120,gpioNativeCases=14,extiNativeCases=14 if a.exti else 0,rccNativeCases=14 if a.rcc else 0,regressions=135 if a.rcc else 105,retainedCases=total,reports=reports,localFrozenInputs=frozen,
                initialCrash=crash,
                standaloneEngine=dict(passed=True,path=str(engine_exe),sha256=sha(engine_exe),frozenInputsMatchCore=True),
                archive=archive.name,archiveSha256=sha(archive),members={n:hashlib.sha256(b).hexdigest() for n,b in items.items()},
                limitations=['Explicit C++ GPIO/EXTI bring-up profile; no full STM32 SoC/catalog/UI acceptance' if a.exti else 'Explicit C++ GPIO-only bring-up profile; no full STM32 SoC/catalog/UI acceptance',
                             'RCC GPIO/SYSCFG gates/resets at fixed HSI 16 MHz; PLL/HSE/divider/native rebase, other peripheral/low-power gates, CCM disable, AF/NRST and event/WFE remain' if a.rcc else 'Fixed-frequency descriptor clock supplied externally; RCC/gating, AF producers, NRST, internal EXTI lines and event/WFE remain' if a.exti else 'Fixed-frequency descriptor clock supplied externally; RCC/gating, AF producers, EXTI and NRST remain',
                             'Core MMIO currently requires 32-bit accesses; native peripheral bit-band remains',
                             'No differential-reference, restart/unload, license or sustained throughput acceptance'])
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(dict(passed=True,finalCases=result['finalCases'],retainedCases=total,archiveBytes=archive.stat().st_size)))

if __name__=='__main__':main()
