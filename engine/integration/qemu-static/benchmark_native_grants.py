"""Measure native entry amortization with an observable two-instruction loop.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,statistics,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment
def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('library','descriptor','output'):p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    source=ROOT/'engine/tests/native_grant_bench.c';env=vc_environment();env['LASECSIMUL_LQEMU_CLOCK']='rational';cc=shutil.which('cl',path=env['PATH']);exe=out/'grant.exe'
    inputs={str(f.resolve()):sha(f) for f in [source,Path(__file__),a.library,a.descriptor,*list((ROOT/'engine/cpu/include/lqemu').glob('*.h'))]};inputs[cc]=sha(cc);commands=[]
    def run(name,cmd,expected=0):
        cmd=list(map(str,cmd))
        with (out/(name+'.log')).open('wb') as f:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=90)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected));save(out/'commands.json',commands);assert r.returncode==expected,name
        return (out/(name+'.log')).read_text()
    run('build',[cc,'/nologo','/std:c11','/W4','/WX','/O2','/I'+str(ROOT/'engine/cpu/include'),source,'/Fe'+str(exe),'/Fo'+str(out)+'/'])
    run('invalid-grant',[exe,a.library,a.descriptor,'0','262144'],1)
    mmio=[]
    for grant in [1,2,4,16,64,256]:
        text=run('mmio-'+str(grant),[exe,a.library,a.descriptor,str(grant),'262144','mmio'])
        v=json.loads(next(s.split('=',1)[1] for s in text.splitlines() if s.startswith('mmioGrant=')));assert v['passed'] and v['yieldAfterCommit'] and v['readConsumedBeforeReturn'];mmio.append(v)
    rows=[]
    for n in range(7):
        for grant in ([1,4,16,64,256] if n%2==0 else [256,64,16,4,1]):
            text=run(str(n)+'-'+str(grant),[exe,a.library,a.descriptor,str(grant),'262144'])
            v=json.loads(next(s.split('=',1)[1] for s in text.splitlines() if s.startswith('nativeGrant=')))
            assert v['passed'] and v['instructions']==262144 and v['r0']==131072 and v['pc']==256 and v['calls']==262144//grant and v['affinityRestored']
            rows.append(dict(round=n,**v));save(out/'runs.json',rows)
    for f,h in inputs.items():assert sha(f)==h,f
    summary={str(g):dict(nsPerInstruction=statistics.median(r['nsPerInstruction'] for r in rows if r['grant']==g),nsPerCall=statistics.median(r['nsPerCall'] for r in rows if r['grant']==g)) for g in [1,4,16,64,256]}
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts={str(exe):sha(exe)},commands=commands,rows=rows,mmioCases=mmio,summary=summary,coreGrantChanged=False,interruptsTested=False,clockHz=16000000,cyclesAreSilicon=False))
    print(json.dumps(dict(output=str(out),summary=summary)))
if __name__=='__main__':main()
