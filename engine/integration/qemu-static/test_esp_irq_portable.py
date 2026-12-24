"""Build the portable ESP interrupt model with GCC/MSVC in a new output.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess,time
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment
def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);p.add_argument('--idf',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);commands=[];artifacts={}
    source=ROOT/'engine/ip/src/esp_irq.c';test=ROOT/'engine/tests/esp_irq_test.c';header=ROOT/'engine/ip/include/lqemu/esp_irq.h'
    inputs={str(path):sha(path) for path in (source,test,header,Path(__file__).resolve())}
    names=['esp32/register/soc/dport_reg.h','esp32s3/register/soc/system_reg.h','esp32s3/register/soc/interrupt_core0_reg.h','esp32s3/register/soc/interrupt_core1_reg.h','esp32s3/register/soc/reg_base.h','esp32s3/include/soc/interrupts.h']
    specification={str(a.idf.resolve()/'components/soc'/name):sha(a.idf/'components/soc'/name) for name in names}
    commit=subprocess.check_output(['git','-C',str(a.idf),'rev-parse','HEAD'],text=True).strip()
    for compiler in ('gcc','msvc'):
        env=dict(os.environ) if compiler=='gcc' else vc_environment();env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        folder=out/compiler;folder.mkdir();exe=folder/'esp_irq_test.exe';cc=Path(shutil.which('gcc' if compiler=='gcc' else 'cl',path=env['PATH']));inputs[str(cc)]=sha(cc)
        command=[cc,'-std=c11','-Wall','-Wextra','-Werror','-I'+str(header.parents[1]),source,test,'-o',exe] if compiler=='gcc' else [cc,'/nologo','/std:c11','/W4','/WX','/I'+str(header.parents[1]),'/Fe:'+str(exe),'/Fo:'+str(folder)+os.sep,source,test]
        for name,args in [('build',command),('run',[exe])]:
            started=time.monotonic();r=subprocess.run([str(x) for x in args],cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60)
            log=out/(compiler+'-'+name+'.log');log.write_bytes(r.stdout);commands.append(dict(name=compiler+'-'+name,command=[str(x) for x in args],returncode=r.returncode,seconds=time.monotonic()-started,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
            assert not r.returncode,(compiler,name,r.stdout.decode(errors='replace'))
            if name=='run':assert 'ESP IRQ cases=10752 OR=preserved remap=live reset=16 readback=latched invalid=unchanged' in r.stdout.decode()
        artifacts[str(exe)]=sha(exe)
    for group in (inputs,specification):
        for path,digest in group.items():assert sha(path)==digest,path
    save(out/'report.json',dict(passed=True,scope='portable IRQ matrix/register semantics; native CPU/Core acceptance separate',casesPerCompiler=10752,inputs=inputs,specification=specification,idfCommit=commit,commands=commands,artifacts=artifacts))
    print(json.dumps(dict(passed=True,casesPerCompiler=10752,output=str(out))))
if __name__=='__main__':main()
