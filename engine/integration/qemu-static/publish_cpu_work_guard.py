# SPDX-License-Identifier: GPL-3.0-or-later
"""Seal empty-work admission, queue-race, corpus and paired IRQ evidence."""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from native_packet_sdk import sha,save
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.campaign.resolve();repo=Path(__file__).resolve().parents[3]
    reports={name:json.loads((root/path).read_text()) for name,path in {
        'experiment':'report.json','queue':'queue-admission-zero/report.json','corpus':'corpus/report.json','profile':'profile-v2 with spaces/report.json',
        'controls':'profile-v2-controls/report.json','compatibility':'profile-v1-compatibility/report.json','equivalence':'profile-equivalence.json','metadata':'metadata.json'}.items()}
    assert all(r['passed'] for r in reports.values())
    experiment=reports['experiment'];queue=reports['queue'];corpus=reports['corpus'];native=json.loads((root/'native-report.json').read_text());verify(native)
    assert len(experiment['performance'])==56 and len(queue['cases'])==32 and queue['negativeControls']==8 and len(corpus['runs'])==147
    assert len(reports['controls']['controls'])==13 and len(reports['compatibility']['controls'])==10
    assert corpus['providerSha256']==native['providerSha256']
    assert reports['equivalence']['nativeReportSha256']==sha(root/'native-report.json')
    before=root/'source/before-arm_slice.c';own=repo/'engine/cpu/tcg/arm_slice.c';candidate=root/'source/arm_slice.c'
    assert own.read_bytes()==candidate.read_bytes()
    historical=[]
    for report in reports.values():
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():
                if sha(file)!=digest:
                    assert Path(file)==own and sha(before)==digest,file
                    historical.append(dict(recordedPath=file,snapshot=str(before),sha256=digest,executed=False))
    payloads={}
    def add(name,file):payloads[name]=file.read_bytes()
    for name in ('report.json','native-report.json','commands.json','performance.json','closure.json','build-recipe.json','profile-equivalence.json','metadata.json'):
        add('experiment/'+name,root/name)
    for file in root.glob('*.log'):
        if file.name.startswith(('trace-','negative-','perf-')):add('experiment/'+file.name,file)
    add('before/arm_slice.c',before)
    for file in (root/'source/before-profile-v2').iterdir():add('before/'+file.name,file)
    for name in ('report.json','commands.json','cases.json','closure.json','arm_slice.c','arm-work-queue-probe.inc'):
        add('queue/'+name,root/'queue-admission-zero'/name)
    for file in (root/'queue-admission-zero').glob('case-*.log'):add('queue/'+file.name,file)
    for name in ('report.json','commands.json','runs.json'):
        add('corpus/'+name,root/'corpus'/name)
    for file in (root/'corpus').glob('*.log'):add('corpus/'+file.name,file)
    for binding in corpus['historicalSourceBindings']:add('historical/'+Path(binding['snapshot']).name,Path(binding['snapshot']))
    profile=root/'profile-v2 with spaces';descriptor=json.loads((profile/'owned-update.json').read_text())
    for name in ('owned-update.json','report.json'):add('profile-v2/'+name,profile/name)
    for row in descriptor['updates'].values():
        for field in ('payload','referencePayload'):add('profile-v2/'+row[field],profile/row[field])
    add('profile-v2-controls.json',root/'profile-v2-controls/report.json');add('profile-v1-compatibility.json',root/'profile-v1-compatibility/report.json')
    sources=('experiment_cpu_work_guard.py','test_cpu_work_guard.py','replay_arm_cache64_corpus.py','publish_cpu_work_guard.py',
        'arm-work-queue-probe.inc','native_owned_update.py','test_native_owned_update.py','verify_native_owned_build.py')
    for name in sources:add('after/engine/integration/qemu-static/'+name,Path(__file__).with_name(name))
    for name in ('engine/cpu/tcg/arm_slice.c','engine/tests/native_cpu_work_queue.cpp'):add('after/'+name,repo/name)
    for name,data in payloads.items():
        assert b'\0' not in data,name
        data.decode('utf-8')
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as target:
        for name,data in sorted(payloads.items()):target.writestr(name,data)
    save(a.output/'manifesto.json',dict(passed=True,archiveSha256=sha(archive),entries={name:hashlib.sha256(data).hexdigest() for name,data in sorted(payloads.items())},
        providerSha256=native['providerSha256'],statistics=experiment['statistics'],corpusProcesses=147,queueCases=32,queueNegativeControls=8,
        profileSha256=sha(profile/'owned-update.json'),profileControls=13,oldProfileControls=10,historicalSourceBindings=historical,
        promotedSourceFiles=['engine/cpu/tcg/arm_slice.c'],installedProviderReplaced=False,
        limits=['One native unit compiled, 721 protected objects reused; profile v2 payloads match, but no fresh 722-unit v2 build.',
                'Eight deterministic cross-thread arrivals, not exhaustive concurrent mapping/lifecycle stress.',
                'No ABI, grants, timer allowance, timestamps or replay semantics changed; IRQ100k remains below real time.',
                'Native restart/unload, whole product speed/soak, platforms/hardware, SDK/source/licensing/CI/distribution remain open.'],fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payloads),archiveSha256=sha(archive))))


if __name__=='__main__':main()
