"""Replay the accepted public corpus against a completely rebuilt provider.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
from native_packet_sdk import environment,sha,save
from test_context_retirement import verify


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','verification','reference','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.native.read_text(encoding='utf-8'));verify(native)
    checked=json.loads(a.verification.read_text(encoding='utf-8'))
    reference=json.loads(a.reference.read_text(encoding='utf-8'))
    assert checked['passed'] and checked['nativeReportSha256']==sha(a.native)
    assert native['sourceUnits']==722 and not native['nativeObjectReuse']
    assert reference['passed'] and reference['functionalProcesses']==192 and reference['withoutTestHooks']
    for group in ('inputs','generated','artifacts','closures'):
        for file,digest in reference[group].items():assert sha(file)==digest,file
    inputs={str(f.resolve()):sha(f) for f in (a.native,a.verification,a.reference,Path(__file__))}
    old=a.reference.resolve().parent/'normal/checkpoint-api.dll'
    assert sha(old)==reference['artifacts'][str(old)]
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    commands=[];artifacts={};states=[];guards=[]
    for row in reference['commands']:
        cmd=list(row['command'])
        if len(cmd)<2 or Path(cmd[1])!=old:continue
        assert row['name'].startswith(('core-','prefix-','guard-','ignored-'))
        expected_log=a.reference.resolve().parent/row['log'];assert sha(expected_log)==row['logSha256']
        expected=expected_log.read_text(encoding='utf-8')
        exe=Path(cmd[0]);assert sha(exe)==reference['artifacts'][str(exe)]
        inputs[str(exe)]=sha(exe);inputs[str(expected_log)]=sha(expected_log)
        original_ram=Path(cmd[-1]);cmd[1]=native['provider'];ram=out/(row['name']+'.ram');cmd[-1]=str(ram)
        run_env=dict(env)
        if row['name'].startswith('ignored-'):
            hook=row['name'].removeprefix('ignored-').rsplit('-',1)[0];run_env[hook]='invalid-private-command'
        log=out/(row['name']+'.log')
        with log.open('wb') as stream:result=subprocess.run(cmd,cwd=out,env=run_env,stdout=stream,stderr=subprocess.STDOUT,timeout=60)
        commands.append(dict(name=row['name'],command=cmd,cwd=str(out),returncode=result.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);actual=log.read_text(encoding='utf-8')
        assert not result.returncode,(row['name'],actual[-2000:])
        assert 'RCU callbacks drained and thread joined; pending=0' in actual and 'quarantined' not in actual
        artifacts[str(log)]=sha(log)
        parsed=False
        for prefix in ('coreCheckpointState=','prefixState='):
            values=lambda body:[json.loads(line[len(prefix):]) for line in body.splitlines() if line.startswith(prefix)]
            left,right=values(expected),values(actual)
            assert left==right,(row['name'],prefix,left,right)
            if left:
                assert len(left)==1 and sha(original_ram)==reference['artifacts'][str(original_ram)] and ram.is_file()
                assert sha(ram)==sha(original_ram) and ram.stat().st_size==128*1024
                artifacts[str(ram)]=sha(ram);states.append(dict(name=row['name'],state=right[0],ramSha256=sha(ram)));parsed=True
        if not parsed:
            marker='Helper-memory barrier/rollback/RCU checks passed' if 'stack-' in row['name'] or 'vector-host' in row['name'] else 'Exception-transition prefix refused without host effects'
            assert marker in expected and marker in actual;guards.append(row['name'])
    assert len(commands)==160 and len(states)==146 and len(guards)==14
    tool=Path(native['sdkRoot'])/'bin/objdump.exe';metadata=[]
    for name,provider in (('reference',old),('rebuilt',Path(native['provider']))):
        result=subprocess.run([str(tool),'-p',str(provider)],env=env,capture_output=True,timeout=30);assert not result.returncode
        log=out/(name+'-metadata.log');log.write_bytes(result.stdout);artifacts[str(log)]=sha(log)
        text=result.stdout.decode();section=text.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        metadata.append(dict(exports=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M),imports=sorted(set(re.findall(r'DLL Name:\s*(\S+)',text)))))
    assert metadata[0]==metadata[1] and len(metadata[1]['exports'])==205
    assert not re.search(rb'LQEMU_TEST_[A-Z_]+',Path(native['provider']).read_bytes())
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,states=states,guards=guards,metadata=metadata,
        functionalProcesses=160,equalStateAndRamProcesses=146,helperAndExceptionProcesses=14,provider=native['provider'],
        providerSha256=native['providerSha256'],sourceUnits=722,nativeObjectReuse=False,providerPromoted=False,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=160,equalStateAndRamProcesses=146,exports=205)))


if __name__=='__main__':main()
