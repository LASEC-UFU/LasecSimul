"""Original Arduino ADC corpus through native IRQs and the actual editor/Core IPC.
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
import time
import uuid
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ('adc','firmware','editor','output'):parser.add_argument('--'+key,type=Path,required=True)
    parser.add_argument('--smoke',action='store_true');parser.add_argument('--reuse-binaries',type=Path)
    parser.add_argument('--phase-smoke',type=Path);parser.add_argument('--phase-commands',type=Path);parser.add_argument('--phase-sources',type=Path)
    args=parser.parse_args()
    adc,firmware,editor=[json.loads(getattr(args,k).read_text(encoding='utf-8')) for k in ('adc','firmware','editor')]
    assert adc['passed'] and not adc['smoke'] and firmware['compiled'] and firmware['usbEnabled'] and editor['passed']
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    protected={str(getattr(args,k).resolve()):sha(getattr(args,k)) for k in ('adc','firmware','editor')};delta={}
    for group in ('inputs','protected','artifacts','tools'):
        for name,digest in adc[group].items():
            if sha(name)!=digest:
                assert Path(name) in {ROOT/'core/CMakeLists.txt',ROOT/'engine/integration/qemu-static/test_sam3x_adc.py'},name
                delta[name]=dict(previous=digest,current=sha(name))
            else:protected[name]=digest
    for name,digest in editor['inputs'].items():
        if sha(name)!=digest:
            assert Path(name)==ROOT/'extension/src/mcu/checkedSam3xEditor.realCore.test.ts',name
            delta[name]=dict(previous=digest,current=sha(name))
        else:protected[name]=digest
    for name,digest in editor['artifacts'].items():assert sha(name)==digest,name;protected[name]=digest
    for group in ('inputs','artifacts','generated','upstream','linkedInputs'):
        for name,digest in firmware[group].items():assert sha(name)==digest,name;protected[name]=digest
    selected=subprocess.check_output(['git','ls-files','core/src','core/include','core/test','core/CMakeLists.txt','engine/ip','engine/chips','engine/core',
        'engine/cpu/include','engine/CMakeLists.txt','extension/src','extension/test','test/fixtures/projects',
        'extension/package.json','extension/package-lock.json','extension/tsconfig.json','extension/tsconfig.test.json'],cwd=ROOT,text=True).splitlines()
    selected=[p for p in selected if Path(p).suffix.lower() in ('.c','.h','.cpp','.hpp','.xml','.py','.ts','.js','.cjs','.json','.css','.lsproj','.txt')]
    selected+=['core/test/core/mcu/CheckedSam3xArduinoAdcCorpusTest.cpp','engine/tests/fixtures/sam3x_arduino_adc_corpus.cpp',
        'engine/integration/qemu-static/build_sam3x_arduino.py']
    inputs={str(ROOT/p):sha(ROOT/p) for p in selected};inputs[str(Path(__file__).resolve())]=sha(__file__)
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    env.update(PATH='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'],
        NODE_PATH=str(ROOT/'extension/node_modules'),LASECSIMUL_LQEMU_CLOCK='rational')
    msvc=vc_environment();msvc['PATH']=env['PATH']+';'+msvc['PATH'];cc=shutil.which('cl',path=msvc['PATH'])
    node=Path(shutil.which('node',path=env['PATH']));tsc=ROOT/'extension/node_modules/typescript/bin/tsc'
    tools={str(node):sha(node),cc:sha(cc),str(tsc):sha(tsc)}
    for p in (tsc.parent.parent/'lib').glob('*.js'):tools[str(p)]=sha(p)
    commands=[];artifacts={};runs=[];cache={};phase=None;phase_cache={}
    if args.phase_smoke:
        assert not args.smoke and args.reuse_binaries and args.phase_commands and args.phase_sources
        prior=json.loads(args.phase_smoke.read_text(encoding='utf-8'));assert prior['passed'] and prior['smoke']
        history=json.loads(args.phase_sources.read_text(encoding='utf-8'))
        for group in ('inputs','protected','artifacts','tools'):
            for name,digest in prior[group].items():
                if sha(name)!=digest:
                    assert group=='inputs' and name in history and sha(history[name]['path'])==digest,name
                    protected[history[name]['path']]=digest
                else:protected[name]=digest
        for path in (args.phase_smoke,args.phase_commands,args.phase_sources):protected[str(path.resolve())]=sha(path)
        for c in json.loads(args.phase_commands.read_text(encoding='utf-8')):
            if c['returncode'] or not c['name'].startswith(('native-','repair-idle-')):continue
            source=args.phase_commands.parent/c['log'];assert sha(source)==c['logSha256']
            executable=c['command'][0];assert sha(executable)==prior['artifacts'][executable]
            protected[str(source.resolve())]=sha(source);phase_cache[c['name']]=c
        assert len(phase_cache)==72
        phase=dict(smoke=str(args.phase_smoke.resolve()),commands=str(args.phase_commands.resolve()),
            sources=str(args.phase_sources.resolve()),history=history,scope='native positive circuit/assertions and old idle repair unchanged; error-load fix only in negative branch and editor')

    def run(name,command,current=env,timeout=240):
        command=list(map(str,command));selected_env={k:v for k,v in current.items() if k.startswith(('LQEMU_','LASECSIMUL_LQEMU_'))}
        if name in cache and cache[name]['command']==command and cache[name]['environment']==selected_env:
            c=cache[name];source=args.reuse_binaries.parent/c['log'];assert sha(source)==c['logSha256']
            data=source.read_bytes();(out/c['log']).write_bytes(data);commands.append(dict(c,reusedFrom=str(args.reuse_binaries.resolve())))
            save(out/'commands.json',commands);return data.decode(errors='replace')
        if name in phase_cache:
            c=phase_cache[name]
            assert Path(c['command'][0]).name==Path(command[0]).name and c['command'][1:]==command[1:] and c['environment']==selected_env,name
            source=args.phase_commands.parent/c['log'];assert sha(source)==c['logSha256'];data=source.read_bytes()
            (out/c['log']).write_bytes(data);commands.append(dict(c,reusedFrom=str(args.phase_commands.resolve()),sourcePhase='before-error-load-fix'))
            save(out/'commands.json',commands);return data.decode(errors='replace')
        start=time.monotonic();p=subprocess.run(command,cwd=ROOT,env=current,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
        log=out/(name+'.log');log.write_bytes(p.stdout)
        commands.append(dict(name=name,command=command,environment=selected_env,returncode=p.returncode,seconds=time.monotonic()-start,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);assert p.returncode==0,(name,p.stdout[-9000:].decode(errors='replace'))
        return p.stdout.decode(errors='replace')

    targets=['checked_sam3x_arduino_adc_corpus_test','checked_sam3x_arduino_test','checked_sam3x_adc_profile_test','checked_sam3x_ipc_test']
    if args.reuse_binaries:
        smoke=json.loads(args.reuse_binaries.read_text(encoding='utf-8'));assert smoke['passed'] and smoke['smoke']
        for group in ('inputs','protected','artifacts','tools'):
            for name,digest in smoke[group].items():assert sha(name)==digest,name;protected[name]=digest
        protected[str(args.reuse_binaries.resolve())]=sha(args.reuse_binaries)
        build,ts=map(Path,(smoke['build'],smoke['ts']));common=smoke['commonObjects'];unchanged=smoke['unchangedCommonObjects']
        for c in smoke['commands']:
            if c['name'].startswith(('native-','adc-contract')):
                source=args.reuse_binaries.parent/c['log'];assert sha(source)==c['logSha256'];protected[str(source.resolve())]=sha(source);cache[c['name']]=c
    else:
        original=Path(adc['build']);before={str(p.relative_to(original)):sha(p) for p in (original/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')}
        for p in original.rglob('*.obj'):protected[str(p)]=sha(p)
        for name in ('CMakeCache.txt','build.ninja','lqemu_checked_host.lib'):protected[str(original/name)]=sha(original/name)
        build=out/'build';shutil.copytree(original,build,copy_function=shutil.copy2)
        (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));(build/'CMakeCache.txt').write_bytes(b'')
        run('core-configure',['cmake','-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cc,
            '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),'-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
            '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)],msvc)
        run('core-build',['cmake','--build',build,'--target','checked_mcu_campaign','--parallel','2'],msvc,600)
        common=len(before);unchanged=sum(sha(build/name)==digest for name,digest in before.items())
        for target in targets:artifacts[str(build/(target+'.exe'))]=sha(build/(target+'.exe'))
        artifacts[str(build/'lqemu_checked_host.lib')]=sha(build/'lqemu_checked_host.lib')
        ts=out/'ts';run('typescript',[node,tsc,'-p',ROOT/'extension/tsconfig.test.json','--outDir',ts,'--pretty','false'],timeout=300)
        for p in ts.rglob('*.js'):artifacts[str(p)]=sha(p)
    descriptor=Path(adc['descriptor']);provider=next(Path(n) for n,d in adc['protected'].items() if Path(n).name=='lqemu-cpu-arm.dll' and d==adc['providerSha256'])
    assert sha(provider)==adc['providerSha256']
    assert 'IRQ37=level' in run('adc-contract',[build/'checked_sam3x_adc_profile_test.exe',descriptor])
    factors=('0',) if args.smoke else ('1','1.5','2','2.5','3','0');traces={}
    for factor in factors:
        for origin in ((0,) if args.smoke else (0,123456789)):
            for mode in (('service',) if args.smoke else ('exclusive','service')):
                for idle in (('1',) if args.smoke else ('0','1')):
                    name=f'native-{factor}-{origin}-{mode}-idle{idle}';current=dict(env,LASECSIMUL_LQEMU_IDLE_HORIZON=idle)
                    command=[build/'checked_sam3x_arduino_adc_corpus_test.exe',provider,descriptor,firmware['elf'],factor,origin,mode,
                        hex(firmware['symbols']['sam_arduino_state']),hex(firmware['symbols']['sam_arduino_initialized'])]
                    text=run(name,command,current);epochs=3 if mode=='service' else 1
                    assert f'ARDUINO ADC CORPUS epochs={epochs} USB=enabled SDK=original analog=12x10,12 IRQ37=53 numeric=15 permuted=3' in text
                    for epoch in range(epochs):
                        rows=[re.sub(r'^(ARDUINO (?:TRACE|STATE)) \d+ ',r'\1 ',l) for l in text.splitlines() if l.startswith((f'ARDUINO TRACE {epoch} ',f'ARDUINO STATE {epoch} '))]
                        key=(origin,mode,epoch);assert rows
                        if key in traces:assert rows==traces[key],(name,epoch,'virtual trace changed')
                        else:traces[key]=rows
                    runs.append(dict(name=name,kind='native',factor=factor,origin=origin,mode=mode,idle=idle,epochs=epochs,passed=True))
    if not args.smoke:
        # Repair the prior collector's mislabeled idle=0 grid. The old
        # FAST_FORWARD environment key was ignored; HORIZON=0 is authoritative.
        old_runs={r['name']:r for r in adc['runs'] if r['kind']=='arduino' and r['idle']=='0'}
        assert len(old_runs)==24
        for old in adc['commands']:
            if old['name'] not in old_runs:continue
            row=old_runs[old['name']];current=dict(env,LASECSIMUL_LQEMU_IDLE_HORIZON='0')
            text=run('repair-idle-'+old['name'],[build/'checked_sam3x_arduino_test.exe',*old['command'][1:]],current)
            source=args.adc.parent/old['log'];assert sha(source)==old['logSha256'];protected[str(source.resolve())]=sha(source)
            extract=lambda body:[l for l in body.splitlines() if l.startswith(('ARDUINO TRACE ','ARDUINO STATE '))]
            assert extract(text)==extract(source.read_bytes().decode(errors='replace')),old['name']
            runs.append(dict(name='repair-idle-'+old['name'],kind='idle-repair',factor=row['factor'],origin=row['origin'],mode=row['mode'],idle='0',epochs=row['epochs'],passed=True))
        for mode in ('exclusive','service'):
            name='wrong-voltage-'+mode;command=[build/'checked_sam3x_arduino_adc_corpus_test.exe',provider,descriptor,firmware['elf'],'0','0',mode,
                hex(firmware['symbols']['sam_arduino_state']),hex(firmware['symbols']['sam_arduino_initialized']),'wrong-voltage']
            text=run(name,command,dict(env,LASECSIMUL_LQEMU_IDLE_HORIZON='1'));epochs=3 if mode=='service' else 1
            assert text.count('wrong-voltage=detected guest-error=20 success=absent')==epochs
            runs.append(dict(name=name,kind='negative',epochs=epochs,passed=True))
    host=build/'checked_sam3x_ipc_test.exe'
    for factor in (('0',) if args.smoke else (*factors,'switch')):
        for idle in (('1',) if args.smoke else ('0','1')):
            name=f'ui-{factor}-idle{idle}';state=out/(name+'-state.json')
            current=dict(env,LQEMU_SAM_REAL_HOST=str(host),LQEMU_SAM_REAL_PROVIDER=str(provider),LQEMU_SAM_REAL_DESCRIPTOR=str(descriptor),
                LQEMU_SAM_REAL_FIRMWARE=firmware['elf'],LQEMU_SAM_EDITOR_RATE=factor,LQEMU_SAM_EDITOR_CORPUS='1',
                LQEMU_SAM_EDITOR_STATE_OUT=str(state),LASECSIMUL_LQEMU_IDLE_HORIZON=idle)
            text=run(name,[node,ts/'src/mcu/checkedSam3xEditor.realCore.test.js'],current)
            assert 'SAM EDITOR passed=1 epochs=2' in text and 'SAM EDITOR ADC CORPUS analog=12x10,12 external=15 IRQ37=53' in text
            artifacts[str(state)]=sha(state);runs.append(dict(name=name,kind='editor',factor=factor,idle=idle,epochs=2,passed=True))
    if not args.smoke:
        # Prior branch and AVR flows on the new host; rendering code unchanged.
        for label,case,script,host_key,state_key in (
            ('sam','sam-0-idle1','checkedSam3xEditor.realCore.test.js','LQEMU_SAM_REAL_HOST','LQEMU_SAM_EDITOR_STATE_OUT'),
            ('avr328','atmega328p-0','checkedMcuFirmware.realCore.test.js','LQEMU_AVR_REAL_HOST','LQEMU_AVR_REAL_STATE_OUT'),
            ('avr32u4','atmega32u4-0','checkedMcuFirmware.realCore.test.js','LQEMU_AVR_REAL_HOST','LQEMU_AVR_REAL_STATE_OUT')):
            old=next(c for c in editor['commands'] if c['name']==case);current=dict(env);current.update(old['environment'])
            current[host_key]=str(host);state=out/('control-'+label+'-state.json');current[state_key]=str(state)
            text=run('control-'+label,[node,ts/'src/mcu'/script],current)
            assert 'epochs=2' in text and 'shutdown=clean' in text
            artifacts[str(state)]=sha(state);runs.append(dict(name='control-'+label,kind='regression',epochs=2,passed=True))
    for group in (inputs,protected,artifacts,tools):
        for name,digest in group.items():assert sha(name)==digest,name
    save(out/'report.json',dict(passed=True,smoke=args.smoke,inputs=inputs,protected=protected,artifacts=artifacts,tools=tools,commands=commands,runs=runs,
        sourceDelta=delta,build=str(build),ts=str(ts),descriptor=str(descriptor),provider=str(provider),firmware=firmware['elf'],
        providerSha256=sha(provider),firmwareSha256=sha(firmware['elf']),commonObjects=common,unchangedCommonObjects=unchanged,
        sourcePhase=phase,nativeIrq37Accepted=True,editorCorpusAccepted=True,fullArduinoCorpusAccepted=False,fullAdcAccepted=False,fullDueBoardAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,smoke=args.smoke,processes=len(runs)+1,epochs=sum(r['epochs'] for r in runs),report=str(out/'report.json'))))


if __name__=='__main__':main()
