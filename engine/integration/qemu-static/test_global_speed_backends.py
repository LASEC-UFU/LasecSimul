"""Verify PLC and real GHDL speed matrices on the accepted Core graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('accepted','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    accepted=json.loads((a.accepted/'report.json').read_text(encoding='utf-8'));assert accepted['passed']
    epoch=json.loads((a.accepted/'epoch.json').read_text(encoding='utf-8'))
    def verify():
        for name,h in epoch['sources'].items():assert sha(ROOT/name)==h,name
        for group in ('external','protected'):
            for name,h in epoch[group].items():assert sha(name)==h,name
    verify();build=a.accepted/'build';env=vc_environment()
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    for key in list(env):
        if key.startswith('LASECSIMUL_TEST_'):env.pop(key)
    ghdl=Path(shutil.which('ghdl',path=env['PATH']));vpi=ROOT/'fpga/ghdl-vpi/build/win-x64/lasecsimul_vpi.dll'
    paths=[ghdl,vpi,Path(__file__).resolve(),a.accepted/'epoch.json']
    inputs={str(path.resolve()):sha(path) for path in paths}
    objects={str(path):sha(path) for path in (build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')}
    save(a.output/'inputs.json',inputs);save(a.output/'core-objects.json',objects)
    shutil.copyfile(__file__,a.output/'runner.py');commands=[]
    def run(name,cmd,timeout):
        save(a.output/'commands.json',commands+[dict(name=name,command=cmd)])
        with (a.output/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=timeout)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,logSha256=sha(a.output/(name+'.log'))));save(a.output/'commands.json',commands)
        assert not r.returncode,name
        text=(a.output/(name+'.log')).read_text(encoding='utf-8',errors='replace')
        assert 'PULADO' not in text and 'FALHOU' not in text,name
        return text
    targets=['plc_session_integration_test','fpga_component_real_ghdl_test']
    run('build',['cmake','--build',str(build),'--target',*targets,'--parallel','8'],1200)
    counts={}
    for target in targets:
        text=run(target,[str(build/(target+'.exe'))],300)
        markers=('PLC_SAMPLE','PLC_PACING') if target.startswith('plc') else ('FPGA_SAMPLE','FPGA_PACING','FPGA_PLC_PACING')
        counts[target]={marker:sum(line.startswith(marker+' ') for line in text.splitlines()) for marker in markers}
        assert all(counts[target].values()),(target,counts[target])
    verify()
    for name,h in {**inputs,**objects}.items():assert sha(name)==h,name
    save(a.output/'report.json',dict(passed=True,commands=commands,counts=counts,coreObjectsReused=True,coreEpoch=str(a.accepted),
        inputs=inputs,executables={target:sha(build/(target+'.exe')) for target in targets},audioAcceptance=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,output=str(a.output),counts=counts)))
if __name__=='__main__':main()
