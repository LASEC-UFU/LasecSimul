"""SAM software ADC and original USB-enabled Arduino execution in the real Core.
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
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ('usb','arduino','ipc','output'):
        parser.add_argument('--'+key,type=Path,required=True)
    parser.add_argument('--reuse-binaries',type=Path)
    parser.add_argument('--resume-commands',type=Path)
    parser.add_argument('--smoke',action='store_true')
    args=parser.parse_args()
    usb,arduino,ipc=[json.loads(getattr(args,k).read_text(encoding='utf-8')) for k in ('usb','arduino','ipc')]
    assert usb['passed'] and not usb['smoke'] and not usb['runtimeArduinoAccepted']
    assert arduino['compiled'] and arduino['usbEnabled'] and ipc['passed']
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    allowed={ROOT/p for p in ('core/CMakeLists.txt','core/src/mcu/lqemu/CheckedSam3xAdapter.cpp',
        'core/src/mcu/lqemu/CheckedSam3xAdapter.hpp','engine/CMakeLists.txt','engine/ip/src/sam_pmc.c','engine/ip/include/lqemu/sam_pmc.h',
        'engine/integration/qemu-static/build_sam3x_arduino.py')}
    protected={str(getattr(args,k).resolve()):sha(getattr(args,k)) for k in ('usb','arduino','ipc')};delta={}
    for group in ('inputs','protected','artifacts','tools','generated'):
        for name,digest in usb[group].items():
            current=sha(name)
            if current!=digest:
                assert Path(name) in allowed,name
                delta[name]=dict(previous=digest,current=current)
            else:protected[name]=digest
    for group in ('inputs','artifacts','generated','upstream','linkedInputs'):
        for name,digest in arduino[group].items():
            assert sha(name)==digest,name;protected[name]=digest
    selected=subprocess.check_output(['git','ls-files','core/src','core/include','core/test','core/CMakeLists.txt','engine/ip','engine/chips','engine/core',
        'engine/cpu/include','engine/CMakeLists.txt','engine/tests/sam_pio_test.c','engine/tests/sam_pmc_test.c',
        'engine/tests/sam_usb_clock_test.c','engine/tests/sam_uotghs_test.c','engine/tools/compile_chip.py'],cwd=ROOT,text=True).splitlines()
    selected+=['engine/ip/include/lqemu/sam_adc.h','engine/ip/src/sam_adc.c','engine/tests/sam_adc_test.c',
        'core/test/core/mcu/CheckedSam3xArduinoTest.cpp','core/test/core/mcu/CheckedSam3xAdcProfileTest.cpp','engine/chips/sam3x8e-pio-clock-usb-adc.xml',
        'engine/tests/fixtures/sam3x_arduino_adc_sketch.cpp','engine/integration/qemu-static/build_sam3x_arduino.py']
    inputs={str(ROOT/p):sha(ROOT/p) for p in selected};inputs[str(Path(__file__).resolve())]=sha(__file__)
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LASECSIMUL_LQEMU_','LASECSIMUL_TEST_','LQEMU_TEST_')):env.pop(key)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    msvc=vc_environment();msvc['PATH']=env['PATH']+';'+msvc['PATH']
    cc=shutil.which('cl',path=msvc['PATH']);gcc=shutil.which('gcc',path=env['PATH'])
    tools={cc:sha(cc),gcc:sha(gcc)};commands=[];artifacts={};runs=[];cached={};resume=None
    if args.resume_commands:
        assert args.reuse_binaries and not args.smoke
        records=json.loads(args.resume_commands.read_text(encoding='utf-8'))
        assert len({c['name'] for c in records})==len(records)
        runner_source=args.resume_commands.parent/'runner-before-resume.py'
        assert runner_source.is_file()
        protected[str(args.resume_commands.resolve())]=sha(args.resume_commands)
        protected[str(runner_source.resolve())]=sha(runner_source)
        for c in records:
            log=args.resume_commands.parent/c['log']
            assert c['returncode']==0 and sha(log)==c['logSha256']
            protected[str(log.resolve())]=sha(log);cached[c['name']]=c
        resume=dict(commands=str(args.resume_commands.resolve()),commandsSha256=sha(args.resume_commands),
            runnerSource=str(runner_source.resolve()),runnerSourceSha256=sha(runner_source),reusedCommands=0)

    def run(name,command,current=env,timeout=240):
        command=list(map(str,command));start=time.monotonic()
        selected_env={k:v for k,v in current.items() if k.startswith('LASECSIMUL_LQEMU_')}
        if name in cached:
            old=cached[name];assert old['command']==command and old['environment']==selected_env,name
            data=(args.resume_commands.parent/old['log']).read_bytes();assert sha(args.resume_commands.parent/old['log'])==old['logSha256']
            (out/old['log']).write_bytes(data);record=dict(old,reusedFrom=str(args.resume_commands.resolve()))
            commands.append(record);save(out/'commands.json',commands);resume['reusedCommands']+=1
            return data.decode(errors='replace')
        p=subprocess.run(command,cwd=ROOT,env=current,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
        log=out/(name+'.log');log.write_bytes(p.stdout)
        commands.append(dict(name=name,command=command,returncode=p.returncode,seconds=time.monotonic()-start,log=log.name,
            logSha256=sha(log),environment=selected_env))
        save(out/'commands.json',commands)
        assert p.returncode==0,(name,p.stdout[-7500:].decode(errors='replace'))
        return p.stdout.decode(errors='replace')

    targets=['checked_sam3x_arduino_test','checked_sam3x_adc_profile_test','checked_sam3x_usb_profile_test','checked_sam3x_sdk_startup_test',
        'checked_sam3x_arduino_boundary_test','checked_sam3x_pio_clock_test','checked_sam3x_ipc_test','checked_avr_ipc_test']
    if args.reuse_binaries:
        reference=json.loads(args.reuse_binaries.read_text(encoding='utf-8'));assert reference['passed'] and reference['smoke']
        for group in ('inputs','protected','artifacts','tools'):
            for name,digest in reference[group].items():
                if sha(name)!=digest:
                    assert resume and Path(name).resolve()==Path(__file__).resolve() and group=='inputs',name
                    assert digest==resume['runnerSourceSha256']
                    delta[name]=dict(previous=digest,current=sha(name),scope='runner resume and legacy epoch metadata; compiled sources unchanged')
                else:protected[name]=digest
        protected[str(args.reuse_binaries.resolve())]=sha(args.reuse_binaries)
        build,descriptor=map(Path,(reference['build'],reference['descriptor']));portable=reference['portable']
        common,unchanged=reference['commonObjects'],reference['unchangedCommonObjects']
    else:
        portable={};portable_targets=('sam_pio_test','sam_pmc_test','sam_usb_clock_test','sam_uotghs_test','sam_adc_test')
        for label,compiler,current in (('gcc',gcc,env),('msvc',cc,msvc)):
            folder=out/('portable-'+label)
            run('portable-configure-'+label,['cmake','-S',ROOT/'engine','-B',folder,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+compiler],current)
            run('portable-build-'+label,['cmake','--build',folder,'--target',*portable_targets,'--parallel','2'],current,600)
            portable[label]={}
            for target in portable_targets:
                file=folder/(target+'.exe');portable[label][target]=run(label+'-'+target,[file],current).strip();artifacts[str(file)]=sha(file)
        assert portable['gcc']==portable['msvc']
        descriptor=out/'sam3x8e-pio-clock-usb-adc.lqchip'
        run('descriptor',[sys.executable,ROOT/'engine/tools/compile_chip.py',ROOT/'engine/chips/sam3x8e-pio-clock-usb-adc.xml','--format','3','--output',descriptor]);artifacts[str(descriptor)]=sha(descriptor)
        original=Path(usb['build']).resolve()
        for path in original.rglob('*.obj'):protected[str(path)]=sha(path)
        for name in ('CMakeCache.txt','build.ninja','lqemu_checked_host.lib'):protected[str(original/name)]=sha(original/name)
        build=out/'build';shutil.copytree(original,build,copy_function=shutil.copy2)
        (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));(build/'CMakeCache.txt').write_bytes(b'')
        before={str(p.relative_to(build)):sha(p) for p in (build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')}
        run('core-configure',['cmake','-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cc,
            '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),'-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
            '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)],msvc)
        run('core-build',['cmake','--build',build,'--target','checked_mcu_campaign','--parallel','2'],msvc,600)
        common=len(before);unchanged=sum(sha(build/name)==digest for name,digest in before.items())
        for target in targets:artifacts[str(build/(target+'.exe'))]=sha(build/(target+'.exe'))
        artifacts[str(build/'lqemu_checked_host.lib')]=sha(build/'lqemu_checked_host.lib')
    provider=Path(ipc['provider']);assert sha(provider)==usb['providerSha256']
    contract=run('adc-profile-contract',[build/'checked_sam3x_adc_profile_test.exe',descriptor])
    assert 'IRQ37=level sample=accepted-phase future-input=held ownership=restored clock-rollback=kept restart=reset' in contract
    factors=('0',) if args.smoke else ('1','1.5','2','2.5','3','0');traces={}
    for factor in factors:
        for origin in ((0,) if args.smoke else (0,123456789)):
            for mode in (('service',) if args.smoke else ('exclusive','service')):
                for idle in (('1',) if args.smoke else ('0','1')):
                    name=f'arduino-{factor}-{origin}-{mode}-idle{idle}';current=dict(env);current['LASECSIMUL_LQEMU_IDLE_FAST_FORWARD']=idle
                    text=run(name,[build/'checked_sam3x_arduino_test.exe',provider,descriptor,arduino['elf'],factor,origin,mode,
                        hex(arduino['symbols']['sam_arduino_state']),hex(arduino['symbols']['sam_arduino_initialized'])],current)
                    epochs=3 if mode=='service' else 1
                    assert f'ARDUINO CORE epochs={epochs} USB=enabled SDK=original ADC=A0-512 setup=real loop=real RAM=poisoned maps=retired' in text
                    # Firmware MMIO and returned time values must remain exactly
                    # equal across wall-time factors and idle implementations.
                    for epoch in range(epochs):
                        rows=[re.sub(r'^(ARDUINO (?:TRACE|STATE)) \d+ ',r'\1 ',line) for line in text.splitlines()
                            if line.startswith((f'ARDUINO TRACE {epoch} ',f'ARDUINO STATE {epoch} '))]
                        key=(origin,mode,epoch);assert rows
                        if key in traces:assert rows==traces[key],(name,epoch,'virtual trace changed')
                        else:traces[key]=rows
                    runs.append(dict(name=name,kind='arduino',factor=factor,origin=origin,mode=mode,idle=idle,epochs=epochs,passed=True))
    # Replay all previous executable regressions on the new host, preserving
    # their descriptors/ELFs and checking their independently recorded traces.
    old_root=args.usb.parent
    selected_commands=usb['commands'] if not args.smoke else [usb['commands'][0]]
    for old in selected_commands:
        executable=Path(old['command'][0]);
        if executable.suffix.lower()!='.exe' or not executable.name.startswith('checked_'):continue
        command=[build/executable.name,*old['command'][1:]];current=dict(env);current.update(old['environment'])
        text=run('previous-'+old['name'],command,current)
        prior=(old_root/old['log']).read_bytes();assert sha(old_root/old['log'])==old['logSha256']
        # Scheduler logs may contain wall-time statistics; finite test traces do not.
        prefix=('SDK TRACE ','SDK STATE ','ARDUINO BOUNDARY ')
        extract=lambda t:[line for line in t.splitlines() if line.startswith(prefix)]
        assert extract(text)==extract(prior.decode(errors='replace')),old['name']
        previous_run=next((r for r in usb['runs'] if r['name']==old['name']),None)
        summaries=re.findall(r'\bepochs=(\d+)\b',text)
        epochs=int(summaries[-1]) if summaries else 0
        if previous_run and 'epochs' in previous_run:assert epochs==previous_run['epochs'],old['name']
        runs.append(dict(name='previous-'+old['name'],kind='regression',epochs=epochs,passed=True))
    for group in (inputs,protected,tools,artifacts):
        for name,digest in group.items():assert sha(name)==digest,name
    report=dict(passed=True,smoke=args.smoke,inputs=inputs,protected=protected,artifacts=artifacts,tools=tools,
        commands=commands,runs=runs,build=str(build),descriptor=str(descriptor),portable=portable,sourceDelta=delta,resume=resume,
        providerSha256=sha(provider),arduinoElfSha256=sha(arduino['elf']),commonObjects=common,unchangedCommonObjects=unchanged,
        runtimeArduinoSketchAccepted=True,fullArduinoCorpusAccepted=False,fullAdcAccepted=False,fullAuditComplete=False)
    save(out/'report.json',report)
    print(json.dumps(dict(passed=True,smoke=args.smoke,processes=len(runs),epochs=sum(r['epochs'] for r in runs),
        unchangedCommonObjects=unchanged,commonObjects=common,report=str(out/'report.json'))))


if __name__=='__main__':main()
