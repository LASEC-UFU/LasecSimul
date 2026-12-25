# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish metadata and own sources for the recovery/cache64 clean native build."""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
import zipfile
from native_packet_sdk import sha,save
from native_owned_update import NAMES
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('publication requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','validation','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.campaign.resolve();validation=a.validation.resolve()
    native=json.loads((root/'fresh native build/report.json').read_text());verify(native)
    checked=json.loads((root/'verification/report.json').read_text())
    controls=json.loads((root/'controls-v2/report.json').read_text())
    test=json.loads((validation/'report.json').read_text())
    assert native['passed'] and checked['passed'] and controls['passed'] and test['passed']
    assert native['sourceUnits']==722 and not native['nativeObjectReuse']
    assert len(controls['controls'])==10 and controls['relocationEqual']
    assert len(test['corpus'])==147 and len(test['performance'])==56 and len(test['memory'])==12
    assert checked['providerSha256']==native['providerSha256']
    assert native['buildDriverSha256']==sha(root/'executed-tools/native_packet_sdk.py')
    assert native['configurationReportSha256']==sha(root/'fresh native build/configuration-report.json')
    assert native['generationReportSha256']==sha(root/'fresh native build/generation-report.json')
    assert controls['updateSha256']==native['ownedUpdate']['ownedUpdateSha256']
    candidate=next(Path(file) for file in test['inputs'] if Path(file)==root/'verification/report.json')
    assert sha(candidate)==test['inputs'][str(candidate)]
    for report in (checked,test):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    payloads={};filtered={}
    def add(name,file):payloads[name]=file.read_bytes()
    build=root/'fresh native build'
    for name in ('report.json','build-recipe.json','configuration-report.json','configuration-command.json','generation-report.json','generator-commands.json','commands.json'):
        add('build/'+name,build/name)
    for name in ('owned-update.json','report.json'):
        add('owned-update/'+name,root/'owned source profile'/name)
    for name in NAMES:
        for folder in ('payload','reference'):
            file=root/'owned source profile'/folder/Path(name).name
            add('owned-update/'+folder+'/'+file.name,file)
    add('controls.json',root/'controls-v2/report.json')
    add('verification.json',root/'verification/report.json')
    add('launch.json',root/'launch.json')
    add('historical/native_packet_sdk.py',root/'before-tools/native_packet_sdk.py')
    for file in (root/'executed-tools').iterdir():
        assert file.suffix=='.py';add('executed-tools/'+file.name,file)
    for name in ('native_packet_sdk.py','native_owned_update.py','test_native_owned_update.py','verify_native_owned_build.py','test_arm_cache_candidate.py','publish_native_owned_build.py'):
        file=Path(__file__).with_name(name);add('after/'+name,file)
    for name in ('commands.json','corpus.json','performance.json'):
        add('validation/'+name,validation/name)
    public=dict(test);public.pop('memory');public['privateOriginalReportSha256']=sha(validation/'report.json')
    payloads['validation/report.json']=(json.dumps(public,indent=2)+'\n').encode()
    for file in validation.glob('*.log'):
        raw=file.read_bytes();lines=raw.splitlines(keepends=True)
        body=b''.join(line for line in lines if not line.startswith(b'SERVICE_RESOURCE_SAMPLE='))
        payloads['validation/'+file.name]=body
        if body!=raw:filtered[file.name]=dict(originalSha256=hashlib.sha256(raw).hexdigest(),publishedSha256=hashlib.sha256(body).hexdigest(),removedRows=sum(line.startswith(b'SERVICE_RESOURCE_SAMPLE=') for line in lines))
    memory=[]
    for compiler in ('gcc','msvc'):
        for mode in ('normal','frontier','throw'):
            pair={row['variant']:row for row in test['memory'] if row['compiler']==compiler and row['mode']==mode}
            old,new=pair['default'],pair['cache64']
            memory.append(dict(compiler=compiler,mode=mode,defaultPrivateBytes=old['privateBytes'],cache64PrivateBytes=new['privateBytes'],savedPrivateBytes=old['privateBytes']-new['privateBytes']))
    payloads['memory-comparisons.json']=(json.dumps(memory,indent=2)+'\n').encode()
    for name,data in payloads.items():
        assert b'\0' not in data,name
        data.decode('utf-8')
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as target:
        for name,data in sorted(payloads.items()):target.writestr(name,data)
    manifest=dict(passed=True,entries={name:hashlib.sha256(data).hexdigest() for name,data in sorted(payloads.items())},archiveSha256=sha(archive),
        providerSha256=native['providerSha256'],buildRecipeSha256=native['recipeSha256'],baseRecipeSha256=native['baseRecipeSha256'],ownedUpdate=native['ownedUpdate'],
        sourceUnits=722,nativeObjectReuse=False,corpusProcesses=147,performanceWindows=56,statistics=test['statistics'],memoryComparisons=memory,
        medianSavedPrivateBytes=statistics.median(row['savedPrivateBytes'] for row in memory),filteredLogs=filtered,
        installedProviderReplaced=False,fullAuditComplete=False,
        limits=['Frozen v8 source packet is unchanged; four reviewed own-source updates are bound separately.',
                'Existing Core clients replayed, not a full application rebuild or new failure-injection matrix.',
                'Compiler/configuration stdout, third-party bodies, binaries and raw resource samples remain private.',
                'IRQ100k real time, native restart/unload, global speed controls, platforms/hardware, long soak, SDK/source/licensing/distribution/CI remain open.'])
    save(a.output/'manifesto.json',manifest)
    print(json.dumps(dict(passed=True,entries=len(payloads),archiveSha256=sha(archive))))


if __name__=='__main__':main()
