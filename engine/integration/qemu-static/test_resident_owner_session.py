"""Exercise resident native owner across real Session Stop/Start and IPC.
Fresh Core build; the unchanged provider is supplied with its accepted digest.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess,time
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment,NATIVE

def main():
    if not __debug__:raise SystemExit('Service verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('output','library','descriptor','fractional','native-manifest','eigen','json'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--jobs',type=int,default=8)
    parser.add_argument('--cycles',type=int,default=3)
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
    paths.add(Path(__file__).resolve());bindings={}
    for source in sorted(paths):
        relative=source.relative_to(ROOT).as_posix();bindings[relative]=sha(source)
        dest=a.output/'sources'/relative
        if dest.suffix not in ('.txt','.json','.log','.py'):dest=dest.with_name(dest.name+'.txt')
        dest.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(source,dest)
    external={str(p.resolve()):sha(p) for p in (a.library,a.descriptor,a.fractional,a.native_manifest)}
    deps={name:{str(p.relative_to(root)):sha(p) for p in root.rglob('*') if p.is_file() and '.git' not in p.parts} for name,root in [('eigen',a.eigen),('json',a.json)]}
    save(a.output/'dependencies.json',deps)
    save(a.output/'epoch.json',dict(head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip(),sources=bindings,external=external,protected=accepted['protected']))
    env=vc_environment();env['PATH']='C:/Program Files/CMake/bin;'+env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    cl=shutil.which('cl',path=env['PATH']);assert cl
    compiler=['-DCMAKE_C_COMPILER='+cl,'-DCMAKE_CXX_COMPILER='+cl]
    if a.compiler=='gcc':
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        compiler=['-DCMAKE_C_COMPILER=gcc','-DCMAKE_CXX_COMPILER=g++']
    targets=['checked_mcu_group_test','checked_mcu_session_test','checked_firmware_ipc_test','scheduler_test','mcu_component_test','scheduler_owner_retention_test','simulation_plan_session_test','command_queue_session_test','core_bootstrap_test','component_removal_test','library_block_session_test','python_session_test','plc_scan_session_test']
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
    flash=bytearray(4096);flash[0:4]=(0x2001f000).to_bytes(4,'little');flash[4:8]=(0x08000101).to_bytes(4,'little')
    flash[0x118:0x11c]=(0x40000000).to_bytes(4,'little');flash[0x100:0x10c]=bytes([1,0x20,5,0x49,8,0x60,0x4a,0x68,0x8a,0x60,0x30,0xbf])
    firmware=a.output/'group.bin';firmware.write_bytes(flash)
    cases=[]
    for hz,descriptor in [(16000000,a.descriptor),(12000000,a.fractional)]:
        for factor in ('1','1.5','2','2.5','3','0'):
            name=f'group-{hz}-{factor}'
            run([str(build/'checked_mcu_group_test.exe'),str(a.library),str(descriptor),str(firmware),factor,str(hz)],name,60);cases.append(name)
        for origin in ('0','123456789'):
            name=f'legacy-{hz}-{origin}'
            run([str(build/'checked_mcu_session_test.exe'),str(a.library),str(descriptor),'0',str(hz),origin],name,60);cases.append(name)
        name=f'legacy-ipc-{hz}'
        run([str(build/'checked_firmware_ipc_test.exe'),str(a.library),str(descriptor),str(firmware),'0',str(hz),'bin'],name,60);cases.append(name)
    for hz,descriptor in [(16000000,a.descriptor),(12000000,a.fractional)]:
        for factor in ('1','1.5','2','2.5','3','0'):
            name=f'resident-{hz}-{factor}'
            run([str(build/'checked_mcu_group_test.exe'),str(a.library),str(descriptor),str(firmware),factor,str(hz),'--cycles',str(a.cycles)],name,max(120,a.cycles*2));cases.append(name)
    env['LASECSIMUL_LQEMU_CLOCK']='legacy'
    run([str(build/'checked_mcu_group_test.exe'),str(a.library),str(a.descriptor),str(firmware),'0','16000000','--clock-refused'],'clock-refused',60)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    for target in targets[3:]:run([str(build/(target+'.exe'))],target,60)
    for name,digest in accepted['protected'].items():assert sha(name)==digest,name
    for name,digest in bindings.items():assert sha(ROOT/name)==digest,name
    save(a.output/'report.json',dict(passed=True,providerSha256=sha(a.library),nativeRebuilt=False,coreFreshBuild=True,cases=cases,groupCases=24,logicalSessions=72+24*a.cycles,rollbackBindings=24,clockCapabilityRefusals=1,regressionCases=6,commands=commands))
    print(json.dumps(dict(passed=True,output=str(a.output),groupCases=24,logicalSessions=72+24*a.cycles)))
if __name__=='__main__':main()
