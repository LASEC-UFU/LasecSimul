"""Verify and archive sampled native evidence, excluding binaries and telemetry.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from test_service_api import sha
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();read=lambda f:json.loads(Path(f).read_text())
    paths={name:root/folder/'report.json' for name,folder in dict(source='source-v5',native='native-v3',campaign='campaign-v4').items()}
    reports={name:read(file) for name,file in paths.items()}
    for name,report in reports.items():
        assert report['passed'],name
        for group in ('inputs','protected','artifacts','generated','sourceFiles'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
        for row in report.get('commands',[]):
            assert row['returncode']==0,(name,row['name'])
            if 'sha256' in row:assert sha(row['log'])==row['sha256']
    native=reports['native'];campaign=reports['campaign']
    assert set(native['rebuiltUnitsPerVariant'].values())=={5}
    for variant in ('fast','stride-sixty-one'):verify(read(root/'native-v3'/variant/'report.json'))
    assert campaign['functionalProcesses']==6 and campaign['completeCpuRamClockAndMmioCompared']
    assert not campaign['throughputEvidence'] and not campaign['productionPromotion']
    reference=read(next(Path(f) for f in campaign['inputs'] if Path(f).parent.name=='minimum-4-campaign-v1'))
    baseline=read(next(row['candidate']['command'][-1] for row in reference['functional'] if row['backend']=='exclusive'))
    for row in campaign['commands']:
        if row['command'][-1].endswith('-state.json'):assert read(row['command'][-1])==baseline
    for row in campaign['results']:
        phases=row['profile']['phases'];assert len(phases)==54
        for key in ('calls','samples','ticks'):
            assert sum(phases[name][key] for name in ('futureMmioTcg','futureOtherTcg','normalMmioTcg','normalOtherTcg'))==phases['tcgExecute'][key]
        assert sum(value['calls'] for name,value in phases.items() if name.startswith('op') and name!='operationBegin')==phases['dispatchAll']['calls']
    # The superseded classifier must have been rejected; preserve its log.
    failed=root/'campaign-v2';assert not (failed/'report.json').exists()
    oldline=next(x for x in (failed/'fast-0.log').read_text().splitlines() if x.startswith('liveNativeProfile='))
    old=json.loads(oldline.split('=',1)[1])['phases']
    assert old['tcgExecute']['samples']>0 and not sum(old[name]['samples'] for name in ('futureMmioTcg','futureOtherTcg','normalMmioTcg','normalOtherTcg'))
    evidence=dict(passed=True,diagnosticOnly=True,throughputEvidence=False,productionPromotion=False,fullAuditComplete=False,
        processes=6,fullStateComparisonProcesses=2,untracedDiagnosticProcesses=4,phases=54,strides=[67,61],
        nativeUnitsRebuiltPerVariant=5,nativeUnitsReusedPerVariant=717,originalExportsPreserved=True,
        inclusiveNestedPhases=True,classificationInheritsTcgSampling=True,counterReconciliationRequired=True,
        rejectedClassifierPreserved=True,summaryNs=campaign['summaryNs'])
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def add(z,name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        for name,file in paths.items():
            add(z,name+'/report.json',file)
            for row in reports[name].get('commands',[]):add(z,name+'/logs/'+Path(row['log']).name,row['log'])
        for variant in ('fast','stride-sixty-one'):
            add(z,'native/'+variant+'/report.json',root/'native-v3'/variant/'report.json')
            for file in (root/'source-v5'/variant).iterdir():
                if file.suffix in ('.c','.h','.inc'):add(z,'source/'+variant+'/'+file.name,file)
        for name in ('parent-native.json','plan.json'):add(z,'source/'+name,root/'source-v5'/name)
        for file in (root/'campaign-v4').glob('*-state.json'):add(z,'campaign/states/'+file.name,file)
        for name in ('live_native_profile.h','prepare_live_native_profile.py','test_live_native_profile.py','publish_live_native_profile.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for folder in ('campaign-v1','campaign-v2'):
            for file in (root/folder).iterdir():
                if file.suffix in ('.json','.log'):add(z,'earlier/'+folder+'/'+file.name,file)
        for folder in ('source-v3','source-v4'):
            for name in ('report.json','plan.json','fast/live_native_profile.h','fast/arm_run.c'):
                add(z,'earlier/'+folder+'/'+name,root/folder/name)
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
