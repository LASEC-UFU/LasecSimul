"""Recheck existing instrument histories against the accepted audio Core graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,re,subprocess,time
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--core-report',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    core=json.loads(a.core_report.read_text(encoding='utf-8'));assert core['passed'] and core['audioEpochs']==56
    inputs={**core['inputs'],str(a.core_report.resolve()):sha(a.core_report),str(Path(__file__).resolve()):sha(__file__)}
    digests={};epochs=0
    assert len(core['audioCases'])==28
    for name in core['audioCases']:
        log=a.core_report.parent/(name+'.log');inputs[str(log.resolve())]=sha(log)
        rows=re.findall(r'audioCapture epoch=(\d+) rate=(\d+) rows=(\d+) hash=([0-9a-f]{64}) holds=(\d+) sealed=1 generations=fresh',log.read_text())
        assert len(rows)==2 and [int(r[0]) for r in rows]==[0,1],name
        for _,rate,count,digest,holds in rows:
            assert int(count)==int(rate)//4+1 and int(holds)>0,name
            assert digests.setdefault(rate,digest)==digest,(name,'trace differs by factor, origin or epoch')
            epochs+=1
    for f,h in inputs.items():assert sha(f)==h,f
    save(out/'inputs.json',inputs);build=Path(core['build'])
    objects={str(f):sha(f) for f in (build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')};assert objects
    env=vc_environment();env['PATH']='C:/Program Files/CMake/bin;C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    targets=['instrument_history_filter_test','logic_analyzer_vector_test','simulide_sources_meters_test','signal_recorder_test'];commands=[]
    def run(name,cmd):
        started=time.monotonic()
        with (out/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=600)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,seconds=time.monotonic()-started));save(out/'commands.json',commands)
        assert r.returncode==0,name
    run('build',['cmake','--build',str(build),'--target',*targets,'--parallel','2'])
    for target in targets:run(target,[str(build/(target+'.exe'))])
    for f,h in {**inputs,**objects}.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,identicalAudioEpochs=epochs,audioDigestsByRate=digests,reusedCommonObjects=objects,unchangedCommonObjects=len(objects),commands=commands,artifacts={str(build/(t+'.exe')):sha(build/(t+'.exe')) for t in targets}))
    print('Audio instrument regressions passed: '+str(out))
if __name__=='__main__':main()
