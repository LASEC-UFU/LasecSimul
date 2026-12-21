"""Audit capture integration, independent timing, immutable inputs and regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,zipfile
from pathlib import Path
from checked_capture_oracle import normalized,verify

def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--root',type=Path,required=True);p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    root=Path(__file__).resolve().parents[3];items={};campaigns=[];proofs={};canonical={};frozen=[]
    for report in sorted(a.root.glob('arm-core-capture-*.json')):
        result=json.loads(report.read_text());dist=report.with_suffix('');label=dist.name;final=label.endswith('-final')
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
                if run['kind']=='capture' and run['clock']=='rational' and run['mode'] in ('normal','filter','prescale','over'):
                    trace=normalized(run);mode=run['mode']
                    proof=verify(trace,mode)
                    if mode not in canonical:canonical[mode]=trace;proofs[mode]=proof
                    assert canonical[mode]==trace,(mode,run['origin'],run['rate'])
        if final:
            assert result['passed'] and len(result['runs'])==298
            expected={(rate,mode,origin) for rate in ('1','1.5','2','2.5','3','0') for mode in ('normal','filter','prescale','over') for origin in (0,1234)}
            assert {(r['rate'],r['mode'],r['origin']) for r in result['runs'] if r['kind']=='capture' and r['clock']=='rational' and r['mode'] in ('normal','filter','prescale','over')}==expected
            for name,digest in result['objects'].items():assert sha(name)==digest,name
        campaigns.append(dict(name=label,passed=result['passed'],cases=len(result['runs']),sha256=sha(report)))
        frozen.append(dict(path=str(dist/'prebuild-sources.zip'),sha256=result['sourceZipSha256'],distributed=False))
    assert any(c['name'].endswith('-final') for c in campaigns)
    models=[]
    for label in ('first','final','accepted'):
        dist=a.root/('arm-capture-model-'+label);report=dist/'report.json';result=json.loads(report.read_text());assert result['passed'] and len(result['commands'])==9
        for row in result['sourceBindings']:
            assert sha(dist/'inputs'/row['path'])==row['sha256']
            if label=='accepted':assert sha(root/row['path'])==row['sha256'],row['path']
        for command in result['commands']:
            assert command['returncode']==0 and sha(dist/command['log'])==command['sha256']
            items['model-'+label+'/'+command['log']]=(dist/command['log']).read_bytes()
        assert 'checks=6377 failures=0' in (dist/'command-07.log').read_text()
        items['model-'+label+'/report.json']=report.read_bytes();items['model-'+label+'/inputs.json']=(dist/'inputs.json').read_bytes();items['model-'+label+'/oracle.txt']=(dist/'oracle.txt').read_bytes()
        models.append(dict(name=label,sha256=sha(report),passed=True))
    compat=a.root/'arm-core-capture-old-compat';old=json.loads((compat/'report.json').read_text())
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
    assert provider['dllSha256']==json.loads((a.root/'arm-core-capture-final.json').read_text())['dllSha256']
    for name in ('analyze_checked_stm32_capture.py','checked_capture_oracle.py'):items[name]=Path(__file__).with_name(name).read_bytes()
    archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'x',zipfile.ZIP_DEFLATED) as z:
        for name,data in items.items():z.writestr(name,data)
    summary=dict(passed=True,scope='experimental nominal input capture via accepted Core electrical state; no full-board or throughput acceptance',campaigns=campaigns,models=models,historicalCompatibility=dict(passed=True,cases=2,sha256=sha(compat/'report.json')),timingProofs=proofs,sourceArchives=frozen,providerSha256=provider['dllSha256'],evidence=dict(path=str(archive),sha256=sha(archive),members=len(items)))
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(summary,indent=2)+'\n');print(json.dumps(summary,indent=2))
if __name__=='__main__':main()
