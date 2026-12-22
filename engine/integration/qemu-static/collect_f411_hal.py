"""Verify real HAL traces, negative oracles and the immutable Core epoch.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,subprocess,zipfile
from pathlib import Path
from test_service_api import ROOT,sha,save
from checked_f411_hal_oracle import verify,field
from checked_f401_hal_oracle import verify as verify_f401

def main():
    if not __debug__:raise SystemExit('HAL evidence requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--accepted',type=Path,required=True)
    p.add_argument('--attempt',type=Path,action='append',default=[]);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    report=json.loads((a.accepted/'report.json').read_text());assert report['passed'] and len(report['cases'])==17
    epoch=json.loads((a.accepted/'epoch.json').read_text())
    for key in ('sources','external','protected'):
        for name,digest in epoch[key].items():assert sha(ROOT/name if key=='sources' else name)==digest,name
    vendor=json.loads((a.accepted/'vendor-inputs.json').read_text())
    for name,digest in vendor.items():assert sha(ROOT/name)==digest,name
    traces={};baseline=None;baseline_text=None
    for factor in ('1','1.5','2','2.5','3','0'):
        for origin in ('0','123456789'):
            name='f411-hal-'+factor+'-'+origin;text=(a.accepted/(name+'.log')).read_text()
            result=verify(dict(output=text,mode='normal',clock='rational'))
            trace={key:field(text,key) for key in ('halRam','halEdges','halWrites','halControl','halClock')}
            if baseline is None:baseline=trace;baseline_text=text
            assert trace==baseline,('factor/origin trace changed',name)
            traces[name]=result
    for mode in ('stop','bad-flash','bad-vos','bad-gpio-byte','bad-flash-byte'):
        name='f411-hal-'+mode;traces[name]=verify(dict(output=(a.accepted/(name+'.log')).read_text(),mode=mode,clock='rational'))
    traces['unsupported']=verify(dict(output=(a.accepted/'f411-hal-unsupported.log').read_text(),mode='unsupported',clock='legacy'))
    reference=(a.accepted/'reference-f401-hal.log').read_text();verify_f401(dict(output=reference,mode='normal',clock='rational'))
    mutations={
        'clock':baseline_text.replace('halClock=100000000@','halClock=99999999@'),
        'control':baseline_text.replace('halControl=1795,49152,4106','halControl=1795,32768,4106'),
        'ram':baseline_text.replace('halRam=1092412993,','halRam=1092412992,'),
        'gpio':baseline_text.replace('0:2:24:8192:','0:1:24:8192:'),
        'flash':baseline_text.replace('10:0:0:3:1@','10:0:0:2:1@'),
        'edge':baseline_text.replace('halEdges=1@','halEdges=0@')}
    controls={}
    for name,text in mutations.items():
        assert text!=baseline_text,name
        try:verify(dict(output=text,mode='normal',clock='rational'))
        except AssertionError:controls[name]=dict(rejected=True)
        else:raise AssertionError(('negative oracle accepted',name))
    save(a.accepted/'oracle-results.json',dict(passed=True,traces=traces,negativeControls=controls,referenceF401=True))
    a.output.mkdir(parents=True,exist_ok=False);entries={}
    with zipfile.ZipFile(a.output/'evidence.zip','w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        def add(source,name):
            data=source.read_bytes();assert b'\x00' not in data;z.writestr(name,data);entries[name]=sha(source)
        for source in sorted(a.accepted.rglob('*')):
            rel=source.relative_to(a.accepted)
            if source.is_file() and rel.parts[0]!='build' and source.suffix in ('.json','.log','.txt','.py'):add(source,'accepted/'+rel.as_posix())
        for i,folder in enumerate(a.attempt):
            assert folder.is_dir(),folder
            for source in sorted(folder.glob('*')):
                if source.is_file() and source.suffix in ('.json','.log','.txt','.py'):add(source,f'attempt-{i}/'+source.name)
        add(Path(__file__),'collector.py')
        add(Path(__file__).with_name('checked_f411_hal_oracle.py'),'oracle.py')
        add(Path(__file__).with_name('checked_f401_hal_oracle.py'),'reference-oracle.py')
    changes=subprocess.check_output(['git','diff','--name-only'],cwd=ROOT,text=True).splitlines()+subprocess.check_output(['git','ls-files','--others','--exclude-standard'],cwd=ROOT,text=True).splitlines()
    save(a.output/'manifesto.json',dict(passed=True,head=epoch['head'],providerSha256=report['providerSha256'],nativeRebuilt=False,
        coreFreshBuild=True,normalCases=12,guardCases=4,stopCases=1,unsupportedCases=1,referenceF401Cases=1,ipSuites=3,
        equalFactorAndOriginTraces=True,negativeOracleRejections=6,profileSha256=report['profileSha256'],
        published={name:sha(ROOT/name) for name in changes if name in epoch['sources']},protected=epoch['protected'],vendorInputs=vendor,
        accepted=str(a.accepted.resolve()),supersededAttempts=[str(path.resolve()) for path in a.attempt],entries=entries,
        evidenceSha256=sha(a.output/'evidence.zip'),binaries={p.name:sha(p) for p in (a.accepted/'build').glob('*.exe')}))
    print(json.dumps(dict(passed=True,evidenceSha256=sha(a.output/'evidence.zip'),normalCases=12,negativeControls=6)))
if __name__=='__main__':main()
