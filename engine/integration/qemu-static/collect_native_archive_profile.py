"""Archive frozen ARM link-profile reduction proof and fresh-build evidence.
Source/SDK bodies, binaries and private PC logs are deliberately excluded.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZipInfo,ZIP_DEFLATED
from native_packet_sdk import packet,sdk_files,sha,save
from native_archive_profile import selection,pe_image
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('root','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[]);a=p.parse_args();root=a.root.resolve();out=a.output.resolve();assert not out.exists()
    source=root/'relocated source packet';recipe=packet(source);sdk=root/'relocated sdk with spaces';sdk_files(recipe,sdk)
    change=json.loads((source/'archive-profile-change.json').read_text(encoding='utf-8'));assert change['passed']
    parent=json.loads(Path(change['referenceNative']).read_text(encoding='utf-8'));verify(parent)
    proof_path=Path(change['proofReport']);assert sha(proof_path)==change['proofSha256'];proof=json.loads(proof_path.read_text(encoding='utf-8'))
    assert proof['passed'] and proof['usedForDiagnosisOnly'] and proof['nativeObjectReuse'] and proof['negativeControlLinkRefused']
    assert sha(proof['provider'])==proof['providerSha256']
    parent_image,_=pe_image(parent['provider']);diagnostic_image,_=pe_image(proof['provider']);assert parent_image==diagnostic_image
    reports={key:json.loads((root/folder/'report.json').read_text(encoding='utf-8')) for key,folder in (('native','native reduced build'),('controls','controls'),('equivalence','equivalence'))}
    native,controls,equivalence=[reports[key] for key in ('native','controls','equivalence')];assert all(r['passed'] for r in reports.values());verify(native)
    for record in (change,controls,equivalence):
        for group in ('inputs','external','protected','artifacts'):
            for file,digest in record.get(group,{}).items():assert sha(file)==digest,file
    for group in ('inputs','protected','artifacts'):
        for file,digest in proof.get(group,{}).items():
            if sha(file)==digest:continue
            alias=change['inputAliases'][file];assert alias['sha256']==digest and sha(alias['snapshot'])==digest
    assert recipe['version']==3 and change['sourceBodiesUnchanged'] and change['sdkRequirementsUnchanged'] and change['explicitUnitsUnchanged']
    assert native['sourceUnits']==722 and not native['nativeObjectReuse'] and native['sourceTreeRelocated'] and native['sdkRelocated']
    assert len(native['objectHashes'])==len(native['commands'])==722 and native['recipeSha256']==change['recipeSha256']==sha(source/'recipe.json')
    assert native['archiveProfile']==recipe['archiveProfile'] and parent['sourceUnits']==916 and change['omittedUnits']==194
    assert change['referenceProviderSha256']==parent['providerSha256']==recipe['archiveProfile']['parentProviderSha256']
    original=json.loads((source/'profile-parent-recipe.json').read_text(encoding='utf-8'))
    assert selection(original,(Path(native['provider']).parent/'provider.map').read_text(encoding='utf-8',errors='replace'))==(proof['selectedArchives'],proof['selectedOriginalIndices'])
    def dependencies(record):
        stage=Path(record['provider']).parent/'source';sdk_root=Path(record['sdkRoot']);result=set()
        for file in record['dependencyHashes']:
            f=Path(file).resolve()
            if f.is_relative_to(stage):result.add('source/'+f.relative_to(stage).as_posix())
            else:assert f.is_relative_to(sdk_root);result.add('sdk/'+f.relative_to(sdk_root).as_posix())
        return result
    parent_deps=dependencies(parent);candidate_deps=dependencies(native);assert candidate_deps<=parent_deps
    assert controls['negativeControls']==12 and len(controls['cases'])==15 and not controls['nativeCompilersInvoked']
    assert sum(row['expected']!=0 for row in controls['commands'])==12
    assert Counter(row['kind'] for row in equivalence['runs'])==dict(client=20,scheduler=12,arduino=48,hal=67)
    assert equivalence['allObservableTracesEqual'] and equivalence['diagnosticCases']==4 and equivalence['normalizerNegativeControls']==8
    assert equivalence['diagnosticWitnessProcesses']==16 and 143<=equivalence['exactRawTraces']<=147 and not equivalence['coreClientsRecompiled']
    assert equivalence['providerSha256']==native['providerSha256'] and equivalence['exports']==203 and equivalence['providerImportsEqual'] and equivalence['resourceObjectEqual']
    commands=native['executions'];compiled=[row for row in commands if row['name'].startswith('compile-')]
    assert len(compiled)==722 and {row['name'] for row in compiled}=={'compile-%04d'%i for i in range(722)} and all(row['returncode']==0 for row in commands)
    for row in compiled:assert row['command']==native['commands'][int(row['name'].removeprefix('compile-'))]['command']
    assert sha(source/'replay.py')==sha(Path(__file__).with_name('native_packet_sdk.py'))
    driver=json.loads((root/'driver-commands.json').read_text(encoding='utf-8'));build=next(r['command'] for r in driver if r['name']=='build');assert build[build.index('--jobs')+1]=='2'
    payload={};transcoded=[]
    def add(name,file):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix=='.log';transcoded.append(dict(entry=name,originalSha256=sha(file),encoding='cp1252'));raw=raw.decode('cp1252').encode('utf-8')
        assert b'\0' not in raw and name not in payload,name;payload[name]=raw
    for label,folder in (('native','native reduced build'),('controls','controls'),('equivalence','equivalence')):
        directory=root/folder;add('reports/'+label+'.json',directory/'report.json')
        if (directory/'commands.json').exists():add(label+'/commands.json',directory/'commands.json')
        if label!='native':
            for row in reports[label]['commands']:
                assert sha(directory/row['log'])==row['logSha256'];add(label+'/'+row['log'],directory/row['log'])
    for name in ('recipe.json','recipe.sha256','replay.py','archive-profile-change.json','profile-parent-recipe.json','profile-parent-map.txt'):add('packet/'+name,source/name)
    for name in ('prebuild.json','provider.map'):add('native/'+name,root/'native reduced build'/name)
    for row in commands:
        directory=root/'native reduced build/logs';file=directory/(row['name']+'.log');assert sha(file)==row['stderrSha256'];assert sha(directory/(row['name']+'.stdout'))==row['stdoutSha256']
        add('native/logs/'+file.name,file);add('native/logs/'+row['name']+'.command.json',directory/(row['name']+'.command.json'))
    for name in ('metadata.json','runs.json','counter-witness.json'):add('equivalence/'+name,root/'equivalence'/name)
    add('controls/cases.json',root/'controls/cases.json');add('sdk/sdk-copy.json',sdk/'sdk-copy.json')
    add('diagnostic/report.json',proof_path);add('diagnostic/image-comparison.json',proof_path.parent/'image-comparison.json');add('diagnostic/source-aliases.json',proof_path.parent/'source-aliases.json')
    for row in proof['commands']:
        assert sha(proof_path.parent/row['log'])==row['logSha256'];add('diagnostic/'+row['log'],proof_path.parent/row['log'])
    for file in (proof_path.parent/'executed-source').glob('*.py'):add('diagnostic/executed-source/'+file.name,file)
    for i,directory in enumerate(a.history):
        for file in directory.iterdir():
            if file.is_file() and file.suffix in ('.json','.log','.py'):add('history/'+str(i)+'/'+file.name,file)
    for name in ('prepare.log','clone-sdk.log','build.log','controls.log','equivalence.log','driver-commands.json'):add('driver/'+name,root/name)
    own=('native_packet_sdk.py','native_archive_profile.py','prepare_native_archive_profile.py','test_native_packet_sdk.py','test_native_sdk_equivalence.py','collect_native_archive_profile.py','provider_resource_info.py','test_context_retirement.py')
    for name in own:add('source/engine/integration/qemu-static/'+name,Path(__file__).with_name(name))
    assert all(Path(name).suffix.lower() not in {'.dll','.exe','.a','.o','.obj','.lib','.elf','.bin','.csv','.ico','.png','.jpg'} for name in payload)
    out.mkdir(parents=True);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'w',compression=ZIP_DEFLATED,compresslevel=9) as zip:
        for name,raw in sorted(payload.items()):
            info=ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=ZIP_DEFLATED;zip.writestr(info,raw)
    with ZipFile(archive) as zip:assert zip.testzip() is None and all(zip.read(name)==raw for name,raw in payload.items())
    save(out/'manifesto.json',dict(passed=True,entries=len(payload),archive=archive.name,archiveSha256=sha(archive),entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in sorted(payload.items())},
        transcodedLogs=transcoded,originalUnits=916,compiledUnits=722,omittedUnits=194,explicitUnits=457,originalArchiveMembers=[449,10],selectedArchiveMembers=[259,6],
        sourceBodiesUnchanged=True,sourceFiles=2099,sdkFiles=442,referenceProviderSha256=parent['providerSha256'],nativeProviderSha256=native['providerSha256'],
        parentCompilerDependencies=len(parent_deps),compilerDependencies=len(candidate_deps),diagnosticObjectReuse=True,diagnosticImageEqualExceptThreeMetadataFields=True,
        diagnosticMissingUsedMemberRefused=True,freshBuildNativeObjectReuse=False,compilerJobs=2,negativeControls=12,controlObservations=15,observableTraces=147,
        exactRawTraces=equivalence['exactRawTraces'],diagnosticCounterCases=4,counterWitnessProcesses=16,traceNormalizerNegativeControls=8,exports=203,importsEqual=True,resourceObjectEqual=True,
        sourcePacketPublished=False,sdkSourcesCorresponding=False,sourceAndSdkBodiesIncluded=False,binariesIncluded=False,privatePcLogsIncluded=False,
        runtimeCapabilitiesRemoved=False,runtimePerformanceGainMeasured=False,allBuildVariantsAccepted=False,fullR02Complete=False,licensingApproved=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
