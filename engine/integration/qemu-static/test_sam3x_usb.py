"""Timed UPLL, UOTGHS device control and inactive PIO mux in the real Core.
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
from test_sam3x_sdk_startup import FAMILY


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('previous','arduino','sdk','ipc','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--reuse-binaries',type=Path)
    parser.add_argument('--smoke',action='store_true')
    args=parser.parse_args()
    previous,arduino,sdk,ipc=[json.loads(getattr(args,k).read_text(encoding='utf-8')) for k in ('previous','arduino','sdk','ipc')]
    assert previous['passed'] and not previous['runtimeAccepted'] and arduino['compiled'] and arduino['usbEnabled'] and sdk['passed'] and ipc['passed']
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    protected={str(getattr(args,k).resolve()):sha(getattr(args,k)) for k in ('previous','arduino','sdk','ipc')}
    allowed={ROOT/p for p in ('core/CMakeLists.txt','core/src/mcu/lqemu/CheckedSam3xAdapter.cpp','core/src/mcu/lqemu/CheckedSam3xAdapter.hpp',
        'core/test/core/mcu/CheckedSam3xArduinoBoundaryTest.cpp','engine/CMakeLists.txt','engine/ip/src/sam_pmc.c','engine/ip/include/lqemu/sam_pmc.h')}
    delta={}
    for group in ('inputs','protected','artifacts','tools'):
        for name,digest in previous[group].items():
            current=sha(name)
            if current!=digest:
                assert Path(name) in allowed,name
                delta[name]=dict(previous=digest,current=current)
            else:protected[name]=digest
    for group in ('inputs','artifacts','generated','upstream','linkedInputs'):
        for name,digest in arduino[group].items():
            assert sha(name)==digest,name;protected[name]=digest
    selected=subprocess.check_output(['git','ls-files','core/src','core/include','core/test','core/CMakeLists.txt','engine/ip','engine/chips','engine/core',
        'engine/cpu/include','engine/CMakeLists.txt','engine/tests/sam_pio_test.c','engine/tests/sam_pmc_test.c','engine/tools/compile_chip.py'],cwd=ROOT,text=True).splitlines()
    selected+=['core/test/core/mcu/CheckedSam3xUsbProfileTest.cpp','engine/ip/include/lqemu/sam_uotghs.h','engine/ip/src/sam_uotghs.c',
        'engine/tests/sam_usb_clock_test.c','engine/tests/sam_uotghs_test.c','engine/tests/fixtures/sam3x_usb_control.c','engine/tests/fixtures/sam3x_sdk_state.h',
        'engine/chips/sam3x8e-pio-clock-usb.xml']
    inputs={str(ROOT/p):sha(ROOT/p) for p in selected};inputs[str(Path(__file__).resolve())]=sha(__file__)
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LASECSIMUL_LQEMU_','LASECSIMUL_TEST_','LQEMU_TEST_')):env.pop(key)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    msvc=vc_environment();msvc['PATH']=env['PATH']+';'+msvc['PATH']
    cc=shutil.which('cl',path=msvc['PATH']);gcc=shutil.which('gcc',path=env['PATH'])
    tools={cc:sha(cc),gcc:sha(gcc)};commands=[];artifacts={};generated={};runs=[]

    def run(name,command,current=env,timeout=240):
        command=list(map(str,command));start=time.monotonic()
        p=subprocess.run(command,cwd=ROOT,env=current,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
        log=out/(name+'.log');log.write_bytes(p.stdout)
        commands.append(dict(name=name,command=command,returncode=p.returncode,seconds=time.monotonic()-start,log=log.name,logSha256=sha(log),
            environment={k:v for k,v in current.items() if k.startswith('LASECSIMUL_LQEMU_')}));save(out/'commands.json',commands)
        assert p.returncode==0,(name,p.stdout[-6500:].decode(errors='replace'))
        return p.stdout.decode(errors='replace')

    targets=['checked_sam3x_usb_profile_test','checked_sam3x_sdk_startup_test','checked_sam3x_arduino_boundary_test',
        'checked_sam3x_pio_clock_test','checked_sam3x_ipc_test','checked_avr_ipc_test']
    if args.reuse_binaries:
        reference=json.loads(args.reuse_binaries.read_text(encoding='utf-8'));assert reference['passed'] and reference['smoke']
        for group in ('inputs','protected','artifacts','tools','generated'):
            for name,digest in reference[group].items():assert sha(name)==digest,name;protected[name]=digest
        protected[str(args.reuse_binaries.resolve())]=sha(args.reuse_binaries)
        build,elf,descriptor=map(Path,(reference['build'],reference['elf'],reference['descriptor']));symbols=reference['symbols']
        common,unchanged=reference['commonObjects'],reference['unchangedCommonObjects'];portable=reference['portable']
    else:
        # Exactly two portable compile jobs at a time, toolchains sequential.
        portable={};portable_targets=('sam_pio_test','sam_pmc_test','sam_usb_clock_test','sam_uotghs_test')
        for label,compiler,current in (('gcc',gcc,env),('msvc',cc,msvc)):
            folder=out/('portable-'+label)
            run('portable-configure-'+label,['cmake','-S',ROOT/'engine','-B',folder,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+compiler],current)
            run('portable-build-'+label,['cmake','--build',folder,'--target',*portable_targets,'--parallel','2'],current,600)
            portable[label]={}
            for target in portable_targets:
                file=folder/(target+'.exe');text=run(label+'-'+target,[file],current);portable[label][target]=text.strip();artifacts[str(file)]=sha(file)
        assert portable['gcc']==portable['msvc']
        # Compile only owned application + exact pinned CMSIS startup/system.
        tree=Path(arduino['sources'][0]).parents[6]
        # Locate the export by its tracked /sdk/ prefix, independent of source order.
        tree=Path(str(Path(arduino['sources'][0])).split('\\sdk\\',1)[0])/'sdk'
        assert (tree/FAMILY/'source/gcc/startup_sam3xa.c').is_file()
        startup=tree/FAMILY/'source/gcc/startup_sam3xa.c';system=tree/FAMILY/'source/system_sam3xa.c'
        handlers=sorted(set(re.findall(r'\(void\*\)\s*(\w+_Handler)',startup.read_text(encoding='utf-8')))-
            {'Reset_Handler','SysTick_Handler','PIOB_Handler','PMC_Handler','UOTGHS_Handler'})
        defaults=out/'sam3x_test_handlers.h';defaults.write_text('/* Own fault policy for unused vectors; GPL-3.0-or-later. */\n'+
            '\n'.join(f'void {h}(void) __attribute__((weak,alias("Fault_Handler")));' for h in handlers)+'\n',encoding='utf-8');generated[str(defaults)]=sha(defaults)
        arm={name:Path(shutil.which('arm-none-eabi-'+name,path=env['PATH'])) for name in ('gcc','nm','readelf')}
        tools.update({str(p):sha(p) for p in arm.values()});objects=[]
        includes=[tree/FAMILY/'include',tree/'system/CMSIS/CMSIS/Include',ROOT/'engine/tests/fixtures',out]
        for i,source in enumerate((startup,system,ROOT/'engine/tests/fixtures/sam3x_usb_control.c')):
            obj=out/f'firmware-{i}.o';dep=out/f'firmware-{i}.d'
            run('firmware-'+str(i),[arm['gcc'],'-mcpu=cortex-m3','-mthumb','-std=gnu11','-Os','-g0','-ffreestanding','-fno-builtin',
                '-fno-tree-loop-distribute-patterns','-ffunction-sections','-fdata-sections','-D__SAM3X8E__',*['-I'+str(p) for p in includes],'-MD','-MF',dep,'-c',source,'-o',obj])
            objects.append(obj);artifacts[str(obj)]=sha(obj);generated[str(dep)]=sha(dep)
            body=re.split(r':\s',dep.read_text(encoding='utf-8'),maxsplit=1)[1].replace('\\\n',' ')
            for token in re.findall(r'(?:\\.|[^\s])+',body):
                path=Path(token.replace('\\ ',' ').replace('\\:',':')).resolve();assert path.is_file(),path
                if path.is_relative_to(tree):assert sha(path)==arduino['upstream'][str(path)]
                elif path.is_relative_to(out):generated[str(path)]=sha(path)
                else:inputs[str(path)]=sha(path)
        elf=out/'sam3x-usb-control.elf';linker=tree/'variants/arduino_due_x/linker_scripts/gcc/flash.ld'
        run('firmware-link',[arm['gcc'],'-mcpu=cortex-m3','-mthumb','-nostdlib','-Wl,--gc-sections','-Wl,--build-id=none','-Wl,-e,Reset_Handler','-Wl,-T,'+str(linker),*objects,'-o',elf])
        artifacts[str(elf)]=sha(elf);text=run('firmware-symbols',[arm['nm'],'-n',elf]);run('firmware-segments',[arm['readelf'],'-lW',elf])
        symbols={name:int(address,16) for address,name in re.findall(r'^([0-9a-fA-F]+)\s+\w\s+(\w+)\s*$',text,re.M)}
        assert symbols['exception_table']==0x80000 and symbols['_estack']==0x20088000
        descriptor=out/'sam3x8e-pio-clock-usb.lqchip'
        run('descriptor',[sys.executable,ROOT/'engine/tools/compile_chip.py',ROOT/'engine/chips/sam3x8e-pio-clock-usb.xml','--format','3','--output',descriptor]);artifacts[str(descriptor)]=sha(descriptor)
        original=Path(previous['build']).resolve()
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
    provider=Path(ipc['provider']);assert sha(provider)==previous['providerSha256']
    text=run('profile-contract',[build/'checked_sam3x_usb_profile_test.exe',descriptor]);assert 'mux=drive-release IRQ40=level UPLL=timed rollback=kept' in text
    factors=('0',) if args.smoke else ('1','1.5','2','2.5','3','0')
    grid=[(f,o,m,i,'normal') for f in factors for o in ((0,) if args.smoke else (0,123456789))
        for m in (('service',) if args.smoke else ('exclusive','service')) for i in (('1',) if args.smoke else ('0','1'))]
    if not args.smoke:grid += [('0',0,m,i,'skip-reset') for m in ('exclusive','service') for i in ('0','1')]
    traces={}
    for factor,origin,mode,idle,control in grid:
        env['LASECSIMUL_LQEMU_IDLE_HORIZON']=idle;name=f'usb-{factor}-{origin}-{mode}-idle{idle}-{control}'
        text=run(name,[build/'checked_sam3x_sdk_startup_test.exe',provider,descriptor,elf,factor,origin,mode,hex(symbols['sam_state']),hex(symbols['main']),control])
        assert 'SAM SDK CORE epochs=' in text and 'RAM=poisoned maps=retired' in text
        trace='\n'.join(line for line in text.splitlines() if line.startswith(('SDK TRACE ','SDK STATE ')))
        key=(mode,control)
        if key in traces:assert trace==traces[key],name
        traces[key]=trace;runs.append(dict(name=name,kind='usb',factor=factor,origin=origin,mode=mode,idle=idle,control=control,epochs=3 if mode=='service' else 1,passed=True));save(out/'runs.json',runs)
    for factor in factors:
        for origin in ((0,) if args.smoke else (0,123456789)):
            for idle in (('1',) if args.smoke else ('0','1')):
                env['LASECSIMUL_LQEMU_IDLE_HORIZON']=idle;name=f'arduino-{factor}-{origin}-idle{idle}'
                text=run(name,[build/'checked_sam3x_arduino_boundary_test.exe',provider,descriptor,arduino['elf'],factor,origin,
                    hex(arduino['symbols']['sam_arduino_state']),hex(arduino['symbols']['sam_arduino_initialized']),'usb'])
                assert text.count('state=constructor setup=not-reached')==3 and 'first=PMC-PCER1-ID37' in text
                runs.append(dict(name=name,kind='arduino-expected-refusal',factor=factor,origin=origin,idle=idle,epochs=3,passed=True));save(out/'runs.json',runs)
    if not args.smoke:
        for row in previous['commands']:
            name=row['name']
            if name.startswith('boundary-') and name!='boundary-0-0-idle1':continue
            if name in ('configure','build'):continue
            current=dict(env);current.update(row['environment']);text=run('regression-'+name,[build/Path(row['command'][0]).name,*row['command'][1:]],current)
            old=args.previous.resolve().parent/row['log'];assert sha(old)==row['logSha256']
            extract=lambda value:'\n'.join(line for line in value.splitlines() if line.startswith(('SDK TRACE ','SDK STATE ','SAM TRACE ','ARDUINO BOUNDARY ')))
            assert extract(text)==extract(old.read_text(encoding='utf-8')),name
            runs.append(dict(name='regression-'+name,kind='regression',traceEqual=True,passed=True))
        for row in ipc['commands']:
            if not row['name'].startswith('ipc-'):continue
            current=dict(env);current.update(row['environment']);name='new-profile-'+row['name']
            text=run(name,[build/'checked_sam3x_ipc_test.exe',provider,descriptor,sdk['elf'],row['command'][-1]],current)
            assert text.count('SAM IPC EPOCH ')==3 and 'feedback=electrical' in text
            runs.append(dict(name=name,kind='factory',epochs=3,passed=True))
    for target in targets:artifacts[str(build/(target+'.exe'))]=sha(build/(target+'.exe'))
    artifacts[str(build/'lqemu_checked_host.lib')]=sha(build/'lqemu_checked_host.lib')
    for name,digest in {**inputs,**protected,**artifacts,**tools,**generated}.items():assert sha(name)==digest,name
    save(out/'report.json',dict(passed=True,smoke=args.smoke,inputs=inputs,protected=protected,artifacts=artifacts,tools=tools,generated=generated,
        commands=commands,runs=runs,build=str(build),elf=str(elf),descriptor=str(descriptor),symbols=symbols,portable=portable,
        sourceDelta=delta,commonObjects=common,unchangedCommonObjects=unchanged,providerSha256=previous['providerSha256'],
        arduinoElfSha256=sha(arduino['elf']),runtimeArduinoAccepted=False,usbHostEndpointAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,output=str(out),processes=len(runs),runtimeArduinoAccepted=False)))


if __name__=='__main__':main()
