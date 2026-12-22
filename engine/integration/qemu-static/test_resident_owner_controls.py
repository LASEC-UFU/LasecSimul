"""Build extra lifecycle controls against the exact accepted Core object graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,re,shutil,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Lifecycle verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--accepted',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    report=json.loads((a.accepted/'report.json').read_text(encoding='utf-8'));assert report['passed']
    epoch=json.loads((a.accepted/'epoch.json').read_text(encoding='utf-8'))
    def verify():
        for name,digest in epoch['sources'].items():assert sha(ROOT/name)==digest,name
        for group in ('external','protected'):
            for name,digest in epoch[group].items():assert sha(name)==digest,name
    verify();build=a.accepted/'build'
    objects=sorted((build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'))
    ninja=(build/'build.ninja').read_text(encoding='utf-8');section=ninja.split('build checked_mcu_group_test.exe:')[1].split('\nbuild ')[0]
    link_line=section.splitlines()[0]
    expected=re.findall(r'CMakeFiles\\lasecsimul_test_common.dir\\[^ ]+\.obj',link_line)
    assert expected and {str(path.relative_to(build)) for path in objects}==set(expected)
    inputs={str(path.resolve()):sha(path) for path in [*objects,build/'build.ninja',build/'lqemu_checked_host.lib',ROOT/'engine/tests/core_resident_owner.cpp',Path(__file__).resolve()]}
    save(a.output/'inputs.json',inputs)
    shutil.copyfile(ROOT/'engine/tests/core_resident_owner.cpp',a.output/'core_resident_owner.cpp.txt')
    shutil.copyfile(__file__,a.output/'runner.py')
    env=vc_environment();env['LASECSIMUL_LQEMU_CLOCK']='rational'
    exe=a.output/'controls.exe'
    includes=[ROOT/path for path in ('core/src','core/include','core/test/core/mcu','core/build/_deps/eigen-src','core/build/_deps/nlohmann_json-src/include')]
    command=[shutil.which('cl',path=env['PATH']),'/nologo','/std:c++20','/EHsc','/O2','/MD','/DNOMINMAX',
             *['/I'+str(path) for path in includes],str(ROOT/'engine/tests/core_resident_owner.cpp'),
             '/Fo'+str(a.output)+'/', '/Fe'+str(exe),*map(str,objects),str(build/'lqemu_checked_host.lib'),
             *[lib for lib in section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split() if lib!='lqemu_checked_host.lib']]
    save(a.output/'build-command.json',command)
    with (a.output/'build.log').open('wb') as log:result=subprocess.run(command,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT)
    assert result.returncode==0,('build',result.returncode)
    cases=[]
    for row in report['commands']:
        if not row['name'].startswith('resident-'):continue
        # Two profiles suffice for functional controls; pacing matrix belongs
        # to the full circuit campaign, not this reused-object supplement.
        if row['command'][4]!='0':continue
        cmd=[str(exe),*row['command'][1:4]];name=row['name']
        with (a.output/(name+'.log')).open('wb') as log:result=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=60)
        record=dict(name=name,command=cmd,returncode=result.returncode);cases.append(record);save(a.output/'runs.json',cases)
        assert result.returncode==0,name
        text=(a.output/(name+'.log')).read_text(encoding='utf-8',errors='replace')
        assert 'activeStop=4 startFailure=recovered destructor=activeBindingsRetired leases=retired' in text
        assert 'RCU callbacks drained and thread joined; pending=0' in text
        assert 'TCG executable cache released bytes=' in text
        assert 'quarantined' not in text and 'shutdown failed' not in text
    assert len(cases)==2;verify()
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(a.output/'report.json',dict(passed=True,cases=cases,binarySha256=sha(exe),
         coreObjectsReused=True,coreEpochSha256=sha(a.accepted/'epoch.json'),activeStops=8,destructorCloses=2))
    print(json.dumps(dict(passed=True,output=str(a.output))))
if __name__=='__main__':main()
