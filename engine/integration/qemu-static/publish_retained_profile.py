"""Verify and publish retained owner-phase diagnostics, never throughput.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
from zipfile import ZipFile,ZIP_DEFLATED
from test_context_retirement import verify


def sha(file):return hashlib.sha256(Path(file).read_bytes()).hexdigest()
def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();folder=root/'profile-campaign-v1';campaign=read(folder/'report.json');native=read(root/'profile-native-v2/report.json')
    assert campaign['passed'] and len(campaign['functional'])==2 and not campaign['measurements'] and campaign['registerSnapshotCompared']
    for group in ('inputs','protected'):
        for file,digest in campaign[group].items():assert sha(file)==digest,file
    assert native['passed'] and native['rebuiltUnitsPerVariant']=={'profile':3};verify(read(root/'profile-native-v2/profile/report.json'))
    for group in ('generated','artifacts'):
        for file,digest in native[group].items():assert sha(file)==digest,file
    for command in campaign['commands']:
        assert not command['returncode'] and sha(command['log'])==command['sha256']
        if 'stateSha256' in command:assert sha(folder/(command['name']+'-state.json'))==command['stateSha256']
    text=(folder/'functional-exclusive-candidate.log').read_text(encoding='utf-8');phases={}
    for name,calls,ns in re.findall(r'^retainedPhase=(\w+),calls:(\d+),totalNs:(\d+)$',text,re.M):
        assert name not in phases
        phases[name]=dict(calls=int(calls),totalNs=int(ns),meanNs=int(ns)/int(calls))
    assert set(phases)=={'frame','memory','abort','origin','current','check','apply'} and all(row['calls']>=20000 for row in phases.values())
    evidence=dict(passed=True,phases=phases,functionalProcesses=4,fullRamMmioCompared=True,registerClockSnapshotsCompared=True,
        clockUnitsNs=1000,profileOnly=True,throughputEvidence=False,entireIrqCostCovered=False,productionPromotion=False,fullAuditComplete=False)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def add(z,name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in entries
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        for file in folder.iterdir():
            if file.suffix in ('.json','.log'):add(z,'campaign/'+file.name,file)
        add(z,'native/report.json',root/'profile-native-v2/report.json');add(z,'native/profile/report.json',root/'profile-native-v2/profile/report.json')
        for file in native['generated']:
            path=Path(file)
            if path.suffix in ('.c','.h','.inc','.def'):add(z,path.relative_to(root).as_posix(),path)
        for file in (root/'profile-native-v2').glob('*.log'):add(z,'native/logs/'+file.name,file)
        for name in ('plan.json','report.json'):add(z,'preparation/'+name,root/'profile-source-v2'/name)
        for name in ('prepare_retained_profile.py','publish_retained_profile.py'):add(z,'tools-current/'+name,Path(__file__).with_name(name))
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,phases=phases,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
