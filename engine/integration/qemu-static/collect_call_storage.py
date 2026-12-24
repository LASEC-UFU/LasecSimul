"""Publish the private call-storage experiment and its non-promotion decision.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import statistics
import subprocess
from zipfile import ZIP_DEFLATED,ZipFile
from test_service_api import ROOT,sha,save
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('experiment','baseline','native','output'):p.add_argument('--'+key,type=Path,required=True)
    a=p.parse_args()
    for key in ('experiment','baseline','native','output'):setattr(a,key,getattr(a,key).resolve())
    trial,baseline,native=[json.loads(getattr(a,k).read_text(encoding='utf-8')) for k in ('experiment','baseline','native')]
    assert trial['passed'] and baseline['passed'] and baseline['smoke'] and native['passed'];verify(native)
    assert trial['nativeUnitsRebuilt']==1 and trial['nativeUnitsReused']==915 and not trial['fullNativeRebuild']
    assert trial['dependencyClosureVerified'] and trial['clientCases']==20 and trial['irqPairs']==14
    assert not trial['productionChanged'] and not trial['grantsChanged'] and not trial['fullAuditComplete']
    assert trial['sizes']=={'original':240,'compact':88} and baseline['providerSha256']==native['providerSha256']
    for record,groups in ((trial,('inputs','generated','artifacts')),(baseline,('inputs',))):
        for group in groups:
            for name,digest in record[group].items():assert sha(name)==digest,name
    assert len(trial['commands'])==53 and all(c['returncode']==0 for c in trial['commands'])
    clients=[c for c in trial['commands'] if c['name'].startswith('client-')];assert len(clients)==20
    rows=trial['runs'];assert len(rows)==28 and {(r['repeat'],r['variant']) for r in rows}=={(i,v) for i in range(14) for v in ('baseline','compact')}
    for row in rows:
        assert row['passed'] and row['interrupts']==10000 and row['affinityRestored'] and not row['profileEnabled']
        assert row['requestedFactor']==0 and row['warmupNs']==100000000 and row['measuredVirtualNs']==100000000 and row['irqHz']==100000
    # Bind the unchanged type-probe headers to the indexed files and the frozen
    # native copies. The measured provider's real dependency scan was checked
    # before compilation, separately from this type-only diagnostic.
    names=['engine/cpu/include/lqemu/'+n for n in ('cpu_checked.h','cpu_idle.h','cpu_clock.h','cpu.h')]+['engine/core/include/lqemu/time.h']
    header_binding={}
    for name in names:
        current=ROOT/name;indexed=subprocess.check_output(['git','show','HEAD:'+name],cwd=ROOT)
        suffix='/native/src-module/include/lqemu/time.h' if name=='engine/core/include/lqemu/time.h' else '/project/'+name
        matches=[Path(n) for n in native['sourceHashes'] if n.replace('\\','/').endswith(suffix)];assert len(matches)==1,name
        normalize=lambda raw:raw.replace(b'\r\n',b'\n')
        assert normalize(current.read_bytes())==normalize(indexed)==normalize(matches[0].read_bytes()),name
        header_binding[name]=dict(indexedNormalizedEqual=True,currentSha256=sha(current),nativePath=str(matches[0]),nativeSha256=sha(matches[0]))
    paired=[]
    for i in range(14):
        pair={r['variant']:r for r in rows if r['repeat']==i}
        paired.append(dict(repeat=i,ratio=pair['compact']['achievedFactor']/pair['baseline']['achievedFactor']))
    stats={}
    for block in (0,1):
        med={v:statistics.median(r['achievedFactor'] for r in rows if r['repeat']//7==block and r['variant']==v) for v in ('baseline','compact')}
        assert med==trial['medians'][str(block)];stats[str(block)]=dict(**med,percentChange=100*(med['compact']/med['baseline']-1))
    assert all(abs(s['percentChange'])<5 for s in stats.values())
    # The experiment cannot silently become a production change.
    source=ROOT/'engine/cpu/tcg/arm_engine.c';indexed=subprocess.check_output(['git','show','HEAD:engine/cpu/tcg/arm_engine.c'],cwd=ROOT)
    assert source.read_bytes().replace(b'\r\n',b'\n')==indexed.replace(b'\r\n',b'\n')
    assert 'union {' not in source.read_text(encoding='utf-8').split('typedef struct Call {')[1].split('} Call;')[0]
    payload={}
    def add(name,path):
        raw=Path(path).read_bytes();raw.decode('utf-8');assert b'\0' not in raw and name not in payload,name;payload[name]=raw
    for label in ('experiment','baseline','native'):add('reports/'+label+'.json',getattr(a,label))
    for name in ('change.json','closure.json','sizes.json','host.json','runs.json'):add('reports/'+name,a.experiment.parent/name)
    for name in ('arm_engine.c','sizes.c'):add('generated/'+name,a.experiment.parent/name)
    for record,folder,label in ((trial,a.experiment.parent,'experiment'),(baseline,a.baseline.parent,'baseline')):
        for command in record['commands']:
            path=folder/command['log'];assert sha(path)==command['logSha256'];add('logs/'+label+'/'+path.name,path)
    for name in ('inputs.json','host-before.json','host-after.json'):add('reports/baseline-'+name,a.baseline.parent/name)
    for name in ('benchmark_checked_irq.py.txt','core_checked_irq_bench.cpp.txt','checked_irq.S.txt'):add('source/executed/'+name,a.baseline.parent/name)
    for name in ('experiment_call_storage.py','collect_call_storage.py'):add('source/published/'+name,ROOT/'engine/integration/qemu-static'/name)
    for name in ('prepare_provider_resources.py','test_context_retirement.py','test_service_api.py'):add('source/helpers/'+name,ROOT/'engine/integration/qemu-static'/name)
    # These first attempts stopped in the independent type probe, before the
    # candidate's native compilation. Keep their actual commands and errors.
    root=a.experiment.parent.parent
    for label in ('compact-experiment','compact-experiment-includes'):
        folder=root/label;commands=json.loads((folder/'commands.json').read_text(encoding='utf-8'))
        assert len(commands)==1 and commands[0]['returncode']==1
        log=folder/commands[0]['log'];assert sha(log)==commands[0]['logSha256'] and 'lqemu/time.h' in log.read_text(encoding='utf-8')
        add('diagnostic/'+label+'/commands.json',folder/'commands.json');add('diagnostic/'+label+'/build-size-probe.log',log)
    add('diagnostic/runner-after-first-include-fix.py',root/'experiment-after-include-fix.py')
    out=a.output;out.mkdir(parents=True,exist_ok=False);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as z:
        for name,raw in sorted(payload.items()):z.writestr(name,raw)
    save(out/'manifesto.json',dict(passed=True,scope='Private ARM operation-storage comparison, not promoted: 240 to 88 bytes, same grants and exact IRQ counts',
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),stats=stats,pairs=paired,compactFasterPairs=sum(r['ratio']>1 for r in paired),
        clientCases=20,irqPairs=14,measuredWindows=28,irqsPerWindow=10000,ownerCpu=4,profilingInMeasuredWindows=False,
        sizeBytes=trial['sizes'],typeProbeHeaderBinding=header_binding,nativeUnitsRebuilt=1,nativeUnitsReused=915,
        productionChanged=False,promoted=False,fullNativeRebuild=False,fullCorpusAccepted=False,licensingApproved=False,
        historicalRegressionResolved=False,globalSpeedAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),stats=stats,compactFasterPairs=sum(r['ratio']>1 for r in paired))))


if __name__=='__main__':main()
