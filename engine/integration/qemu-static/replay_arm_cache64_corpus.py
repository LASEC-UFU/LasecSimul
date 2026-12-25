# SPDX-License-Identifier: GPL-3.0-or-later
"""Replay the hash-bound 147-process ARM corpus against a cache64 provider."""
import argparse
from collections import Counter
import json
import os
from pathlib import Path
import subprocess
import time
from native_packet_sdk import sha,save
from test_context_retirement import verify
from test_arm_cache_candidate import normalized


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','corpus','historical-driver','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.native.read_text());corpus=json.loads(a.corpus.read_text())
    assert native['passed'] and corpus['passed'];verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (a.native,a.corpus,Path(__file__))}
    for name in ('native_packet_sdk.py','test_context_retirement.py','test_arm_cache_candidate.py','test_native_sdk_equivalence.py'):
        file=Path(__file__).with_name(name).resolve();inputs[str(file)]=sha(file)
    protected={};bindings=[];index={}
    for group in ('inputs','protected','artifacts'):
        for name,digest in corpus.get(group,{}).items():
            file=Path(name).resolve();index[file]=digest
            if sha(file)!=digest:
                assert group=='inputs' and file==Path(__file__).with_name('native_packet_sdk.py').resolve(),name
                snapshot=a.historical_driver.resolve();assert snapshot!=file and sha(snapshot)==digest
                protected[str(snapshot)]=digest;bindings.append(dict(recordedPath=str(file),snapshot=str(snapshot),sha256=digest,executed=False))
            else:protected[str(file)]=digest
    env=dict(os.environ);env['PATH']=str(Path(native['sdkRoot'])/'bin')+';'+env['PATH']
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
    commands=[];runs=[];old_commands={row['name']:row for row in corpus['commands']}
    for row in corpus['runs']:
        original=old_commands[row['name']];log=a.corpus.parent/original['log'];assert sha(log)==original['logSha256']
        protected[str(log.resolve())]=sha(log);expected=log.read_bytes();command=list(original['command'])
        assert command.count(corpus['provider'])==1
        for i,value in enumerate(command):
            if value==corpus['provider']:command[i]=native['provider']
            elif Path(value).is_file():
                file=Path(value).resolve();assert file in index and sha(file)==index[file],value
        current=dict(env);current.update(row['environment']);name=row['name'];actual_log=out/(name+'.log');wall=time.perf_counter()
        with actual_log.open('wb') as stream:result=subprocess.run(command,env=current,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=command,returncode=result.returncode,environment=row['environment'],wallSeconds=time.perf_counter()-wall,log=actual_log.name,logSha256=sha(actual_log)))
        save(out/'commands.json',commands);assert result.returncode==0,(name,actual_log.read_bytes()[-2000:])
        idle=Path(command[0]).name=='idle-client.exe';actual=actual_log.read_bytes()
        assert normalized(actual,64*2**20,idle)==normalized(expected,2**30,idle),name
        runs.append(dict(name=name,kind=row['kind'],passed=True,cacheBytesChecked=64*2**20,idleRetryCounterNormalized=idle,allOtherBytesEqual=True))
        save(out/'runs.json',runs)
        if len(runs)%25==0:print(json.dumps(dict(corpusCompleted=len(runs))),flush=True)
    assert Counter(row['kind'] for row in runs)==dict(client=20,scheduler=12,arduino=48,hal=67)
    verify(native)
    for file,digest in {**inputs,**protected}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,commands=commands,runs=runs,provider=native['provider'],
        providerSha256=native['providerSha256'],historicalSourceBindings=bindings,coreClientsRecompiled=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,corpus=len(runs))))


if __name__=='__main__':main()
