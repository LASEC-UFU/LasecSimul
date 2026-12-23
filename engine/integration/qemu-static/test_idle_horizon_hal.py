"""Repeat F411/F401 traces against the idle-capable provider and Core graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Regression verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    group=p.add_mutually_exclusive_group(required=True)
    group.add_argument('--accepted',type=Path)
    group.add_argument('--core-manifest',type=Path)
    for name in ('hal','io-dma','output','library'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--jobs',type=int,default=8)
    p.add_argument('--skip-empty-pump',choices=('0','1'))
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    manifest=a.core_manifest if a.core_manifest else a.accepted/'epoch.json'
    epoch=json.loads(manifest.read_text(encoding='utf-8'))
    if a.core_manifest:assert epoch['passed']
    def verify():
        if not a.core_manifest:
            for name,digest in epoch['sources'].items():assert sha(ROOT/name)==digest,name
        for group in (('inputs','external','protected','tools','artifacts') if a.core_manifest else ('external','protected')):
            for name,digest in epoch[group].items():assert sha(name)==digest,name
    verify();build=Path(epoch['build']) if a.core_manifest else a.accepted/'build';selected=[]
    inputs={str(a.library.resolve()):sha(a.library),str(Path(__file__).resolve()):sha(__file__),str(manifest.resolve()):sha(manifest)}
    for folder in (a.hal,a.io_dma):
        report=json.loads((folder/'report.json').read_text(encoding='utf-8'));assert report['passed']
        inputs[str((folder/'report.json').resolve())]=sha(folder/'report.json')
        for row in report['commands']:
            if row['name'].startswith(('f411-','reference-f401')):
                selected.append((folder,row))
                for name in row['command'][1:4]:inputs[str(Path(name).resolve())]=sha(name)
                inputs[str((folder/(row['name']+'.log')).resolve())]=sha(folder/(row['name']+'.log'))
    save(a.output/'inputs.json',inputs)
    (a.output/'runner.py').write_bytes(Path(__file__).read_bytes())
    objects={str(path):sha(path) for path in (build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')}
    save(a.output/'core-objects.json',objects)
    targets=sorted({Path(row['command'][0]).stem for _,row in selected})
    env=vc_environment();env['PATH']='C:/Program Files/CMake/bin;'+env['PATH']
    if a.skip_empty_pump is not None:env['LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP']=a.skip_empty_pump
    assert a.jobs>0
    command=['cmake','--build',str(build),'--target',*targets,'--parallel',str(a.jobs)];save(a.output/'build-command.json',command)
    with (a.output/'build.log').open('wb') as log:result=subprocess.run(command,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=600)
    assert not result.returncode,'build';cases=[]
    for folder,row in selected:
        name=row['name'];cmd=row['command'][:];cmd[0]=str(build/Path(cmd[0]).name);cmd[1]=str(a.library);env['LASECSIMUL_LQEMU_CLOCK']=row['clock']
        with (a.output/(name+'.log')).open('wb') as log:result=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=60)
        record=dict(name=name,command=cmd,clock=row['clock'],returncode=result.returncode);cases.append(record);save(a.output/'runs.json',cases)
        assert not result.returncode,name
        def extract(path):
            text=path.read_text(encoding='utf-8',errors='replace')
            assert 'quarantined' not in text and 'shutdown failed' not in text
            return [line for line in text.splitlines() if line.startswith(('ioRam=','ioEdges=','ioWrites=','ioReads=','ioIrqs=','ioClock=','ioInvalidations=',
                    'halRam=','halEdges=','halWrites=','halControl=','halClock=','Checked '))]
        old=extract(folder/(name+'.log'));new=extract(a.output/(name+'.log'));assert old and old==new,name
        record['baselineTraceEqual']=True;save(a.output/'runs.json',cases)
    verify()
    for name,digest in {**inputs,**objects}.items():assert sha(name)==digest,name
    save(a.output/'report.json',dict(passed=True,cases=cases,coreObjectsReused=True,baselineTracesEqual=True,
         executables={name:sha(build/(name+'.exe')) for name in targets},skipEmptyPump=env.get('LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP','0')))
    print(json.dumps(dict(passed=True,output=str(a.output),cases=len(cases))))
if __name__=='__main__':main()
