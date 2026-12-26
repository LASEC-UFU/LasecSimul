"""Replay checkpoint state and injected stream failures against the native reference.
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
    for name in ('build','reference','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();build=json.loads(a.build.read_text());reference=json.loads(a.reference.read_text())
    assert build['passed'] and reference['passed'] and reference['functionalProcesses']==470
    native=json.loads(Path(build['nativeReport']).read_text());verify(native)
    for report in (build,reference):
        for group in ('inputs','generated','artifacts','closures'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    # The loop executables are bound by the accepted build report, itself an
    # input of the functional reference. Do not trust an executable by path.
    cost_file=next(Path(f) for f in reference['inputs'] if Path(f).parent.name=='build-v3')
    cost=json.loads(cost_file.read_text());assert cost['passed']
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(f.resolve()):sha(f) for f in (a.build,a.reference,Path(__file__))}
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    corpus={variant+'-'+c['name'] for c in reference['cases'] for variant in (c['variant'],)}
    loops={c['name'] for c in reference['loopCases']}
    commands=[];artifacts={};cases=[];controls=[];contracts=0
    for row in reference['commands']:
        name=row['name']
        if name.startswith('compile-'):continue
        cmd=list(row['command']);exe=Path(cmd[0])
        digest=reference['inputs'].get(str(exe),reference['artifacts'].get(str(exe),cost['artifacts'].get(str(exe))))
        assert digest and sha(exe)==digest;inputs[str(exe)]=digest
        variant='corrupt' if name.startswith('corrupt-') else 'diagnostic' if name.startswith('diagnostic-') or name.endswith('-diagnostic') else 'fast'
        if name.endswith('-reference'):variant='reference'
        cmd[1]=native['provider'] if variant=='reference' else build['providers'][variant]
        original_ram=original_state=ram=state=None
        if name in corpus or name.startswith('corrupt-'):
            original_ram=Path(cmd[-1]);ram=out/(name+'.ram');cmd[-1]=str(ram)
            if name.startswith('corrupt-'):cmd[-2]=str(out/(name+'.json'))
        elif name in loops:
            original_state=Path(cmd[-2]);original_ram=Path(cmd[-1]);state=out/(name+'.json');ram=out/(name+'.ram')
            cmd[-2:]=[str(state),str(ram)]
        run_env=dict(env)
        if '-ignored-' in name:
            hook=name.split('-ignored-',1)[1].rsplit('-',1)[0];run_env[hook]='invalid-private-command'
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=run_env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        artifacts[str(log)]=sha(log);commands.append(dict(name=name,command=cmd,cwd=str(out),returncode=r.returncode,log=str(log)))
        save(out/'commands.json',commands);actual=log.read_text(encoding='utf-8')
        if variant=='corrupt':
            assert r.returncode==1 and 'single capture reference mismatch: stream' in actual
            controls.append(name);continue
        assert not r.returncode,(name,actual[-1500:])
        assert 'RCU callbacks drained and thread joined; pending=0' in actual and 'quarantined' not in actual
        old_log=Path(row['log']);assert sha(old_log)==reference['artifacts'][str(old_log)];expected=old_log.read_text(encoding='utf-8')
        if variant=='diagnostic':
            # Unit/batch baselines and ignored-hook checks never save a
            # checkpoint. Require the error-contract checks in every saving case.
            saves=not ((name.startswith('diagnostic-prefix-') and name.endswith('-baseline')) or '-ignored-' in name or
                       (name in loops and cmd[4] in ('single','batch')))
            assert ('snapshotStreamContracts=2' in actual)==saves,name
            contracts+=saves
        if name in corpus:
            parsed=False
            for prefix in ('coreCheckpointState=','prefixState='):
                values=lambda text:[json.loads(line[len(prefix):]) for line in text.splitlines() if line.startswith(prefix)]
                left,right=values(expected),values(actual);assert left==right,(name,prefix)
                if left:
                    assert sha(original_ram)==reference['artifacts'][str(original_ram)] and ram.read_bytes()==original_ram.read_bytes()
                    artifacts[str(ram)]=sha(ram);parsed=True
            if not parsed:
                marker='Helper-memory barrier/rollback/RCU checks passed' if 'stack-' in name or 'vector-host' in name else 'Exception-transition prefix refused without host effects'
                assert marker in actual
            kind='checkpoint'
        elif name in loops:
            assert sha(original_state)==reference['artifacts'][str(original_state)] and sha(original_ram)==reference['artifacts'][str(original_ram)]
            assert not differences(json.loads(original_state.read_text()),json.loads(state.read_text()),original_ram.read_bytes(),ram.read_bytes()),name
            for f in (state,ram):artifacts[str(f)]=sha(f)
            kind='loop'
        else:
            assert name.startswith('wire-'),name
            values=lambda text:[json.loads(line) for line in text.splitlines() if line.startswith('{')]
            assert values(expected)==values(actual) and len(values(actual))==1;kind='save-load'
        cases.append(dict(name=name,variant=variant,kind=kind))
    assert len(cases)==470 and len(controls)==2 and contracts==146,(len(cases),len(controls),contracts)
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,cases=cases,controls=controls,
        functionalProcesses=470,negativeControls=2,errorContractProcesses=contracts,errorKindsPerProcess=2,
        fullStateEqual=True,diagnosticWireBytesEqual=True,throughputMeasured=False,providerPromoted=False))
    print(json.dumps(dict(passed=True,functionalProcesses=470,negativeControls=2,errorContractProcesses=contracts)))


if __name__=='__main__':main()
