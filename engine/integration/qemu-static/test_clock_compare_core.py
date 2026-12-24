"""Recompose current Core and replay exact Arduino traces with canonical clocks.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import uuid
from test_context_retirement import verify
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('corpus','native','contract','clients','benchmark','output'):p.add_argument('--'+key,type=Path,required=True)
    p.add_argument('--reuse-build',type=Path);p.add_argument('--coff-proof',type=Path)
    a=p.parse_args()
    for key in ('corpus','native','contract','clients','benchmark','output'):setattr(a,key,getattr(a,key).resolve())
    corpus,native,contract,clients,benchmark=[json.loads(getattr(a,k).read_text(encoding='utf-8')) for k in ('corpus','native','contract','clients','benchmark')]
    assert corpus['passed'] and not corpus['smoke'] and native['passed'] and not native['nativeObjectReuse'] and native['sourceUnits']==916
    assert contract['passed'] and contract['libraryVariants']==6 and clients['passed'] and benchmark['passed'];verify(native)
    out=a.output;out.mkdir(parents=True,exist_ok=False);source=ROOT/'engine/core/src/time.c';history=a.contract.parent/'before.c'
    assert sha(source)==contract['candidateSha256'] and sha(history)==contract['beforeSha256']
    protected={str(getattr(a,k)):sha(getattr(a,k)) for k in ('corpus','native','contract','clients','benchmark')};protected[str(history)]=sha(history);delta={}
    for group in ('inputs','protected','artifacts','tools'):
        for name,digest in corpus[group].items():
            if sha(name)!=digest:
                assert Path(name).resolve()==source.resolve() and digest==sha(history),name
                delta[name]=dict(before=digest,after=sha(source),history=str(history))
            else:protected[name]=digest
    assert set(delta)=={str(source)}
    inputs={str(ROOT/p):sha(ROOT/p) for p in subprocess.check_output(['git','ls-files','core/src','core/include','core/test','core/CMakeLists.txt',
        'engine/core','engine/cpu/include','engine/chips','engine/ip'],cwd=ROOT,text=True).splitlines() if Path(p).suffix in ('.c','.cpp','.hpp','.h','.txt','.xml')}
    inputs[str(Path(__file__).resolve())]=sha(__file__)
    normalizer=ROOT/'engine/integration/qemu-static/verify_coff_relocation.py';inputs[str(normalizer)]=sha(normalizer)
    for group in ('inputs','artifacts'):
        for name,digest in contract[group].items():assert sha(name)==digest,name;protected[name]=digest
    original=Path(corpus['build']);common={str(p.relative_to(original)):sha(p) for p in (original/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')}
    bridge={str(p.relative_to(original)):sha(p) for p in (original/'CMakeFiles/lqemu_checked_host.dir').rglob('*.obj')};assert len(common)==80 and bridge
    for name,digest in {**common,**bridge}.items():protected[str(original/name)]=digest
    for name in ('build.ninja','CMakeCache.txt','lqemu_checked_host.lib'):protected[str(original/name)]=sha(original/name)
    env=vc_environment()
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    env['PATH']='C:/Program Files/CMake/bin;C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    cc=shutil.which('cl',path=env['PATH']);assert cc;tools={cc:sha(cc)};commands=[];runs=[];artifacts={}
    def run(name,cmd,current=env):
        cmd=list(map(str,cmd));r=subprocess.run(cmd,cwd=ROOT,env=current,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=600)
        log=out/(name+'.log');log.write_bytes(r.stdout);commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=log.name,logSha256=sha(log),
            environment={k:v for k,v in current.items() if k.startswith(('LQEMU_','LASECSIMUL_LQEMU_'))}))
        save(out/'commands.json',commands);assert r.returncode==0,(name,r.stdout[-5000:].decode(errors='replace'));return r.stdout.decode(errors='replace')
    targets=['checked_sam3x_arduino_adc_corpus_test','checked_cpu_scheduler_test','checked_mcu_group_test']
    source_phase=None
    if a.reuse_build:
        assert a.coff_proof
        previous=a.reuse_build.resolve();build=previous/'build';old=json.loads((previous/'commands.json').read_text(encoding='utf-8'))
        assert len(old)==2 and [c['name'] for c in old]==['configure','build'] and all(c['returncode']==0 for c in old)
        for c in old:
            path=previous/c['log'];assert sha(path)==c['logSha256'];protected[str(path)]=sha(path)
            shutil.copy2(path,out/path.name);commands.append(dict(c,reusedFrom=str(previous/'commands.json')))
        protected[str(previous/'commands.json')]=sha(previous/'commands.json')
        snapshot=previous.parent/'core-runner-before-cache-proof.py';assert snapshot.is_file();protected[str(snapshot)]=sha(snapshot)
        source_phase=dict(compiledBeforeVerificationFix=True,commands=str(previous/'commands.json'),snapshot=str(snapshot),snapshotSha256=sha(snapshot),
            reason='Raw object identity failed after full recompilation; validate non-runtime metadata with untouched originals, then reuse the completed private build')
        save(out/'commands.json',commands);proof_path=a.coff_proof.resolve()
    else:
        build=out/'build';shutil.copytree(original,build,copy_function=shutil.copy2)
        cache=build/'CMakeCache.txt';renamed=build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt');assert renamed.parent.resolve()==build.resolve()
        cache.rename(renamed);cache.write_bytes(b'')
        run('configure',['cmake','-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cc,
            '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),'-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
            '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)])
        run('build',['cmake','--build',build,'--target','checked_mcu_campaign','--parallel','2'])
        normalizer=ROOT/'engine/integration/qemu-static/verify_coff_relocation.py'
        run('coff-proof',[sys.executable,normalizer,'--before',original,'--after',build,'--output',out/'coff identity'])
        proof_path=out/'coff identity/report.json'
    proof=json.loads(proof_path.read_text(encoding='utf-8'));assert proof['passed'] and Path(proof['before']).resolve()==original.resolve() and Path(proof['after']).resolve()==build.resolve()
    assert proof['commonNormalizedEqual']==80 and not proof['originalsModified'] and not proof['normalizedObjectsLinked']
    protected[str(proof_path)]=sha(proof_path);protected[proof['tool']]=sha(proof['tool']);assert sha(proof['tool'])==proof['toolSha256']
    for i,r in enumerate(proof['rows']):
        assert sha(original/r['path'])==r['raw']['before'] and sha(build/r['path'])==r['raw']['after']
        for label in ('before','after'):
            path=proof_path.parent/(str(i)+'-'+label+'.obj');assert sha(path)==r['normalized'][label]
            protected[str(path)]=sha(path)
    unchanged=sum(sha(build/name)==digest for name,digest in common.items())
    changed=[name for name,digest in bridge.items() if sha(build/name)!=digest]
    assert len(proof['bridgeNormalizedChanged'])==1 and proof['bridgeNormalizedChanged'][0].endswith('time.c.obj')
    assert sha(build/'lqemu_checked_host.lib')!=sha(original/'lqemu_checked_host.lib')
    for target in targets:artifacts[str(build/(target+'.exe'))]=sha(build/(target+'.exe'))
    for name in common:artifacts[str(build/name)]=sha(build/name)
    for name in bridge:artifacts[str(build/name)]=sha(build/name)
    artifacts[str(build/'lqemu_checked_host.lib')]=sha(build/'lqemu_checked_host.lib')
    # Build a new benchmark against the changed static library. The original
    # benchmark/ELFs remain immutable for the later four-composition comparison.
    ninja=(build/'build.ninja').read_text(encoding='utf-8');section=ninja.split('build checked_mcu_group_test.exe:')[1].split('\nbuild ')[0]
    libraries=[v for v in section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split() if v!='lqemu_checked_host.lib']
    inc=[ROOT/p for p in ('core/src','core/include','core/build/_deps/eigen-src','core/build/_deps/nlohmann_json-src/include')]
    bench_source=ROOT/'engine/tests/core_checked_irq_bench.cpp';inputs[str(bench_source)]=sha(bench_source)
    run('build-benchmark',[cc,'/nologo','/std:c++20','/EHsc','/O2','/MD','/DNOMINMAX',*['/I'+str(p) for p in inc],bench_source,
        '/Fo'+str(out)+'/', '/Fe'+str(out/'benchmark.exe'),*[str(build/p) for p in sorted(common)],build/'lqemu_checked_host.lib',*libraries])
    artifacts[str(out/'benchmark.exe')]=sha(out/'benchmark.exe')
    for i,case in enumerate(clients['runs']):
        command=list(case['command']);command[1]=native['provider'];current=dict(env,LASECSIMUL_LQEMU_CLOCK=case['clock'])
        for name in (command[0],command[2]):protected[name]=sha(name)
        run('native-client-'+str(i),command,current);runs.append(dict(name='native-client-'+str(i),kind='client',compiler=case['compiler'],clock=case['clock'],mode=case['mode'],passed=True))
    descriptor=next(c['command'][2] for c in benchmark['commands'] if c['name']=='measured-0-100000');protected[descriptor]=sha(descriptor)
    for factor in ('1','1.5','2','2.5','3','0'):
        for throws in (False,True):
            name='scheduler-'+factor+('-throw' if throws else '')
            run(name,[build/'checked_cpu_scheduler_test.exe',native['provider'],descriptor,factor,*(['throw'] if throws else [])])
            runs.append(dict(name=name,kind='scheduler',factor=factor,throws=throws,passed=True))
    old_commands={c['name']:c for c in corpus['commands']}
    for case in corpus['runs']:
        if case['kind']!='native':continue
        old=old_commands[case['name']];command=[str(build/'checked_sam3x_arduino_adc_corpus_test.exe'),native['provider'],*old['command'][2:]]
        current=dict(env);current.update(old['environment']);text=run('arduino-'+case['name'],command,current)
        path=a.corpus.parent/old['log'];assert sha(path)==old['logSha256'];protected[str(path)]=sha(path)
        trace=lambda s:[line for line in s.splitlines() if line.startswith(('ARDUINO TRACE ','ARDUINO STATE '))]
        assert trace(text)==trace(path.read_text(encoding='utf-8')),case['name']
        runs.append(dict(case,name='arduino-'+case['name'],kind='arduino',traceEqual=True))
    assert sum(r['kind']=='arduino' for r in runs)==48
    verify(native)
    for group in (inputs,protected,artifacts,tools):
        for name,digest in group.items():assert sha(name)==digest,name
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,tools=tools,commands=commands,runs=runs,
        sourceDelta=delta,sourcePhase=source_phase,build=str(build),commonObjects=80,unchangedCommonObjects=unchanged,normalizedCommonObjects=80,
        changedBridgeObjects=changed,normalizedChangedBridgeObjects=proof['bridgeNormalizedChanged'],coffProof=str(proof_path),benchmark=str(out/'benchmark.exe'),
        provider=native['provider'],providerSha256=native['providerSha256'],baselineBenchmark=str(a.benchmark),nativeClosureVerified=True,
        fullHardwareAccepted=False,globalSpeedAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,clients=20,scheduler=12,arduino=48,arduinoEpochs=sum(r.get('epochs',0) for r in runs),commonRawUnchanged=unchanged,commonNormalizedIdentical=80,normalizedChangedBridge=proof['bridgeNormalizedChanged'])))


if __name__=='__main__':main()
