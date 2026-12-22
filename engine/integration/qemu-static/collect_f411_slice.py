"""Publish the finite F411 slice's own text and verified input hashes.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,subprocess,sys,zipfile
from pathlib import Path
from test_service_api import ROOT,sha,save
def main():
    if not __debug__:raise SystemExit('Evidence verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--accepted',type=Path,required=True)
    p.add_argument('--attempt',type=Path,action='append',default=[]);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    report=json.loads((a.accepted/'report.json').read_text());assert report['passed'] and len(report['cases'])==24
    epoch=json.loads((a.accepted/'epoch.json').read_text())
    for key in ('sources','external','protected'):
        for name,digest in epoch[key].items():assert sha(ROOT/name if key=='sources' else name)==digest,name
    for factor in ('1','1.5','2','2.5','3','0'):
        for mode in ('service','exclusive'):
            text=(a.accepted/f'f411-{mode}-{factor}.log').read_text()
            assert 'irqSlots=86 priorityBits=4 pads=36 rccGates=1 exti0=2 pc13=high,low observations=3 arena=absent leases=retired' in text
            assert 'quarantined' not in text
        for kind in ('gpio','exti'):
            text=(a.accepted/f'f411-{kind}-{factor}.log').read_text();assert 'leases=retired' in text and 'quarantined' not in text
    sys.path.insert(0,str(ROOT/'engine/tools'));from compile_chip import compile_descriptor
    data,rows=compile_descriptor(ROOT/'engine/chips/stm32f411ce.xml',3)
    assert data==(a.accepted/'stm32f411ce.lqchip').read_bytes()
    save(a.accepted/'profile.json',dict(format=3,sha256=report['profileSha256'],records={key:len(value) for key,value in rows.items()}))
    a.output.mkdir(parents=True,exist_ok=False);entries={}
    with zipfile.ZipFile(a.output/'evidence.zip','w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        def add(source,name):
            data=source.read_bytes();assert b'\x00' not in data;z.writestr(name,data);entries[name]=sha(source)
        for source in sorted(a.accepted.rglob('*')):
            rel=source.relative_to(a.accepted)
            if source.is_file() and rel.parts[0]!='build' and source.suffix in ('.json','.log','.txt','.py'):add(source,'accepted/'+rel.as_posix())
        for i,folder in enumerate(a.attempt):
            for source in sorted(folder.glob('*')):
                if source.is_file() and source.suffix in ('.json','.log','.txt','.py'):add(source,f'attempt-{i}/'+source.name)
        add(Path(__file__),'collector.py')
    changes=subprocess.check_output(['git','diff','--name-only'],cwd=ROOT,text=True).splitlines()+subprocess.check_output(['git','ls-files','--others','--exclude-standard'],cwd=ROOT,text=True).splitlines()
    save(a.output/'manifesto.json',dict(passed=True,head=epoch['head'],providerSha256=report['providerSha256'],nativeRebuilt=False,
        coreFreshBuild=True,cases=24,profileSha256=report['profileSha256'],published={name:sha(ROOT/name) for name in changes if name in epoch['sources']},
        protected=epoch['protected'],accepted=str(a.accepted.resolve()),supersededAttempts=[str(path.resolve()) for path in a.attempt],
        entries=entries,evidenceSha256=sha(a.output/'evidence.zip'),binaries={p.name:sha(p) for p in (a.accepted/'build').glob('*.exe')}))
    print(json.dumps(dict(passed=True,cases=24,evidenceSha256=sha(a.output/'evidence.zip'))))
if __name__=='__main__':main()
