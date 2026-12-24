#!/usr/bin/env python3
"""Verify full Core cold/launch boundaries using a NEW copy of a frozen build.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
import uuid
from test_service_api import ROOT,sha,save,vc_environment
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('core-manifest','cold-manifest','native-manifest','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--warm-build',type=Path,help='read-only supplementary build from the same Core manifest; clone before reuse')
    a=p.parse_args();core=json.loads(a.core_manifest.read_text());cold=json.loads(a.cold_manifest.read_text());native=json.loads(a.native_manifest.read_text())
    assert core['passed'] and cold['passed'] and native['passed'];verify(native)
    # This additional client was not among the earlier nine campaign targets.
    # It is compiled below; all production/previous-client inputs stay frozen.
    extra_client=ROOT/'core/test/core/mcu/CheckedXtensaRefusalTest.cpp'
    arm_client=ROOT/'core/test/core/mcu/CheckedMcuSessionTest.cpp'
    test_delta={}
    core_inputs=dict(core['inputs'])
    for group in ('inputs','external','tools','artifacts','protected'):
        for path,digest in core[group].items():
            actual=sha(path)
            if actual!=digest and group=='inputs' and Path(path).resolve()==extra_client.resolve():
                test_delta[path]=dict(previous=digest,current=actual)
                core_inputs[path]=actual
            elif actual!=digest and group=='inputs' and Path(path).resolve()==arm_client.resolve():
                import hashlib
                raw=Path(path).read_bytes();assert b'\r' not in raw
                assert hashlib.sha256(raw.replace(b'\n',b'\r\n')).hexdigest()==digest
                test_delta[path]=dict(previous=digest,current=actual,normalizationOnly='CRLF to LF')
                core_inputs[path]=actual
            else:assert actual==digest,(group,path)
    for group in ('inputs','artifacts'):
        for path,digest in cold[group].items():assert sha(path)==digest,path
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    original=Path(core['build']).resolve();build=out/'build';assert build!=original and not build.exists()
    protected={**core['protected'],**core['artifacts'],**cold['artifacts']}
    for path in (original/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'):protected[str(path)]=sha(path)
    for name in ('build.ninja','lqemu_checked_host.lib'):protected[str(original/name)]=sha(original/name)
    protected[native['provider']]=native['providerSha256']
    for path,digest in protected.items():assert sha(path)==digest,path
    source_build=original
    if a.warm_build:
        source_build=a.warm_build.resolve()
        assert source_build!=original
        receipt=source_build.parent/'report.json'
        if receipt.exists():
            previous=json.loads(receipt.read_text())
            assert previous['passed'] and Path(previous['build']).resolve()==source_build
            assert Path(previous['sourceCoreManifest']).resolve()==a.core_manifest.resolve()
            for path,digest in previous['artifacts'].items():assert sha(path)==digest,path
            for path,digest in previous['sourceInputs'].items():
                if Path(path).resolve()==arm_client.resolve() and path in test_delta:
                    assert digest==test_delta[path]['previous']
                else:assert sha(path)==digest,path
        else:
            rejected=json.loads((source_build.parent/'commands.json').read_text())
            assert rejected[-1]['name']=='build' and rejected[-1]['returncode']!=0
        for path in source_build.rglob('*.obj'):protected[str(path)]=sha(path)
        for name in ('CMakeCache.txt','build.ninja','lqemu_checked_host.lib'):
            protected[str(source_build/name)]=sha(source_build/name)
    shutil.copytree(source_build,build,copy_function=shutil.copy2)
    (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'))
    (build/'CMakeCache.txt').write_bytes(b'')
    before={str(path.relative_to(build)):sha(path) for path in (build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')}
    inputs={str(Path(__file__).resolve()):sha(Path(__file__)),str(a.core_manifest.resolve()):sha(a.core_manifest),
            str(a.cold_manifest.resolve()):sha(a.cold_manifest),str(a.native_manifest.resolve()):sha(a.native_manifest)}
    env=vc_environment();env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    cc=shutil.which('cl',path=env['PATH']);commands=[]

    def run(name,command):
        command=[str(x) for x in command];started=time.monotonic()
        result=subprocess.run(command,cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=180)
        log=out/(name+'.log');log.write_bytes(result.stdout)
        commands.append(dict(name=name,command=command,returncode=result.returncode,seconds=time.monotonic()-started,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands)
        assert not result.returncode,(name,result.stdout[-3500:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')

    cmake=shutil.which('cmake',path=env['PATH']);targets=['checked_firmware_loader_test','checked_mcu_session_test','checked_xtensa_refusal_test']
    run('configure',[cmake,'-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',
        '-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cc,
        '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),
        '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
        '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)])
    run('build',[cmake,'--build',build,'--target','checked_mcu_campaign','--parallel','2'])
    cases=json.loads((a.cold_manifest.parent/'cases-msvc.json').read_text());dumps=out/'dumps';dumps.mkdir()
    for row in cases['cases']:
        if 'dump' in row:row['dump']=str(dumps/Path(row['dump']).name)
    manifest=out/'cases.json';save(manifest,cases)
    text=run('cold',[build/'checked_firmware_loader_test.exe',manifest]);assert 'dll=not-loaded' in text
    for name,digest in cold['planParity'].items():assert sha(dumps/(name+'.lqplan'))==digest,name
    run('arm-runtime',[build/'checked_mcu_session_test.exe',native['provider'],a.cold_manifest.parent/'arm.lqchip','1.5','16000000','123456789'])
    for case in cold['nativeCases']:
        if '-even' not in case['name']:continue
        text=run(case['model']+'-refusal',[build/'checked_xtensa_refusal_test.exe',native['provider'],case['descriptor'],
            a.cold_manifest.parent/(case['name']+'.elf'),case['cpuModel']])
        assert 'preflight=1 entryRefusals=2 engine=tcg-xtensa old-arm-table=refused callbacks=0' in text
    unchanged=sum(sha(build/path)==digest for path,digest in before.items())
    for path,digest in inputs.items():assert sha(path)==digest,path
    for path,digest in protected.items():assert sha(path)==digest,path
    for path,digest in core_inputs.items():assert sha(path)==digest,path
    artifacts={str(build/(name+'.exe')):sha(build/(name+'.exe')) for name in targets}
    artifacts.update({str(path):sha(path) for path in dumps.iterdir()})
    report=dict(passed=True,scope='full Core cold/preflight boundaries; Xtensa checked provider absent',
        build=str(build),sourceBuild=str(source_build),sourceCoreManifest=str(a.core_manifest.resolve()),inputs=inputs,protected=protected,
        commands=commands,artifacts=artifacts,sourceInputs=core_inputs,rebuiltAdditionalClientDelta=test_delta,
        reusedCommonObjects=len(before),unchangedCommonObjects=unchanged,
        coldCases=cold['casesPerCompiler'],coldPlanParity=4,armRuntimeCases=1,xtensaRefusalCases=2,checkedXtensaProvider=False)
    save(out/'report.json',report);print(json.dumps(dict(passed=True,unchangedCommonObjects=unchanged,output=str(out))))


if __name__=='__main__':main()
