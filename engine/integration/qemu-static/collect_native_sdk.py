"""Publish text-only evidence of the relocated frozen native SDK campaign.
SDK/native source bodies, compiler binaries and private PC logs stay private.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZipInfo,ZIP_DEFLATED
from native_packet_sdk import packet,sdk_files,sha,save
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('root','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[]);a=p.parse_args();root=a.root.resolve();out=a.output.resolve();assert not out.exists()
    source=root/'relocated source packet';sdk=root/'relocated sdk with spaces';recipe=packet(source);sdk_files(recipe,sdk)
    change=json.loads((source/'sdk-change.json').read_text(encoding='utf-8'))
    assert change['passed'] and change['recipeSha256']==sha(source/'recipe.json') and len(change['changedTemplates'])==4
    assert recipe['version']==2 and recipe['sdkSysrootExplicit'] and recipe['preprocessorFromBoundPath'] and len(recipe['files'])==2099 and len(recipe['sdkFiles'])==442
    reports={name:json.loads((root/folder/'report.json').read_text(encoding='utf-8')) for name,folder in (('native','native full build'),('controls','controls final'),('equivalence','equivalence final'))}
    native,controls,equivalence=[reports[name] for name in ('native','controls','equivalence')]
    assert all(record['passed'] for record in reports.values());verify(native)
    assert native['sourceUnits']==916 and native['sdkRelocated'] and native['sourceTreeRelocated'] and not native['nativeObjectReuse'] and len(native['dependencyHashes'])==2462
    assert native['recipeSha256']==sha(source/'recipe.json') and sha(native['provider'])==native['providerSha256']==equivalence['providerSha256']
    assert equivalence['parentProviderSha256']==change['referenceProviderSha256']=='b60dbb5ca5c37beb17d131d1ecf9fb4d6c804d19c93225d96002c7a6040743fe'
    for name,record in (('controls',controls),('equivalence',equivalence)):
        for group in ('inputs','external','protected','artifacts'):
            for file,digest in record.get(group,{}).items():assert sha(file)==digest,file
    assert controls['negativeControls']==8 and len(controls['cases'])==11 and not controls['nativeCompilersInvoked']
    assert sum(row['expected']!=0 for row in controls['commands'])==8
    assert all(row['outputAbsent'] for row in controls['cases'] if row['name'] in {'optimized-python','jobs-0','jobs-3','altered-sdk-header','sdk-path-escape','source-path-escape','altered-template','incomplete-sdk'})
    assert Counter(row['kind'] for row in equivalence['runs'])==dict(client=20,scheduler=12,arduino=48,hal=67)
    assert equivalence['exports']==203 and equivalence['providerImportsEqual'] and equivalence['resourceObjectEqual'] and equivalence['allObservableTracesEqual'] and not equivalence['coreClientsRecompiled']
    assert equivalence['diagnosticCases']==4 and equivalence['normalizerNegativeControls']==8 and equivalence['diagnosticWitnessProcesses']==16
    assert 143<=equivalence['exactRawTraces']<=147
    assert all(row['passed'] and row['traceEqual'] for row in equivalence['runs'])
    executions=native['executions'];compiled=[row for row in executions if row['name'].startswith('compile-')]
    assert len(compiled)==916 and {row['name'] for row in compiled}=={'compile-%04d'%i for i in range(916)}
    assert len([row for row in executions if row['name'].startswith('deps-')])==916 and all(row['returncode']==0 for row in executions)
    for row in compiled:
        i=int(row['name'].removeprefix('compile-'));assert row['command']==native['commands'][i]['command']
    replay=Path(__file__).with_name('native_packet_sdk.py').resolve();assert sha(source/'replay.py')==sha(replay)
    assert '--sysroot=' in ' '.join(native['linkCommand']) and native['sdkRoot']==str(sdk)
    driver=json.loads((root/'driver-commands.json').read_text(encoding='utf-8'));build=next(row['command'] for row in driver if row['name']=='build')
    assert build[build.index('--jobs')+1]=='2'
    payload={};transcoded=[]
    def add(name,file):
        raw=Path(file).read_bytes()
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert Path(file).suffix in ('.log','.stderr');transcoded.append(dict(entry=name,sourceSha256=sha(file),encoding='cp1252'));raw=raw.decode('cp1252').encode('utf-8')
        assert b'\0' not in raw and name not in payload,name;payload[name]=raw
    for name,folder in (('native','native full build'),('controls','controls final'),('equivalence','equivalence final')):
        directory=root/folder;add('reports/'+name+'.json',directory/'report.json')
        if (directory/'commands.json').exists():add(name+'/commands.json',directory/'commands.json')
        for command in reports[name].get('commands',[]):
            if name=='native':break
            assert sha(directory/command['log'])==command['logSha256'];add(name+'/'+command['log'],directory/command['log'])
    for name in ('recipe.json','recipe.sha256','sdk-change.json','replay.py'):add('packet/'+name,source/name)
    add('reports/native-prebuild.json',root/'native full build/prebuild.json');add('reports/equivalence-metadata.json',root/'equivalence final/metadata.json')
    add('reports/controls-cases.json',root/'controls final/cases.json');add('reports/equivalence-runs.json',root/'equivalence final/runs.json')
    add('reports/counter-witness.json',root/'equivalence final/counter-witness.json')
    add('reports/sdk-copy.json',sdk/'sdk-copy.json')
    for name in ('prepare.log','clone-sdk.log','build.log','driver-commands.json','controls-final.log'):add('driver/'+name,root/name)
    for record in executions:
        logs=root/'native full build/logs';file=logs/(record['name']+'.log');assert sha(file)==record['stderrSha256'];assert sha(logs/(record['name']+'.stdout'))==record['stdoutSha256']
        add('native/logs/'+file.name,file);add('native/logs/'+record['name']+'.command.json',logs/(record['name']+'.command.json'))
    # Explicit top-level/history allowlist: never recurse into packet/fs,
    # cloned SDKs, preprocessed header stdout or object directories.
    for index,directory in enumerate([*a.history,root/'controls',root/'equivalence',root/'counter witness']):
        for file in directory.iterdir():
            if file.is_file() and (file.suffix in ('.log','.json','.py') or file.name=='sysroot-probe.stderr'):add('history/'+str(index)+'/'+file.name,file)
        for nested in ('native full build/logs','resource quote probe'):
            for file in (directory/nested).glob('*'):
                if file.is_file() and (file.suffix=='.log' or file.name.endswith('.command.json') or file.name=='commands.json'):add('history/'+str(index)+'/'+nested+'/'+file.name,file)
    own=('native_packet_sdk.py','test_native_packet_sdk.py','test_native_sdk_equivalence.py','collect_native_sdk.py','provider_resource_info.py','test_context_retirement.py')
    for name in own:add('source/engine/integration/qemu-static/'+name,Path(__file__).with_name(name))
    add('analysis/own-idle-client-source.c',Path(__file__).resolve().parents[2]/'tests/cpu_checked_dll_client.c')
    assert all(Path(name).suffix.lower() not in {'.exe','.dll','.a','.lib','.o','.obj','.elf','.bin','.csv','.ico','.png','.jpg'} for name in payload)
    out.mkdir(parents=True);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'w',compression=ZIP_DEFLATED,compresslevel=9) as zip:
        for name,raw in sorted(payload.items()):
            info=ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=ZIP_DEFLATED;zip.writestr(info,raw)
    with ZipFile(archive) as zip:assert zip.testzip() is None and all(zip.read(name)==raw for name,raw in payload.items())
    save(out/'manifesto.json',dict(passed=True,entries=len(payload),archive=archive.name,archiveSha256=sha(archive),
        entrySha256={name:hashlib.sha256(raw).hexdigest() for name,raw in sorted(payload.items())},transcodedLogs=transcoded,
        nativeProviderSha256=native['providerSha256'],referenceProviderSha256=change['referenceProviderSha256'],sourceUnits=916,compilerDependencies=2462,
        nativeObjectReuse=False,sourcePacketFiles=2099,sdkFiles=442,sdkBytes=sum((sdk/name).stat().st_size for name in recipe['sdkFiles']),
        sdkRootRelocated=True,sdkOriginalStillInstalled=True,sourceTreeRelocated=True,explicitSysroot=True,restrictedBuildPath=True,compilerJobs=2,
        negativeControls=8,controlObservations=11,nativeClients=20,schedulerCases=12,arduinoCases=48,halCases=67,observableTraces=147,
        exactRawTraces=equivalence['exactRawTraces'],diagnosticCounterCases=4,counterWitnessProcesses=16,traceNormalizerNegativeControls=8,
        exportedNames=203,nativeProviderImportsEqual=True,ownedResourceObjectEqual=True,coreClientsRecompiled=False,fullProductBuild=False,
        sdkBodiesIncluded=False,nativeSourceBodiesIncluded=False,binariesIncluded=False,privatePcLogsIncluded=False,nativeBuildStdoutBodiesIncluded=False,
        functionalStdoutIncluded=True,preprocessedSdkStdoutIncluded=False,
        correspondingSdkSourcesProvided=False,configurationGeneratorsReplayed=False,systemCallClosureProved=False,cleanMachineCiAccepted=False,
        licensingApproved=False,sourcePacketPublished=False,fullR02Complete=False,performanceGainMeasured=False,fullHardwareAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
