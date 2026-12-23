"""Link real HAL resident-service controls to a verified fresh Core object graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,re,shutil,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('accepted','output','library','old-library','hal'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--smoke',action='store_true');a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    report=json.loads((a.accepted/'report.json').read_text(encoding='utf-8'));assert report['passed']
    epoch=json.loads((a.accepted/'epoch.json').read_text(encoding='utf-8'))
    def verify():
        for name,digest in epoch['sources'].items():assert sha(ROOT/name)==digest,name
        for group in ('external','protected'):
            for name,digest in epoch[group].items():assert sha(name)==digest,name
    verify();build=a.accepted/'build';objects=sorted((build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'))
    ninja=(build/'build.ninja').read_text(encoding='utf-8');section=ninja.split('build checked_mcu_group_test.exe:')[1].split('\nbuild ')[0]
    expected=re.findall(r'CMakeFiles\\lasecsimul_test_common.dir\\[^ ]+\.obj',section.splitlines()[0])
    assert expected and {str(path.relative_to(build)) for path in objects}==set(expected)
    hal=json.loads((a.hal/'report.json').read_text(encoding='utf-8'));assert hal['passed']
    rows=[row for row in hal['commands'] if row['name'].startswith('f411-hal-') and len(row['command'])==7 and row['command'][-1]=='normal'];assert len(rows)==12
    first=rows[0];descriptor=Path(first['command'][2]);firmware=Path(first['command'][3]);source=ROOT/'engine/tests/core_service_f411_hal.cpp'
    paths=[*objects,build/'build.ninja',build/'lqemu_checked_host.lib',source,Path(__file__).resolve(),a.library,a.old_library,descriptor,firmware,a.hal/'report.json',ROOT/'core/test/core/mcu/CheckedStm32HalTrace.hpp']
    paths.extend(a.hal/(row['name']+'.log') for row in rows)
    inputs={str(path.resolve()):sha(path) for path in paths};save(a.output/'inputs.json',inputs)
    shutil.copyfile(source,a.output/(source.name+'.txt'));shutil.copyfile(__file__,a.output/'runner.py')
    env=vc_environment();env['LASECSIMUL_LQEMU_CLOCK']='rational';exe=a.output/'service-hal.exe'
    includes=[ROOT/path for path in ('core/src','core/include','core/test/core/mcu','core/build/_deps/eigen-src','core/build/_deps/nlohmann_json-src/include',
                                    'engine/chips/include','engine/cpu/include','engine/core/include','engine/ip/include','engine/periph/include','engine/signal/include')]
    command=[shutil.which('cl',path=env['PATH']),'/nologo','/std:c++20','/EHsc','/O2','/MD','/DNOMINMAX',
             *['/I'+str(path) for path in includes],str(source),'/Fo'+str(a.output)+'/', '/Fe'+str(exe),*map(str,objects),str(build/'lqemu_checked_host.lib'),
             *[lib for lib in section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split() if lib!='lqemu_checked_host.lib']]
    save(a.output/'build-command.json',command)
    with (a.output/'build.log').open('wb') as log:r=subprocess.run(command,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT)
    assert not r.returncode,'build';cases=[]
    def traces(path):
        text=path.read_text(encoding='utf-8',errors='replace');assert 'quarantined' not in text and 'shutdown failed' not in text
        return [line for line in text.splitlines() if line.startswith(('halRam=','halEdges=','halWrites=','halControl=','halClock='))]
    selected=rows if not a.smoke else [next(row for row in rows if row['command'][4:6]==['0','0'])]
    for row in selected:
        factor,origin=row['command'][4:6];env['LASECSIMUL_LQEMU_IDLE_HORIZON']='1'
        cmd=[str(exe),str(a.library),str(descriptor),str(firmware),factor,origin,'3','normal'];name=f'service-{factor}-{origin}'
        log=a.output/(name+'.log')
        with log.open('wb') as out:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=out,stderr=subprocess.STDOUT,timeout=300)
        cases.append(dict(name=name,command=cmd,returncode=r.returncode,idlePlanning=True));save(a.output/'runs.json',cases);assert not r.returncode,name
        baseline=traces(a.hal/(row['name']+'.log'));assert len(baseline)==5 and traces(log)==baseline*3,name
        cases[-1]['baselineTraceEqual']=True;save(a.output/'runs.json',cases)
    for mode,library,idle,rounds in (('missing',a.old_library,'1','1'),('normal',a.library,'0','3')):
        env['LASECSIMUL_LQEMU_IDLE_HORIZON']=idle;cmd=[str(exe),str(library),str(descriptor),str(firmware),'0','0',rounds,mode];name=f'control-{mode}-{idle}';log=a.output/(name+'.log')
        with log.open('wb') as out:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=out,stderr=subprocess.STDOUT,timeout=300)
        cases.append(dict(name=name,command=cmd,returncode=r.returncode,idlePlanning=idle=='1'));save(a.output/'runs.json',cases);assert not r.returncode,name
        if mode=='normal':
            baseline=traces(a.hal/'f411-hal-0-0.log');assert traces(log)==baseline*3,name;cases[-1]['baselineTraceEqual']=True
        else:assert 'repeatPreflight=2 nativeUnstarted=1' in log.read_text(encoding='utf-8',errors='replace')
    verify()
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(a.output/'report.json',dict(passed=True,smoke=a.smoke,cases=cases,coreObjectsReused=True,binarySha256=sha(exe),traceEqual=True))
    print(json.dumps(dict(passed=True,output=str(a.output),cases=len(cases))))
if __name__=='__main__':main()
