"""Replay accepted cases on the freshly reconstructed single-capture DLL.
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
    for name in ('native','verification','build','reference','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.native.read_text());verify(native)
    checked=json.loads(a.verification.read_text());build=json.loads(a.build.read_text());reference=json.loads(a.reference.read_text())
    assert checked['passed'] and checked['nativeReportSha256']==sha(a.native)
    assert native['sourceUnits']==722 and not native['nativeObjectReuse'] and build['passed']
    assert reference['passed'] and reference['functionalProcesses']==470
    for report in (build,reference):
        for group in ('inputs','artifacts','generated','closures'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(getattr(a,name).resolve()):sha(getattr(a,name)) for name in ('native','verification','build','reference')}
    inputs[str(Path(__file__).resolve())]=sha(__file__)
    cost_build_file=next(Path(file) for file in reference['inputs'] if Path(file).parent.name=='build-v3')
    assert sha(cost_build_file)==reference['inputs'][str(cost_build_file)]
    cost_build=json.loads(cost_build_file.read_text())
    assert cost_build['passed']
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    commands=[];artifacts={};cases=[]
    corpus={'fast-'+row['name'] for row in reference['cases'] if row['variant']=='fast'}
    loops={row['name']:row for row in reference['loopCases'] if row['variant']=='fast'}
    selected=[row for row in reference['commands'] if row['name'] in corpus or row['name'] in loops or
              (row['name'].startswith('wire-') and row['name'].endswith('-fast'))]
    assert len(selected)==232
    for row in selected:
        cmd=list(row['command']);assert Path(cmd[1])==Path(build['providers']['fast'])
        exe=Path(cmd[0]);digest=reference['inputs'].get(str(exe),reference['artifacts'].get(str(exe),cost_build['artifacts'].get(str(exe))))
        assert digest and sha(exe)==digest;inputs[str(exe)]=digest
        old_log=Path(row['log']);assert sha(old_log)==reference['artifacts'][str(old_log)];expected=old_log.read_text(encoding='utf-8')
        cmd[1]=native['provider'];ram=None;state=None
        if row['name'] in corpus:
            original_ram=Path(cmd[-1]);ram=out/(row['name']+'.ram');cmd[-1]=str(ram)
        elif row['name'] in loops:
            original_state=Path(cmd[-2]);original_ram=Path(cmd[-1])
            state=out/(row['name']+'.json');ram=out/(row['name']+'.ram');cmd[-2:]=[str(state),str(ram)]
        run_env=dict(env)
        if row['name'].startswith('fast-ignored-'):
            hook=row['name'].removeprefix('fast-ignored-').rsplit('-',1)[0];run_env[hook]='invalid-private-command'
        log=out/(row['name']+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=run_env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        artifacts[str(log)]=sha(log);commands.append(dict(name=row['name'],command=cmd,cwd=str(out),returncode=r.returncode,log=str(log)))
        save(out/'commands.json',commands);actual=log.read_text(encoding='utf-8');assert not r.returncode,(row['name'],actual[-1000:])
        assert 'RCU callbacks drained and thread joined; pending=0' in actual and 'quarantined' not in actual
        if row['name'] in corpus:
            parsed=False
            for prefix in ('coreCheckpointState=','prefixState='):
                values=lambda text:[json.loads(line[len(prefix):]) for line in text.splitlines() if line.startswith(prefix)]
                left,right=values(expected),values(actual);assert left==right,(row['name'],prefix)
                if left:
                    assert sha(original_ram)==reference['artifacts'][str(original_ram)] and ram.read_bytes()==original_ram.read_bytes()
                    artifacts[str(ram)]=sha(ram);parsed=True
            if not parsed:
                marker='Helper-memory barrier/rollback/RCU checks passed' if 'stack-' in row['name'] or 'vector-host' in row['name'] else 'Exception-transition prefix refused without host effects'
                assert marker in actual
            kind='checkpoint'
        elif row['name'] in loops:
            assert sha(original_state)==reference['artifacts'][str(original_state)] and sha(original_ram)==reference['artifacts'][str(original_ram)]
            left=json.loads(original_state.read_text());right=json.loads(state.read_text())
            assert not differences(left,right,original_ram.read_bytes(),ram.read_bytes()),row['name']
            for file in (state,ram):artifacts[str(file)]=sha(file)
            kind='loop'
        else:
            values=lambda text:[json.loads(line) for line in text.splitlines() if line.startswith('{')]
            assert values(expected)==values(actual) and len(values(actual))==1;kind='save-load'
        cases.append(dict(name=row['name'],kind=kind))
    verify(native)
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,cases=cases,functionalProcesses=232,
        checkpointProcesses=160,loopProcesses=66,saveLoadProcesses=6,provider=native['provider'],providerSha256=native['providerSha256'],
        nativeObjectReuse=False,sourceUnits=722,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=232,sourceUnits=722,nativeObjectReuse=False)))

if __name__=='__main__':main()
