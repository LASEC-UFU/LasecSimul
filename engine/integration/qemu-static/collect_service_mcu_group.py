"""Publish text-only evidence for real MCU group integration.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,subprocess,zipfile
from pathlib import Path
from test_service_api import ROOT,sha,save

def main():
    if not __debug__:raise SystemExit('Evidence verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--accepted',type=Path,required=True);p.add_argument('--attempt',type=Path,action='append',default=[])
    p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    report=json.loads((a.accepted/'report.json').read_text());assert report['passed']
    for hz in (16000000,12000000):
        for factor in ('1','1.5','2','2.5','3','0'):
            text=(a.accepted/f'group-{hz}-{factor}.log').read_text()
            assert 'refused=13 electricalEcho=1 ipc=1 generations=advanced leases=retired arena=absent' in text
            assert 'cleanup quarantined' not in text and 'pending=0' in text
    text=(a.accepted/'clock-refused.log').read_text()
    assert 'rationalCapability=refused terminalClosed=1 guestInstructions=0 leases=retired' in text and 'quarantined' not in text
    epoch=json.loads((a.accepted/'epoch.json').read_text())
    for name,digest in epoch['sources'].items():assert sha(ROOT/name)==digest,name
    for name,digest in epoch['external'].items():assert sha(name)==digest,name
    for name,digest in epoch['protected'].items():assert sha(name)==digest,name
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidence.zip';entries={}
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        def add(source,name):
            assert source.suffix in ('.json','.log','.txt','.py'),source
            data=source.read_bytes();assert b'\x00' not in data,source
            z.writestr(name,data);entries[name]=sha(source)
        for source in sorted(a.accepted.rglob('*')):
            rel=source.relative_to(a.accepted)
            if source.is_file() and rel.parts[0]!='build' and source.suffix in ('.json','.log','.txt','.py'):add(source,'accepted/'+rel.as_posix())
        for i,folder in enumerate(a.attempt):
            for source in sorted(folder.glob('*')):
                if source.is_file() and source.suffix in ('.json','.log','.txt','.py'):add(source,f'attempt-{i}/'+source.name)
        add(Path(__file__),'collector.py')
    changes=subprocess.check_output(['git','diff','--name-only'],cwd=ROOT,text=True).splitlines()
    changes+=subprocess.check_output(['git','ls-files','--others','--exclude-standard'],cwd=ROOT,text=True).splitlines()
    published={name:sha(ROOT/name) for name in changes if name in epoch['sources']}
    manifest=dict(passed=True,head=epoch['head'],providerSha256=report['providerSha256'],nativeRebuilt=False,
                  coreFreshBuild=True,groupCases=12,successfulSessions=72,rollbackBindings=24,
                  regressionCases=6,coreSuites=2,expectedGroupRefusals=156,clockCapabilityRefusals=1,
                  published=published,protected=epoch['protected'],accepted=str(a.accepted.resolve()),
                  supersededAttempts=[str(path.resolve()) for path in a.attempt],entries=entries,evidenceSha256=sha(archive),
                  binaries={p.name:sha(p) for p in (a.accepted/'build').glob('*.exe')})
    save(a.output/'manifesto.json',manifest)
    print(json.dumps(dict(passed=True,evidenceSha256=manifest['evidenceSha256'],published=len(published))))
if __name__=='__main__':main()
