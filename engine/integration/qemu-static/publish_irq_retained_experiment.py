"""Publish the verified static IRQ pilot and paired measurements as text.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
from zipfile import ZipFile,ZIP_DEFLATED
from test_context_retirement import verify


def sha(file):return hashlib.sha256(Path(file).read_bytes()).hexdigest()
def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','candidate','baseline','native','campaign','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--native-variant',choices=('full-flush','selective','pooled'),default='full-flush')
    a=p.parse_args();experiment=a.experiment.resolve();candidate=read(a.candidate);baseline=read(a.baseline);campaign=read(a.campaign);native=read(a.native)
    assert candidate['passed'] and candidate['retainedPrefixExperiment'] and candidate['currentCoreObjectGraph'] and not candidate['productionPromotion']
    assert baseline['passed'] and baseline['currentCoreObjectGraph'] and campaign['passed'] and campaign['registerSnapshotCompared']
    assert len(campaign['functional'])==2 and len(campaign['measurements'])==28 and len(campaign['commands'])==32
    for report in (candidate,baseline,campaign):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    assert native['passed'];verify(read(a.native.parent/'fast/report.json'))
    for file,digest in native['artifacts'].items():assert sha(file)==digest,file
    for command in campaign['commands']:
        assert command['returncode']==0 and sha(command['log'])==command['sha256']
        if 'stateSha256' in command:assert sha(Path(command['log']).with_name(command['name']+'-state.json'))==command['stateSha256']
    recomputed={}
    for backend in ('exclusive','service'):
        ratios=[];factors=[]
        for pair in range(7):
            rows={row['variant']:row for row in campaign['measurements'] if row['pair']==pair and row['backendName']==backend}
            assert set(rows)=={'candidate','baseline'}
            ratios.append(rows['candidate']['achievedFactor']/rows['baseline']['achievedFactor']);factors.append(rows['candidate']['achievedFactor'])
        recomputed[backend]=dict(medianPairedRatio=statistics.median(ratios),candidateMedian=statistics.median(factors))
    assert recomputed==campaign['statistics']
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def add(z,name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in entries
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    evidence=dict(passed=True,functionalProcesses=4,measuredWindows=28,statistics=recomputed,
        fullRamMmioCompared=True,registerClockSnapshotsCompared=True,guestReplayDuringApply=False,
        closedStaticFixtureOnly=True,asynchronousRecovery=False,observerClosureCertified=False,
        nativeVariant=a.native_variant,productionPromotion=False,target3xAchieved=False,fullAuditComplete=False)
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        for label,report,file in [('candidate',candidate,a.candidate),('baseline',baseline,a.baseline)]:
            add(z,label+'/report.json',file)
            for source in report['artifacts']:
                path=Path(source)
                if path.suffix in ('.cpp','.h','.hpp','.inc','.log'):add(z,label+'/'+path.name,path)
        for file in a.campaign.parent.iterdir():
            if file.suffix in ('.json','.log'):add(z,'campaign/'+file.name,file)
        for name in ('irq-candidate-v1','irq-candidate-v2','irq-functional-v1','irq-functional-v2'):
            folder=experiment/name
            for file in folder.iterdir():
                if file.suffix in ('.json','.log','.cpp','.h','.hpp','.inc'):add(z,'earlier/'+name+'/'+file.name,file)
        add(z,'native/report.json',a.native);add(z,'native/fast/report.json',a.native.parent/'fast/report.json')
        for name in ('build_irq_retained_experiment.py','retained_frontier.hpp','test_irq_retained_experiment.py','publish_irq_retained_experiment.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):
            add(z,'pending-core-inputs/'+name,Path(__file__).resolve().parents[3]/'core/src'/name)
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive),statistics=recomputed)))


if __name__=='__main__':main()
