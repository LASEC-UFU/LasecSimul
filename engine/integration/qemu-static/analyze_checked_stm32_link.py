"""Audit link integration, independent timing, immutable inputs and regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,zipfile
from collections import Counter
from pathlib import Path
from checked_link_oracle import normalized,verify

def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--root',type=Path,required=True);p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    root=Path(__file__).resolve().parents[3];items={};campaigns=[];proofs={};canonical={};frozen=[]
    for report in sorted(a.root.glob('arm-core-link-*.json')):
        result=json.loads(report.read_text());dist=report.with_suffix('');label=dist.name;final=label.endswith('-accepted')
        manifest=json.loads((dist/'prebuild-sources.json').read_text());members=json.loads((dist/'prebuild-source-members.json').read_text())
        assert manifest==result['sourceBindings'] and sha(dist/'prebuild-sources.zip')==result['sourceZipSha256']
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            for path,digest in manifest.items():
                assert hashlib.sha256(z.read(members[path])).hexdigest()==digest,path
                if final:assert sha(path)==digest,path
        for path,digest in result['preserved'].items():assert sha(path)==digest,path
        for name in ('prebuild-sources.json','prebuild-source-members.json','prebuild-objects.json'):items[label+'/'+name]=(dist/name).read_bytes()
        items[label+'/report.json']=report.read_bytes()
        for log in dist.glob('*.log'):items[label+'/'+log.name]=log.read_bytes()
        for i,run in enumerate(result['runs']):
            assert sha(dist/f'case-{i}.log')==run['logSha256']
            if final:
                assert run['passed'] and run['returncode']==0 and not run['timedOut']
                if run['kind']=='link' and run['clock']=='rational' and run['mode'] in ('update-clock', 'update-reset', 'update-trigger', 'update-gated', 'enable-trigger', 'enable-gated', 'reset-reset', 'compare-clock', 'oc1-gated', 'oc1-clock', 'oc2-clock', 'oc3-clock', 'oc4-clock', 'oc1-center-clock'):
                    trace=normalized(run);mode=run['mode']
                    if mode not in canonical:canonical[mode]=trace;proofs[mode]=verify(trace,mode)
                    assert canonical[mode]==trace,(mode,run['origin'],run['rate'])
        if final:
            assert result['passed'] and len(result['runs'])==874
            assert Counter(r['kind'] for r in result['runs'])=={'etr-ip': 1, 'etr': 198, 'slave-ip': 1, 'slave': 124, 'center-ip': 1, 'center': 76, 'capture-ip': 1, 'capture': 54, 'pwm-ip': 1, 'pwm': 28, 'tick': 1, 'tick-oracle': 1, 'timer-ip': 1, 'timer': 16, 'clock-ip': 1, 'clock': 30, 'frequency': 14, 'rcc-ip': 1, 'rcc': 14, 'exti-ip': 1, 'exti': 14, 'gpio-ip': 1, 'gpio': 14, 'cold': 1, 'file-mcu': 16, 'ipc': 12, 'mcu': 18, 'continuous': 14, 'driver': 28, 'session': 14, 'scheduler': 1, 'legacy-mcu': 1, 'link-ip': 1, 'link': 174}
            for key in ('executables','linkInputs','etrInputs','slaveInputs','centerInputs','captureInputs','pwmInputs','timerInputs','clockInputs'):
                for artifact in result[key].values():assert sha(artifact['path'])==artifact['sha256']
            expected={(rate,mode,origin) for rate in ('1','1.5','2','2.5','3','0') for mode in ('update-clock', 'update-reset', 'update-trigger', 'update-gated', 'enable-trigger', 'enable-gated', 'reset-reset', 'compare-clock', 'oc1-gated', 'oc1-clock', 'oc2-clock', 'oc3-clock', 'oc4-clock', 'oc1-center-clock') for origin in (0,1234)}
            assert {(r['rate'],r['mode'],r['origin']) for r in result['runs'] if r['kind']=='link' and r['clock']=='rational' and r['mode'] in ('update-clock', 'update-reset', 'update-trigger', 'update-gated', 'enable-trigger', 'enable-gated', 'reset-reset', 'compare-clock', 'oc1-gated', 'oc1-clock', 'oc2-clock', 'oc3-clock', 'oc4-clock', 'oc1-center-clock')}==expected
            for name,digest in result['objects'].items():assert sha(name)==digest,name
        campaigns.append(dict(name=label,passed=result['passed'],cases=len(result['runs']),sha256=sha(report)))
        frozen.append(dict(path=str(dist/'prebuild-sources.zip'),sha256=result['sourceZipSha256'],distributed=False))
    assert any(c['name'].endswith('-accepted') for c in campaigns)
    models=[]
    for label in ('first','gated','switch','final'):
        dist=a.root/('arm-link-model-'+label);report=dist/'report.json';result=json.loads(report.read_text());assert len(result['commands'])==(3 if label in ('first','switch') else 13) and (result['passed'] or label in ('first','switch'))
        for row in result['sourceBindings']:
            assert sha(dist/'inputs'/row['path'])==row['sha256']
            if label=='final':assert sha(root/row['path'])==row['sha256'],row['path']
        for command in result['commands']:
            assert (command['returncode']==0 or label in ('first','switch')) and sha(dist/command['log'])==command['sha256']
            items['model-'+label+'/'+command['log']]=(dist/command['log']).read_bytes()
        if label not in ('first','switch'):assert 'failures=0 mms=8 sms=4 chronological=1' in (dist/'command-11.log').read_text()
        else:assert 'failures=1' in (dist/'command-02.log').read_text()
        items['model-'+label+'/report.json']=report.read_bytes();items['model-'+label+'/inputs.json']=(dist/'inputs.json').read_bytes();items['model-'+label+'/oracle.txt']=(dist/'oracle.txt').read_bytes()
        models.append(dict(name=label,sha256=sha(report),passed=result['passed']))
    compat=a.root/'arm-core-link-old-compat';old=json.loads((compat/'report.json').read_text())
    assert old['passed'] and old['historicalProvider'] and len(old['runs'])==2
    assert sha(old['dll'])==old['dllSha256'] and sha(old['executable'])==old['executableSha256']
    for i,run in enumerate(old['runs']):
        assert run['passed'] and run['returncode']==0 and 'startup=unsupported leases=retired' in run['output']
        assert sha(compat/f'case-{i}.log')==run['logSha256']
        items[f'old-provider/case-{i}.log']=(compat/f'case-{i}.log').read_bytes()
    items['old-provider/report.json']=(compat/'report.json').read_bytes()
    provider=json.loads((a.root/'arm-frequency-library.json').read_text());assert sha(provider['dll'])==provider['dllSha256']
    for name,digest in provider['sourceBindings'].items():assert sha(name)==digest,name
    items['provider.json']=(a.root/'arm-frequency-library.json').read_bytes()
    assert provider['dllSha256']==json.loads((a.root/'arm-core-link-accepted.json').read_text())['dllSha256']
    for name in ('analyze_checked_stm32_link.py','checked_link_oracle.py'):items[name]=Path(__file__).with_name(name).read_bytes()
    archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'x',zipfile.ZIP_DEFLATED) as z:
        for name,data in items.items():z.writestr(name,data)
    summary=dict(passed=True,scope='experimental metadata TRGO/ITR group through Core circuits; nominal simultaneous-kernel ordering and one-cycle reset relay, no MSM/TRC or silicon/throughput acceptance',campaigns=campaigns,models=models,historicalCompatibility=dict(passed=True,cases=2,sha256=sha(compat/'report.json')),timingProofs=proofs,sourceArchives=frozen,providerSha256=provider['dllSha256'],evidence=dict(path=str(archive),sha256=sha(archive),members=len(items)))
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(summary,indent=2)+'\n');print(json.dumps(summary,indent=2))
if __name__=='__main__':main()
