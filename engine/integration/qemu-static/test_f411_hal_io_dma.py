"""Exercise real F411 HAL UART/TIM and DMA through electrical circuits.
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
    import build_checked_f411_hal_io as f411_io
    import build_checked_f411_hal_dma as f411_dma
    import build_checked_f401_hal_io as f401_io
    import build_checked_f401_hal_dma as f401_dma
    from build_checked_f411_hal import VENDOR
    firmware_inputs=set(f411_io.inputs()+f411_dma.inputs()+f401_io.inputs()+f401_dma.inputs())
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
    targets=['checked_f411_hal_io_test','checked_f411_hal_dma_test','checked_stm32_hal_io_test','checked_stm32_hal_dma_test']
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
    descriptors={}
    for family in ('f411ce','f401re'):
        for kind in ('io','dma'):
            path=a.output/('stm32'+family+'-hal-'+kind+'.lqchip')
            path.write_bytes(compile_descriptor(ROOT/('engine/chips/stm32'+family+'-hal-'+kind+'.xml'),3)[0]);descriptors[(family,kind)]=path
    arm=Path('C:/SourceCode/tools/msys64/ucrt64/bin/arm-none-eabi-gcc.exe')
    env['PATH']=str(arm.parent)+';'+env['PATH']
    for family,io,dma in [('f411ce',f411_io,f411_dma),('f401re',f401_io,f401_dma)]:
        run(io.command(arm,a.output/(family+'-io.elf'),'normal'),'firmware-'+family+'-io')
        for mode in ('normal','fifo','wrong'):
            run(dma.command(arm,a.output/(family+'-dma-'+mode+'.elf'),mode),'firmware-'+family+'-dma-'+mode)
    cases=[]
    for factor in ('1','1.5','2','2.5','3','0'):
        for origin in ('0','123456789'):
            for kind,mode in [('io','normal'),('dma','normal'),('dma','fifo')]:
                name='f411-'+kind+'-'+mode+'-'+factor+'-'+origin
                firmware=a.output/('f411ce-'+kind+('-'+mode if kind=='dma' else '')+'.elf')
                run([str(build/('checked_f411_hal_'+kind+'_test.exe')),str(a.library),str(descriptors[('f411ce',kind)]),str(firmware),factor,origin,mode],name,90);cases.append(name)
    for kind,mode in [('io','stop'),('io','disconnected'),('dma','stop'),('dma','disconnected'),('dma','wrong')]:
        name='f411-'+kind+'-'+mode;firmware=a.output/('f411ce-'+kind+('-'+('wrong' if mode=='wrong' else 'normal') if kind=='dma' else '')+'.elf')
        run([str(build/('checked_f411_hal_'+kind+'_test.exe')),str(a.library),str(descriptors[('f411ce',kind)]),str(firmware),'0','123456789',mode],name,90);cases.append(name)
    env['LASECSIMUL_LQEMU_CLOCK']='legacy'
    for kind in ('io','dma'):
        firmware=a.output/('f411ce-'+kind+('-normal' if kind=='dma' else '')+'.elf')
        run([str(build/('checked_f411_hal_'+kind+'_test.exe')),str(a.library),str(descriptors[('f411ce',kind)]),str(firmware),'0','0','unsupported'],'f411-'+kind+'-unsupported',60)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    for kind,mode in [('io','normal'),('io','stop'),('dma','normal'),('dma','fifo'),('dma','stop')]:
        firmware=a.output/('f401re-'+kind+('-'+('fifo' if mode=='fifo' else 'normal') if kind=='dma' else '')+'.elf')
        run([str(build/('checked_stm32_hal_'+kind+'_test.exe')),str(a.library),str(descriptors[('f401re',kind)]),str(firmware),'0','0',mode],'reference-f401-'+kind+'-'+mode,90)
    for name,digest in accepted['protected'].items():assert sha(name)==digest,name
    for name,digest in bindings.items():assert sha(ROOT/name)==digest,name
    for name,digest in vendor.items():assert sha(ROOT/name)==digest,name
    save(a.output/'report.json',dict(passed=True,providerSha256=sha(a.library),nativeRebuilt=False,coreFreshBuild=True,profiles={str(p.name):sha(p) for p in descriptors.values()},cases=cases,commands=commands))
    print(json.dumps(dict(passed=True,output=str(a.output),cases=len(cases))))
if __name__=='__main__':main()
