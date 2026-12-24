"""Collect canonical clock source, exact-ordering and integration evidence.
SDK bodies, the native bridge body and all binary payloads stay private.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED,ZipFile
from test_context_retirement import verify
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('root','hal','pairs','output'):p.add_argument('--'+key,type=Path,required=True)
    a=p.parse_args()
    for key in ('root','hal','pairs','output'):setattr(a,key,getattr(a,key).resolve())
    root=a.root;packet=root/'relocated source packet';change=json.loads((packet/'clock-compare-change.json').read_text(encoding='utf-8'))
    paths={'contract':root/'contract replayable fixed/report.json','core':root/'core integration verified/report.json','native':root/'native full build/report.json',
        'native-before':Path(change['baselineNative']),'hal':a.hal,'pairs':a.pairs,'coff':root/'coff identity/report.json','metadata':root/'provider-metadata.json'}
    reports={k:json.loads(v.read_text(encoding='utf-8')) for k,v in paths.items()};assert all(r['passed'] for r in reports.values())
    contract,core,native,old,hal,pairs,coff,metadata=[reports[k] for k in ('contract','core','native','native-before','hal','pairs','coff','metadata')]
    verify(native);verify(old)
    assert native['sourceUnits']==916 and not native['nativeObjectReuse'] and native['sourceTreeRelocated']
    assert contract['cases']==200448 and contract['comparisons']==1202688 and contract['zeroCycleChecks']==41208 and len(contract['negativeControls'])==3
    assert contract['baselineRef']=='7f1ee6ff75434bc961c7ce8d7ec75a99f97e5110'
    history=json.loads((root/'contract-source-history.json').read_text(encoding='utf-8'));aliases={}
    for entry in history['records']:
        assert sha(entry['report'])==entry['reportSha256'] and sha(entry['snapshot'])==entry['snapshotSha256']
        report=json.loads(Path(entry['report']).read_text(encoding='utf-8'));assert report['inputs'][entry['source']]==entry['snapshotSha256']
        aliases[(entry['source'],entry['snapshotSha256'])]=entry['snapshot']
    assert sha(history['publishedSource'])==history['publishedSha256']
    def validate(record,groups):
        for group in groups:
            for name,digest in record.get(group,{}).items():
                if sha(name)!=digest:assert (name,digest) in aliases and sha(aliases[(name,digest)])==digest,name
    for record in (contract,core,hal,pairs):validate(record,('inputs','external','protected','artifacts','tools'))
    original_contract=json.loads(Path(change['contract']).read_text(encoding='utf-8'));assert sha(change['contract'])==change['contractSha256']
    validate(original_contract,('inputs','artifacts'))
    assert original_contract['candidateSha256']==contract['candidateSha256']==sha(ROOT/'engine/core/src/time.c')
    assert original_contract['embeddedPrefix']==contract['embeddedPrefix'] and original_contract['bridgeSha256']==contract['bridgeSha256']
    for name,digest in change['inputs'].items():assert sha(name)==digest,name
    recipe=json.loads((packet/'recipe.json').read_text(encoding='utf-8'));before=json.loads((Path(change['baselinePacket'])/'recipe.json').read_text(encoding='utf-8'))
    assert sha(packet/'recipe.json')==change['recipeSha256']==native['recipeSha256'] and recipe['units']==before['units'] and len(recipe['files'])==2099
    key=change['changedFile'];assert [n for n in before['files'] if before['files'][n]!=recipe['files'][n]]==[key]
    assert sha(packet/'replay.py')==recipe['replaySha256']==before['replaySha256']
    canonical=(ROOT/'engine/core/src/time.c').read_bytes();generated=(packet/key).read_bytes();prior=(Path(change['baselinePacket'])/key).read_bytes();marker=b'\n/* Rational timeline bridge'
    assert generated==canonical+marker+prior.split(marker,1)[1]
    assert hashlib.sha256(marker+prior.split(marker,1)[1]).hexdigest()==change['nativeBridgeSha256']
    assert native['providerSha256']==core['providerSha256']==hal['providerSha256']
    assert len(core['runs'])==80 and len(hal['cases'])==67 and core['normalizedCommonObjects']==80
    assert sum(r['kind']=='arduino' for r in core['runs'])==48 and sum(r.get('epochs',0) for r in core['runs'])==96
    assert all(r['baselineTraceEqual'] for r in hal['cases']) and all(r.get('traceEqual',True) for r in core['runs'])
    assert coff['commonRawEqual']==core['unchangedCommonObjects']==0 and coff['commonNormalizedEqual']==80 and len(coff['bridgeNormalizedChanged'])==1
    assert not coff['originalsModified'] and not coff['normalizedObjectsLinked'] and sha(coff['tool'])==coff['toolSha256']
    assert pairs['windows']==56 and pairs['compositions']==4 and len(pairs['rows'])==56
    assert {(r['repeat'],r['core'],r['native']) for r in pairs['rows']}=={(i,c,n) for i in range(14) for c in ('old','new') for n in ('old','new')}
    assert all(r['interrupts']==10000 and r['affinityRestored'] and not r['profileEnabled'] for r in pairs['rows'])
    assert metadata['resourceObjectUnchanged'] and len(metadata['data']['after']['exports'])==203 and metadata['data']['before']['exports']==metadata['data']['after']['exports']
    assert sha(metadata['tool'])==metadata['toolSha256']
    payload={}
    def add(name,path):
        raw=Path(path).read_bytes();raw.decode('utf-8');assert b'\0' not in raw and name not in payload,name;payload[name]=raw
    for label,path in paths.items():add('reports/'+label+'.json',path)
    for name in ('recipe.json','recipe.sha256','replay.py','clock-compare-change.json'):add('packet/'+name,packet/name)
    add('reports/native-prebuild.json',root/'native full build/prebuild.json')
    for name in ('sourceHashes','dependencies','units','recipeSha256'):
        pre=json.loads((root/'native full build/prebuild.json').read_text(encoding='utf-8'))
        target={'sourceHashes':'sourceHashes','dependencies':'dependencyHashes','units':'commands','recipeSha256':'recipeSha256'}[name]
        assert pre[name]==native[target]
    for folder,label,record in ((paths['contract'].parent,'contract',contract),(paths['core'].parent,'core',core),
        (a.hal.parent,'hal',hal),(a.pairs.parent,'pairs',pairs)):
        for command in record['commands']:
            path=folder/command['log'];assert sha(path)==command['logSha256'];add('logs/'+label+'/'+path.name,path)
        if label=='hal':
            for command in record['cases']:
                path=folder/command['log'];assert sha(path)==command['logSha256'];add('logs/hal/'+path.name,path)
    native_logs=root/'native full build/logs';assert len(list(native_logs.glob('compile-*.log')))==916 and len(list(native_logs.glob('deps-*.log')))==916
    for path in native_logs.glob('*.log'):add('logs/native/'+path.name,path)
    add('logs/native-driver.log',root/'native-driver.log')
    for command in metadata['commands']:
        path=Path(command['log']);assert sha(path)==command['logSha256'];add('logs/metadata/'+path.name,path)
    for i,command in enumerate(coff['commands']):
        path=paths['coff'].parent/command['log'];assert sha(path)==command['logSha256'];add('logs/coff/'+path.name,path)
    add('source/time.c',ROOT/'engine/core/src/time.c');add('source/time.h',ROOT/'engine/core/include/lqemu/time.h')
    for name in ('test_clock_compare.py','prepare_clock_compare.py','test_clock_compare_core.py','verify_coff_relocation.py','benchmark_clock_compare.py','collect_clock_compare.py'):
        add('source/'+name,ROOT/'engine/integration/qemu-static'/name)
    for name in ('before.c','embedded-before.c',*[r['name']+'.c' for r in contract['negativeControls']]):add('controls/'+name,paths['contract'].parent/name)
    add('lineage/contract-source-history.json',root/'contract-source-history.json')
    for i,entry in enumerate(history['records']):
        add('lineage/contract-'+str(i)+'.json',entry['report']);add('lineage/contract-'+str(i)+'.py',entry['snapshot'])
    failure=history['reportFailure'];assert not failure['accepted'] and not failure['reportExists'] and sha(failure['source'])==failure['sourceSha256'] and sha(failure['commands'])==failure['commandsSha256']
    add('lineage/contract-before-report-fix.py',failure['source']);add('lineage/contract-before-report-fix-commands.json',failure['commands'])
    add('lineage/core-runner-before-cache-proof.py',root/'core-runner-before-cache-proof.py');add('lineage/core-build-commands.json',root/'core integration/commands.json')
    for name in ('ninja-deps-observation.json','ninja-deps-reference.log','ninja-deps-recompiled.log','ninja-command-before.log','ninja-command-after.log'):
        add('diagnostic/'+name,root/name)
    for name in ('observation.json','deps.log'):add('diagnostic/copy-mtime/'+name,root/'copy mtime probe'/name)
    copy=json.loads((root/'copy mtime probe/observation.json').read_text(encoding='utf-8'));assert copy['contentsEqual'] and copy['beforeMtimeNs']==copy['afterMtimeNs'] and '(VALID)' in copy['depsFirstLine']
    assert (root/'ninja-command-before.log').read_bytes()==(root/'ninja-command-after.log').read_bytes()
    # Publish only descriptive statistics; no universal 3x or causal credit
    # solely to comparison: the native prefix also gains the prior zero path.
    out=a.output;out.mkdir(parents=True,exist_ok=False);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as z:
        for name,raw in sorted(payload.items()):z.writestr(name,raw)
    save(out/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        scope='Exact rational ordering shortcuts; canonical native clock prefix with prior zero-cycle path; complete native rebuild and selected Core/HAL/Arduino equivalence',
        clockPairs=200448,clockComparisons=1202688,zeroCycleChecks=41208,negativeControls=3,portableVariants=6,
        sourceUnits=916,nativeObjectReuse=False,sourcePacketFiles=2099,compilerDependencies=len(native['dependencyHashes']),unitRecipesUnchanged=True,nativeBridgeUnchanged=True,
        commonRawIdentical=0,commonNormalizedIdentical=80,bridgeNormalizedChanges=coff['bridgeNormalizedChanged'],normalizedObjectsLinked=False,
        nativeClients=20,schedulerCases=12,arduinoCases=48,arduinoEpochs=96,halCases=67,irqWindows=56,irqCompositions=4,medians=pairs['medians'],
        exports=203,ownedResourceUnchanged=True,nativeProviderSha256=native['providerSha256'],beforeProviderSha256=old['providerSha256'],
        nativeZeroCycleShortcutPropagated=True,grantsChanged=False,sdkSourcesBundled=False,binaryPayloads=False,
        fullR02Complete=False,fullHardwareAccepted=False,historicalRegressionResolved=False,globalSpeedAccepted=False,licensingApproved=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),output=str(out))))


if __name__=='__main__':main()
