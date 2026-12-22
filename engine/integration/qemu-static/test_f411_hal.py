"""Exercise pinned STM32Cube HAL on the F411CE 100 MHz clock-control slice.
Fresh Core build; the unchanged provider is supplied with its accepted digest.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess,time
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment,NATIVE

def main():
    if not __debug__:raise SystemExit('Service verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('output','library','native-manifest','eigen','json'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--jobs',type=int,default=8)
    parser.add_argument('--compiler',choices=('msvc','gcc'),default='msvc')
    a=parser.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    accepted=json.loads(a.native_manifest.read_text())
    assert accepted['passed'] and sha(a.library)==accepted['providerSha256']
    for name in NATIVE:assert sha(ROOT/name)==accepted['published'][name],name
    for name,digest in accepted['protected'].items():assert sha(name)==digest,name
    paths=set()
    for prefix in ('core/src','core/include','core/cmake','core/test','engine/core','engine/chips','engine/ip','engine/periph','engine/signal','engine/cpu/include','project/schema/block-library','test/core/simulation'):
        paths.update(p for p in (ROOT/prefix).rglob('*') if p.is_file() and p.suffix in ('.cpp','.hpp','.c','.h','.inc','.cmake','.json','.xml','.txt','.py','.md','.def'))
    paths.update(ROOT/name for name in ('core/CMakeLists.txt',*NATIVE))
    paths.update(ROOT/name for name in ('engine/tests/fixtures/st_f411_core.S','engine/tests/fixtures/st_gpio_core.S','engine/tests/fixtures/st_exti_core.S','engine/tests/fixtures/st_rcc_core.S','engine/tests/st_rcc_test.c','engine/tests/st_clock_control_test.c','engine/tests/st_rcc_limits_test.c','engine/tools/compile_chip.py'))
    from build_checked_f411_hal import inputs as f411_inputs,FIXTURE,VENDOR,command as f411_command
    from build_checked_f401_hal import inputs as f401_inputs,command as f401_command
    firmware_inputs=set(f411_inputs()+f401_inputs())
    vendor={str(p.relative_to(ROOT)):sha(p) for p in firmware_inputs if VENDOR in p.parents}
    save(a.output/'vendor-inputs.json',vendor)
    paths.update(p for p in firmware_inputs if VENDOR not in p.parents)
    paths.add(Path(__file__).resolve());bindings={}
    for source in sorted(paths):
        relative=source.relative_to(ROOT).as_posix();bindings[relative]=sha(source)
        dest=a.output/'sources'/relative
        if dest.suffix not in ('.txt','.json','.log','.py'):dest=dest.with_name(dest.name+'.txt')
        dest.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(source,dest)
    external={str(p.resolve()):sha(p) for p in (a.library,a.native_manifest)}
    deps={name:{str(p.relative_to(root)):sha(p) for p in root.rglob('*') if p.is_file() and '.git' not in p.parts} for name,root in [('eigen',a.eigen),('json',a.json)]}
    save(a.output/'dependencies.json',deps)
    save(a.output/'epoch.json',dict(head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip(),sources=bindings,external=external,protected=accepted['protected']))
    env=vc_environment();env['PATH']='C:/Program Files/CMake/bin;'+env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    compiler=['-DCMAKE_C_COMPILER=cl','-DCMAKE_CXX_COMPILER=cl']
    if a.compiler=='gcc':
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        compiler=['-DCMAKE_C_COMPILER=gcc','-DCMAKE_CXX_COMPILER=g++']
    targets=['checked_f411_hal_test','checked_stm32_hal_test','checked_st_clock_control_ip_test','checked_st_rcc_clock_ip_test','checked_st_rcc_limits_ip_test']
    commands=[]
    def run(command,name,timeout=600):
        commands.append(dict(name=name,command=[str(s) for s in command],clock=env['LASECSIMUL_LQEMU_CLOCK']));save(a.output/'commands.json',commands)
        start=time.monotonic()
        with (a.output/(name+'.log')).open('wb') as log:
            result=subprocess.run(command,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=timeout)
        commands[-1].update(returncode=result.returncode,seconds=time.monotonic()-start);save(a.output/'commands.json',commands)
        assert result.returncode==0,(name,result.returncode)
    build=a.output/'build'
    run(['cmake','-S',str(ROOT/'core'),'-B',str(build),'-G','Ninja',*compiler,'-DCMAKE_BUILD_TYPE=Release',
         '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(a.eigen),'-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(a.json),
         '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)],'configure')
    run(['cmake','--build',str(build),'--target','checked_mcu_campaign','--parallel',str(a.jobs)],'build',1200)
    for name,digest in bindings.items():assert sha(ROOT/name)==digest,('mutated source',name)
    for name,digest in external.items():assert sha(name)==digest,('mutated input',name)
    import sys
    sys.path.insert(0,str(ROOT/'engine/tools'))
    from compile_chip import compile_descriptor
    descriptor=a.output/'stm32f411ce-hal.lqchip';descriptor.write_bytes(compile_descriptor(ROOT/'engine/chips/stm32f411ce-hal.xml',3)[0])
    reference=a.output/'stm32f401re-hal.lqchip';reference.write_bytes(compile_descriptor(ROOT/'engine/chips/stm32f401re-hal.xml',3)[0])
    arm=Path('C:/SourceCode/tools/msys64/ucrt64/bin/arm-none-eabi-gcc.exe')
    env['PATH']=str(arm.parent)+';'+env['PATH']
    modes=('normal','bad-flash','bad-vos','bad-gpio-byte','bad-flash-byte')
    for mode in modes:run(f411_command(arm,a.output/(mode+'.elf'),mode),'firmware-'+mode)
    run(f401_command(arm,a.output/'f401-normal.elf','normal'),'firmware-f401')
    cases=[]
    for factor in ('1','1.5','2','2.5','3','0'):
        for origin in ('0','123456789'):
            name='f411-hal-'+factor+'-'+origin
            run([str(build/'checked_f411_hal_test.exe'),str(a.library),str(descriptor),str(a.output/'normal.elf'),factor,origin,'normal'],name,90);cases.append(name)
    for mode in ('stop',*modes[1:]):
        name='f411-hal-'+mode;firmware=a.output/((mode if mode!='stop' else 'normal')+'.elf')
        run([str(build/'checked_f411_hal_test.exe'),str(a.library),str(descriptor),str(firmware),'0','123456789',mode],name,90);cases.append(name)
    env['LASECSIMUL_LQEMU_CLOCK']='legacy'
    run([str(build/'checked_f411_hal_test.exe'),str(a.library),str(descriptor),str(a.output/'normal.elf'),'0','0','unsupported'],'f411-hal-unsupported',60)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    run([str(build/'checked_stm32_hal_test.exe'),str(a.library),str(reference),str(a.output/'f401-normal.elf'),'0','0','normal'],'reference-f401-hal',90)
    for target in ('checked_st_clock_control_ip_test','checked_st_rcc_clock_ip_test','checked_st_rcc_limits_ip_test'):run([str(build/(target+'.exe'))],target,60)
    for name,digest in accepted['protected'].items():assert sha(name)==digest,name
    for name,digest in bindings.items():assert sha(ROOT/name)==digest,name
    for name,digest in vendor.items():assert sha(ROOT/name)==digest,name
    save(a.output/'report.json',dict(passed=True,providerSha256=sha(a.library),nativeRebuilt=False,coreFreshBuild=True,profileSha256=sha(descriptor),referenceProfileSha256=sha(reference),cases=cases,commands=commands))
    print(json.dumps(dict(passed=True,output=str(a.output),cases=len(cases))))
if __name__=='__main__':main()
