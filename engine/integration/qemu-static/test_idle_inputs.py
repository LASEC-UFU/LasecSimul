"""Verify accepted electrical inputs across rejected transient steps and WFI.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,shutil,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Input verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    group=p.add_mutually_exclusive_group(required=True)
    group.add_argument('--accepted',type=Path)
    group.add_argument('--core-manifest',type=Path)
    for name in ('library','descriptor','firmware','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--skip-empty-pump',choices=('0','1'))
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    manifest=a.core_manifest if a.core_manifest else a.accepted/'epoch.json'
    if not a.core_manifest:assert json.loads((a.accepted/'report.json').read_text(encoding='utf-8'))['passed']
    epoch=json.loads(manifest.read_text(encoding='utf-8'))
    if a.core_manifest:assert epoch['passed']
    def verify():
        if not a.core_manifest:
            for name,digest in epoch['sources'].items():assert sha(ROOT/name)==digest,name
        for group in (('inputs','external','protected','tools','artifacts') if a.core_manifest else ('external','protected')):
            for name,digest in epoch[group].items():assert sha(name)==digest,name
    verify();build=Path(epoch['build']) if a.core_manifest else a.accepted/'build';objects=sorted((build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'));assert len(objects)==80
    ninja=(build/'build.ninja').read_text(encoding='utf-8');section=ninja.split('build checked_mcu_group_test.exe:')[1].split('\nbuild ')[0]
    source=ROOT/'engine/tests/core_idle_inputs.cpp';runtime=ROOT/'core/src/mcu/lqemu/McuComponentChecked.cpp'
    paths=[*objects,build/'lqemu_checked_host.lib',source,runtime,a.library,a.descriptor,a.firmware,manifest,Path(__file__).resolve()]
    inputs={str(path.resolve()):sha(path) for path in paths};save(a.output/'inputs.json',inputs)
    shutil.copyfile(source,a.output/'core_idle_inputs.cpp.txt');shutil.copyfile(__file__,a.output/'runner.py')
    env=vc_environment();env['LASECSIMUL_LQEMU_CLOCK']='rational';env['LASECSIMUL_LQEMU_IDLE_HORIZON']='1';commands=[]
    if a.skip_empty_pump is not None:env['LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP']=a.skip_empty_pump
    def execute(cmd,name,expected=0):
        row=dict(name=name,command=cmd,skipEmptyPump=env.get('LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP','0'));commands.append(row);save(a.output/'commands.json',commands)
        with (a.output/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=120)
        row['returncode']=r.returncode;save(a.output/'commands.json',commands);assert r.returncode==expected,(name,r.returncode)
        return (a.output/(name+'.log')).read_text(encoding='utf-8',errors='replace')
    includes=[ROOT/name for name in ('core/src','core/src/mcu/lqemu','core/include','core/build/_deps/eigen-src','core/build/_deps/nlohmann_json-src/include',
              'engine/cpu/include','engine/core/include','engine/chips/include','engine/ip/include','engine/periph/include','engine/signal/include')]
    common=[shutil.which('cl',path=env['PATH']),'/nologo','/std:c++20','/EHsc','/O2','/MD','/DNOMINMAX',*['/I'+str(path) for path in includes]]
    libs=[str(build/'lqemu_checked_host.lib'),*[lib for lib in section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split() if lib!='lqemu_checked_host.lib']]
    exe=a.output/'inputs.exe';execute([*common,str(source),'/Fo'+str(a.output)+'/', '/Fe'+str(exe),*map(str,objects),*libs],'build-positive')
    cases=[]
    for origin in ('0','123456789'):
        for factor in ('1','1.5','2','2.5','3','0'):
            name=f'accepted-{origin}-{factor}';cmd=[str(exe),str(a.library),str(a.descriptor),str(a.firmware),factor,origin]
            text=execute(cmd,name);assert 'earlyIRQ=0 leases=retired' in text and 'quarantined' not in text,name;cases.append(name)
    text=runtime.read_text(encoding='utf-8');anchor='if(changed){m_idleInputChanged=true;m_owner.m_hasAcceptedCheckedInputs.store(true,std::memory_order_release);}'
    assert text.count(anchor)==1
    negative=a.output/'early-input.cpp';negative.write_text(text.replace(anchor,'if(changed)m_driver->wakeForInput(); // deliberate wake from an unaccepted trial'),encoding='utf-8',newline='\n')
    shutil.copyfile(negative,a.output/'early-input.cpp.txt');obj=a.output/'early-input.obj'
    execute([*common,'/c',str(negative),'/Fo'+str(obj)],'build-negative-object')
    bad=a.output/'negative.exe';execute([*common,str(source),'/Fo'+str(a.output)+'/','/Fe'+str(bad),str(obj),*map(str,objects),*libs],'build-negative')
    refused=execute([str(bad),str(a.library),str(a.descriptor),str(a.firmware),'0','0'],'rejected-trial-control',1)
    assert 'IRQ preceded accepted voltage' in refused,'negative failed for an unrelated reason'
    verify()
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(a.output/'report.json',dict(passed=True,cases=cases,negativeControls=1,coreObjectsReused=True,
         binaries={path.name:sha(path) for path in (exe,bad)},privateMutation='wake before accepted transient step',
         skipEmptyPump=env.get('LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP','0')))
    print(json.dumps(dict(passed=True,output=str(a.output),cases=len(cases),negativeControls=1)))
if __name__=='__main__':main()
