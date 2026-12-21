"""Audit electrical PWM, exact CCR/clock oracles, frozen inputs and regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import zipfile
from collections import Counter
from pathlib import Path
from checked_pwm_oracle import normalized, verify


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root',type=Path,required=True)
    parser.add_argument('--output-prefix',type=Path,required=True)
    args=parser.parse_args()
    workspace=Path(__file__).resolve().parents[3]
    items,reports,frozen={ },[],[]
    retained=0
    canonical,proofs={},{ }
    final=None
    for label in ('first','final'):
        dist=args.root/('arm-core-pwm-'+label)
        path=dist.with_suffix('.json');result=json.loads(path.read_text())
        assert result['passed'] and result['stm32Pwm']
        manifest=json.loads((dist/'prebuild-sources.json').read_text())
        members=json.loads((dist/'prebuild-source-members.json').read_text())
        assert result['sourceBindings']==manifest and sha(dist/'prebuild-sources.zip')==result['sourceZipSha256']
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as archive:
            assert set(archive.namelist())==set(members.values())
            for name,digest in manifest.items():
                assert hashlib.sha256(archive.read(members[name])).hexdigest()==digest,name
                if label=='final':
                    assert sha(name)==digest,name
        for name in ('prebuild-sources.json','prebuild-source-members.json','prebuild-objects.json'):
            items[label+'/'+name]=(dist/name).read_bytes()
        items[label+'/report.json']=path.read_bytes()
        for log in dist.glob('*.log'):
            items[label+'/'+log.name]=log.read_bytes()
        for artifact in [*result['executables'].values(),*result['pwmInputs'].values(),*result['timerInputs'].values(),*result['clockInputs'].values()]:
            assert sha(artifact['path'])==artifact['sha256']
        for name,digest in result['preserved'].items():
            assert sha(name)==digest,name
        before=json.loads((dist/'prebuild-objects.json').read_text())
        assert result['unchangedObjects']=={name:d for name,d in before.items() if result['objects'].get(name)==d}
        for index,run in enumerate(result['runs']):
            log=dist/f'case-{index}.log'
            assert run['passed'] and run['returncode']==0 and not run['timedOut']
            assert sha(log)==run['logSha256'] and log.read_bytes().decode(errors='replace')==run['output']
            if run['kind']=='pwm':
                assert 'leases=retired' in run['output'] and 'RCU callbacks drained and thread joined; pending=0' in run['output']
                if run['clock']=='legacy':
                    assert 'startup=unsupported' in run['output']
                elif run['mode']=='stop':
                    assert 'stop=1 output=held staleCallbacks=inert' in run['output']
                else:
                    mode=run['mode'];trace=normalized(run)
                    if mode not in canonical:
                        canonical[mode]=trace;proofs[mode]=verify(trace,mode=='compare')
                    assert trace==canonical[mode],(mode,run['rate'],run['origin'])
                    assert f'irq={"compare" if mode=="compare" else "update"} ccr=preloaded circuit=1 idr=physical' in run['output']
        if label=='final':
            final=result
            assert len(result['runs'])==243
            assert Counter(run['kind'] for run in result['runs'])=={'pwm-ip':1,'pwm':28,'timer':16,'timer-ip':1,'tick':1,'tick-oracle':1,'clock-ip':1,'clock':30,'frequency':14,'rcc-ip':1,'rcc':14,'exti-ip':1,'exti':14,'gpio-ip':1,'gpio':14,'cold':1,'file-mcu':16,'ipc':12,'mcu':18,'continuous':14,'driver':28,'session':14,'scheduler':1,'legacy-mcu':1}
            wanted={('rational',rate,mode,origin) for rate in ('1','1.5','2','2.5','3','0') for mode in ('normal','compare') for origin in (0,1234)}
            wanted|={('rational','0','stop',origin) for origin in (0,1234)}|{('legacy','0','normal',origin) for origin in (0,1234)}
            assert {(r['clock'],r['rate'],r['mode'],r['origin']) for r in result['runs'] if r['kind']=='pwm'}==wanted
            for name,digest in result['objects'].items():
                assert sha(name)==digest,name
        retained+=len(result['runs'])
        reports.append({'label':label,'passed':True,'cases':len(result['runs']),'sha256':sha(path)})
        frozen.append({'path':str(dist/'prebuild-sources.zip'),'sha256':sha(dist/'prebuild-sources.zip'),'distributed':False})
    models=[]
    for label in ('first','final'):
        dist=args.root/('arm-pwm-model-'+label)
        path=dist/'report.json';result=json.loads(path.read_text())
        assert result['passed'] and len(result['commands'])==8
        for row in result['sourceBindings']:
            assert sha(dist/'inputs'/row['path'])==row['sha256'],row['path']
            if label=='final':
                assert sha(workspace/row['path'])==row['sha256'],row['path']
        for artifact in result['artifacts']:
            assert sha(artifact['path'])==artifact['sha256']
        for command in result['commands']:
            assert command['returncode']==0 and sha(dist/command['log'])==command['sha256']
            items['model-'+label+'/'+command['log']]=(dist/command['log']).read_bytes()
        assert 'checks=90711 failures=0' in (dist/'command-06.log').read_text()
        assert 'checks=4016 failures=0' in (dist/'command-04.log').read_text()
        assert 'checks=193 failures=0' in (dist/'command-05.log').read_text()
        if label=='final':
            warnings=[line for line in (dist/'command-01.log').read_text().splitlines() if 'warning:' in line]
            assert not any('st_timer.c:' in line for line in warnings)
        items['model-'+label+'/report.json']=path.read_bytes()
        items['model-'+label+'/inputs.json']=(dist/'inputs.json').read_bytes()
        oracle=Path(result['oracle']['path']);assert sha(oracle)==result['oracle']['sha256']
        items['model-'+label+'/oracle.txt']=oracle.read_bytes()
        models.append({'label':label,'passed':True,'sha256':sha(path)})
    provider_path=args.root/'arm-frequency-library.json';provider=json.loads(provider_path.read_text())
    assert sha(provider['dll'])==provider['dllSha256']==final['dllSha256']
    for name,digest in provider['sourceBindings'].items():
        assert sha(name)==digest,name
    items['provider/report.json']=provider_path.read_bytes()
    compat=args.root/'arm-core-pwm-old-compat';old=json.loads((compat/'report.json').read_text())
    assert old['passed'] and old['historicalProvider'] and len(old['runs'])==2
    assert sha(old['dll'])==old['dllSha256'] and sha(old['executable'])==old['executableSha256']
    for index,run in enumerate(old['runs']):
        assert run['passed'] and run['returncode']==0 and 'startup=unsupported leases=retired' in run['output']
        assert sha(compat/f'case-{index}.log')==run['logSha256']
        items[f'old-provider/case-{index}.log']=(compat/f'case-{index}.log').read_bytes()
    retained+=2;items['old-provider/report.json']=(compat/'report.json').read_bytes()
    items['analyzer.py']=Path(__file__).read_bytes();items['oracle.py']=Path(__file__).with_name('checked_pwm_oracle.py').read_bytes()
    archive=args.output_prefix.with_name(args.output_prefix.name+'-evidence.zip');assert not archive.exists()
    with zipfile.ZipFile(archive,'x',zipfile.ZIP_DEFLATED) as target:
        for name,data in items.items():
            target.writestr(name,data)
    summary={'passed':True,'finalCoreCases':243,'newPwmCases':29,'regressions':214,'retainedCoreCases':retained,'reports':reports,'models':models,
             'oldProviderCases':2,'unchangedObjects':len(final['unchangedObjects']),'independentWaveforms':proofs,'normalizedTraces':canonical,
             'localFrozenInputs':frozen,'dllSha256':provider['dllSha256'],'archive':archive.name,'archiveSha256':sha(archive),
             'members':{name:hashlib.sha256(data).hexdigest() for name,data in items.items()},
             'limitations':['Edge-aligned output modes only; input capture, center-aligned, slave/external/encoder/TRGO/DMA remain pending',
                            'Core ns boundaries and experimental one-instruction-per-cycle CPU cost; no silicon timing equivalence',
                            'No complete chip/reset/catalog/global lifecycle/unload/license or sustained throughput acceptance']}
    args.output_prefix.with_name(args.output_prefix.name+'-campaign.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps({'passed':True,'retainedCoreCases':retained,'archiveBytes':archive.stat().st_size}))


if __name__=='__main__':
    main()
