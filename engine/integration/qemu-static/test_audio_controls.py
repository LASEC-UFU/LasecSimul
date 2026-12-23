"""Compile audio acquisition and semantic negative controls against real Scheduler.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,os,re,shutil,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment
def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    source=ROOT/'core/src/components/outputs/AudioOut.hpp';test=ROOT/'core/test/core/components/AudioOutTest.cpp';scheduler=ROOT/'core/src/simulation/Scheduler.cpp'
    includes=[ROOT/'core/include',ROOT/'core/src'];pending=[source,test,scheduler];inputs={str(Path(__file__).resolve()):sha(__file__)}
    while pending:
        f=pending.pop().resolve()
        if str(f) in inputs:continue
        inputs[str(f)]=sha(f)
        for name in re.findall(r'^\s*#include\s+"([^"]+)"',f.read_text(encoding='utf-8'),re.M):
            found=next((x.resolve() for x in [f.parent/name,*[d/name for d in includes]] if x.is_file()),None);assert found,(f,name);pending.append(found)
    save(out/'inputs.json',inputs);text=source.read_text(encoding='utf-8');commands=[];tools={};artifacts={}
    variants={
        'floor-grid':('+(numerator%m_rate!=0)',''),
        'seal-tail':('++m_recorded;++m_index;','++m_recorded;++m_index;m_sealed=m_recorded;'),
        'speculative-value':('m_candidate=value;m_hasReading=true;','m_candidate=value;m_voltage=value;m_hasReading=true;'),
        'overwrite-unacked':('if(m_guard)m_guard->beforeRecord(m_generation,m_recorded,now);','/* deliberate missing retention check */'),
    }
    def run(name,cmd,env,expected=0):
        with (out/(name+'.log')).open('wb') as f:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected));save(out/'commands.json',commands);assert r.returncode==expected,name
        if expected:assert 'line ' in (out/(name+'.log')).read_text(errors='replace')
    for compiler in ('gcc','msvc'):
        env=vc_environment() if compiler=='msvc' else dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];cc=shutil.which('cl' if compiler=='msvc' else 'g++',path=env['PATH']);assert cc;tools[cc]=sha(cc)
        d=out/compiler;d.mkdir();obj=d/'scheduler.obj'
        if compiler=='gcc':run(compiler+'-scheduler',[cc,'-std=c++20','-O2',*['-I'+str(i) for i in includes],'-c',str(scheduler),'-o',str(obj)],env)
        else:run(compiler+'-scheduler',[cc,'/nologo','/std:c++20','/O2','/MD','/EHsc',*['/I'+str(i) for i in includes],'/c',str(scheduler),'/Fo'+str(obj)],env)
        artifacts[str(obj)]=sha(obj)
        for kind in ['positive',*variants]:
            private=d/kind/'components/outputs/AudioOut.hpp';private.parent.mkdir(parents=True)
            value=text
            if kind!='positive':
                anchor,replacement=variants[kind];assert value.count(anchor)==1,kind;value=value.replace(anchor,replacement)
            private.write_text(value,encoding='utf-8',newline='\n');exe=d/(kind+'.exe');inc=[d/kind,*includes]
            cmd=[cc,'-std=c++20','-O2',*['-I'+str(i) for i in inc],str(test),str(obj),'-o',str(exe)] if compiler=='gcc' else [cc,'/nologo','/std:c++20','/O2','/MD','/EHsc',*['/I'+str(i) for i in inc],str(test),str(obj),'/Fo'+str(d)+'/', '/Fe'+str(exe)]
            run(compiler+'-'+kind+'-build',cmd,env);run(compiler+'-'+kind,[str(exe)],env,0 if kind=='positive' else 1);artifacts[str(exe)]=sha(exe)
    for f,h in {**inputs,**tools,**artifacts}.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,tools=tools,artifacts=artifacts,commands=commands,negativeControls=8))
    print('Audio controls passed: '+str(out))
if __name__=='__main__':main()
