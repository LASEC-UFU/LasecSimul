"""Replay complete state against a freshly rebuilt NVIC snapshot provider.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import subprocess
from native_packet_sdk import environment,sha,save
from run_checkpoint_cost import differences
from test_context_retirement import verify


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','verification','reference','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.native.read_text());verify(native)
    reference=json.loads(a.reference.read_text());checked=json.loads(a.verification.read_text())
    assert native['sourceUnits']==722 and not native['nativeObjectReuse']
    assert checked['passed'] and checked['nativeReportSha256']==sha(a.native)
    assert reference['passed'] and reference['functionalProcesses']==470
    for group in ('inputs','artifacts'):
        for file,digest in reference[group].items():assert sha(file)==digest,file
    inputs={str(file.resolve()):sha(file) for file in (a.native,a.verification,a.reference,Path(__file__))}
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    selected={c['name']:c['kind'] for c in reference['cases'] if c['variant']=='fast'}
    assert len(selected)==232
    artifacts={};commands=[];cases=[]
    for row in reference['commands']:
        name=row['name']
        if name not in selected:continue
        kind=selected[name];cmd=list(row['command']);exe=Path(cmd[0])
        assert sha(exe)==reference['inputs'][str(exe)];inputs[str(exe)]=sha(exe);cmd[1]=native['provider']
        old_ram=old_state=ram=state=None
        if kind=='checkpoint':
            old_ram=Path(cmd[-1]);ram=out/(name+'.ram');cmd[-1]=str(ram)
        elif kind=='loop':
            old_state=Path(cmd[-2]);old_ram=Path(cmd[-1]);state=out/(name+'.json');ram=out/(name+'.ram');cmd[-2:]=[str(state),str(ram)]
        run_env=dict(env)
        if '-ignored-' in name:
            hook=name.split('-ignored-',1)[1].rsplit('-',1)[0];run_env[hook]='invalid-private-command'
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=run_env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        artifacts[str(log)]=sha(log);commands.append(dict(name=name,command=cmd,cwd=str(out),returncode=r.returncode,log=str(log)))
        save(out/'commands.json',commands);actual=log.read_text(encoding='utf-8');assert not r.returncode,(name,actual[-1500:])
        assert 'RCU callbacks drained and thread joined; pending=0' in actual and 'quarantined' not in actual
        expected=Path(row['log']).read_text(encoding='utf-8')
        if kind=='checkpoint':
            parsed=False
            for prefix in ('coreCheckpointState=','prefixState='):
                values=lambda text:[json.loads(line[len(prefix):]) for line in text.splitlines() if line.startswith(prefix)]
                left,right=values(expected),values(actual);assert left==right,(name,prefix)
                if left:
                    assert ram.read_bytes()==old_ram.read_bytes();artifacts[str(ram)]=sha(ram);parsed=True
            if not parsed:
                marker='Helper-memory barrier/rollback/RCU checks passed' if 'stack-' in name or 'vector-host' in name else 'Exception-transition prefix refused without host effects'
                assert marker in actual
        elif kind=='loop':
            assert not differences(json.loads(old_state.read_text()),json.loads(state.read_text()),old_ram.read_bytes(),ram.read_bytes()),name
            for f in (state,ram):artifacts[str(f)]=sha(f)
        else:
            assert kind=='save-load'
            values=lambda text:[json.loads(line) for line in text.splitlines() if line.startswith('{')]
            assert values(expected)==values(actual) and len(values(actual))==1
        cases.append(dict(name=name,kind=kind))
    assert len(cases)==232
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,cases=cases,
        functionalProcesses=232,sourceUnits=722,nativeObjectReuse=False,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=232,sourceUnits=722)))


if __name__=='__main__':main()
