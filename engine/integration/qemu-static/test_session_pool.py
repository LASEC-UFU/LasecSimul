"""Native reusable-session proof over the bounded two-core service.
Uses the prior private terminal protocol; does not promote a public backend.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess,sys
from pathlib import Path
import test_context_retirement as driver
OWN=Path(__file__).resolve().parent
ROOT=OWN.parents[2]
def main():
    if not __debug__:raise SystemExit('Session verification requires Python without -O')
    parser=argparse.ArgumentParser(add_help=False);parser.add_argument('--rounds',type=int,default=64);parser.add_argument('--output',type=Path,required=True)
    a,rest=parser.parse_known_args();assert 1<=a.rounds<=1000;a.output=a.output.resolve()
    original=driver.overrides;names=[Path(__file__),OWN/'arm-session-pool-probe.inc',OWN/'test_context_retirement.py',ROOT/'engine/cpu/tcg/arm_instance.c',ROOT/'engine/cpu/tcg/arm_instance.h',ROOT/'engine/cpu/tcg/arm_session.h']
    def overrides(root):
        changed=original(root);suffix=changed['arm_instance.c'][changed['arm_instance.c'].index('\n#include "arm-context-retire-api.h"'):]
        changed['arm_instance.c']=(ROOT/'engine/cpu/tcg/arm_instance.c').read_text()+suffix
        changed['arm_instance.c']=driver.replace(changed['arm_instance.c'],'    bool accepted=lq_tcg_arm_instance_request_exit(session->instance);','    lq_session_probe_admitted();\n    bool accepted=lq_tcg_arm_instance_request_exit(session->instance);')
        changed['arm_instance.c']='void lq_session_probe_admitted(void);\n'+changed['arm_instance.c']
        for name in ('arm_instance.h','arm_session.h'):changed[name]=(ROOT/'engine/cpu/tcg'/name).read_text()
        text=changed['arm-context-probe.inc'];text='static int context_session_pool(void);\n'+text
        text=driver.replace(text,'s->active=true;s->control=control;','s->active=true;pool_control=control;s->control=0;')
        # Declare pool_control before the exported entry, define the rest later.
        text='static unsigned pool_control;\n'+text
        text=driver.replace(text,'    return context_retire_finish();','    int pooled=context_session_pool();if(pooled)return pooled;\n    return context_retire_finish();')
        start=text.index('    context_check(context_select(1),"select peer after AS retirement");')
        end=text.index('    context_close(1);',start);text=text[:start]+text[end:]
        pool=(OWN/'arm-session-pool-probe.inc').read_text().replace('static unsigned pool_control;\n','')
        changed['arm-context-probe.inc']=text+'\n'+pool
        snapshots=a.output/'session-sources';snapshots.mkdir()
        for path in names:shutil.copyfile(path,snapshots/(path.name+'.txt'))
        driver.save(a.output/'session-driver.json',dict(rounds=a.rounds,inputs={str(p):driver.sha(p) for p in names},productionCandidate=[str(p) for p in names if p.parent==ROOT/'engine/cpu/tcg'],scope=__doc__))
        return changed
    def cases(output,provider,descriptor,repeat):
        result=[]
        for mode,expected,marker in [(0,0,b'SESSION_POOL'),(1,0,b'SESSION_PIN'),(2,74,b'reason=callback epoch'),(3,0,b'SESSION_ADMISSION'),(4,0,b'SESSION_TRACE'),(5,0,b'SESSION_PREFLIGHT')]:
            command=[sys.executable,str(OWN/'test_context_service.py'),'--worker','--provider',str(provider),'--descriptor',str(descriptor.resolve()),'--control',str(mode)]
            env=dict(os.environ);env['LASECSIMUL_SESSION_ROUNDS']=str(a.rounds)
            try:r=subprocess.run(command,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60);raw=r.stdout;code=r.returncode
            except subprocess.TimeoutExpired as error:raw=error.stdout or b'';code=-999
            log=output/('session-mode-%d.log'%mode);log.write_bytes(raw);passed=code==expected and marker in raw
            if expected==0:passed=passed and ('SESSION_POOL rounds=%d sessions=%d physicalCpus=2 sameService=1'%(a.rounds,a.rounds+1)).encode() in raw and b'RETIRE_RESULT contexts=2 handlesCleared=1 graphs=0 cpus=0 threadSplits=1 backingFreed=4 ownerExited=1 ioJoined=1 rcuJoined=1 tcgReleased=1 restart=unproven' in raw
            result.append(dict(control=mode,command=command,environment={'LASECSIMUL_SESSION_ROUNDS':str(a.rounds)},returncode=code,expected=expected,passed=passed,log=log.name,logSha256=driver.sha(log)));driver.save(output/'cases.json',result)
        return result
    driver.overrides=overrides;driver.run_cases=cases
    sys.argv=[sys.argv[0],*rest,'--output',str(a.output)];driver.main()
    for path,digest in json.loads((a.output/'session-driver.json').read_text())['inputs'].items():assert driver.sha(path)==digest,path
    report=json.loads((a.output/'report.json').read_text());report['sessionDriverSha256']=driver.sha(a.output/'session-driver.json');report['rounds']=a.rounds
    report['scope']='Internal session boundary on a bounded persistent service; repeated sessions and old-handle fencing, followed by terminal shutdown. Not public API/Core integration, process restart, unload or complete R01/R10.';driver.save(a.output/'report.json',report)
if __name__=='__main__':main()
