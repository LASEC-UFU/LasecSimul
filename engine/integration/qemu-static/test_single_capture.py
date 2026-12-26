"""Compare single capture, full wire bytes and existing public checkpoint corpus.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
from native_packet_sdk import environment,sha,save
from run_checkpoint_cost import differences
from test_service_api import ROOT,vc_environment


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','reference','client','cost','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();reports={name:json.loads(getattr(a,name).read_text()) for name in ('build','reference','client','cost')}
    build,reference,client,cost=(reports[name] for name in ('build','reference','client','cost'))
    assert all(report['passed'] for report in reports.values()) and reference['functionalProcesses']==160
    for report in reports.values():
        for group in ('inputs','protected','artifacts','closures','generated','reusedObjects'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(getattr(a,name).resolve()):sha(getattr(a,name)) for name in ('build','reference','client','cost')}
    inputs[str(Path(__file__).resolve())]=sha(__file__)
    native_report=next(Path(file) for file in build['inputs'] if Path(file).name=='report.json' and Path(file).parent.name=='native rebuilt v4 with spaces')
    native=json.loads(native_report.read_text());env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    commands=[];artifacts={};cases=[];wire=[];functional=[];controls=[]
    def run(name,cmd,run_env=env,code=0):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=run_env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        artifacts[str(log)]=sha(log);commands.append(dict(name=name,command=cmd,cwd=str(out),returncode=r.returncode,log=str(log)))
        save(out/'commands.json',commands);assert r.returncode==code,(name,r.returncode,log)
        return log.read_text(encoding='utf-8',errors='replace')
    source=ROOT/'engine/tests/cpu_checked_snapshot_time_client.c';inputs[str(source)]=sha(source)
    wire_clients={}
    for compiler in ('gcc','msvc'):
        folder=out/compiler;folder.mkdir();exe=folder/'wire.exe'
        run_env=env if compiler=='gcc' else vc_environment();run_env['VSLANG']='1033'
        tool=Path(native['sdkRoot'])/'bin/gcc.exe' if compiler=='gcc' else Path(shutil.which('cl.exe',path=run_env['PATH']))
        inputs[str(tool)]=sha(tool)
        cmd=[tool,'-std=c11','-O2','-municode','-I'+str(ROOT/'engine/cpu/include'),source,'-o',exe] if compiler=='gcc' else [tool,'/nologo','/std:c11','/O2','/D_CRT_SECURE_NO_WARNINGS','/I'+str(ROOT/'engine/cpu/include'),source,'/Fe'+str(exe),'/Fo'+str(folder)+'/']
        run('compile-wire-'+compiler,cmd,run_env);artifacts[str(exe)]=sha(exe);wire_clients[compiler]=exe
    descriptor=next(Path(file) for file in cost['inputs'] if file.endswith('.lqchip'));inputs[str(descriptor)]=sha(descriptor)
    selected=[row for row in reference['commands'] if len(row['command'])>=2 and Path(row['command'][1])==Path(reference['provider'])]
    assert len(selected)==160
    for variant in ('fast','diagnostic'):
        for row in selected:
            cmd=list(row['command']);exe=Path(cmd[0]);assert sha(exe)==reference['inputs'][str(exe)]
            inputs[str(exe)]=sha(exe);cmd[1]=build['providers'][variant]
            original=Path(cmd[-1]);ram=out/(variant+'-'+row['name']+'.ram');cmd[-1]=str(ram)
            log=Path(row['log']);log=log if log.is_absolute() else a.reference.parent/log
            assert sha(log)==row['logSha256'];expected=log.read_text(encoding='utf-8');inputs[str(log)]=sha(log)
            run_env=dict(env)
            if row['name'].startswith('ignored-'):
                hook=row['name'].removeprefix('ignored-').rsplit('-',1)[0];run_env[hook]='invalid-private-command'
            actual=run(variant+'-'+row['name'],cmd,run_env)
            assert 'RCU callbacks drained and thread joined; pending=0' in actual and 'quarantined' not in actual
            parsed=False
            for prefix in ('coreCheckpointState=','prefixState='):
                values=lambda text:[json.loads(line[len(prefix):]) for line in text.splitlines() if line.startswith(prefix)]
                left,right=values(expected),values(actual);assert left==right,(variant,row['name'],prefix)
                if left:
                    assert len(left)==1 and sha(original)==reference['artifacts'][str(original)]
                    assert ram.read_bytes()==original.read_bytes() and ram.stat().st_size==131072
                    artifacts[str(ram)]=sha(ram);parsed=True
            if not parsed:
                marker='Helper-memory barrier/rollback/RCU checks passed' if 'stack-' in row['name'] or 'vector-host' in row['name'] else 'Exception-transition prefix refused without host effects'
                assert marker in actual
            cases.append(dict(variant=variant,name=row['name'],structured=parsed))
        for row in cost['functional']:
            expected=json.loads(Path(cost['references'][str(row['hz'])+'-'+str(row['units'])]['file']).read_text())
            name=variant+'-'+row['label'];state=out/(name+'.json');ram=out/(name+'.ram')
            run(name,[client['executables'][row['compiler']],build['providers'][variant],descriptor,row['hz'],row['mode'],row['quantum'],row['units'],1024,4,state,ram])
            actual=json.loads(state.read_text());assert actual['closed'] and actual['affinityRestored']
            assert not differences(expected['state'],actual,bytes.fromhex(expected['ramSnapshotsHex']),ram.read_bytes()),name
            for file in (state,ram):artifacts[str(file)]=sha(file)
            functional.append(dict(variant=variant,name=name,state=str(state),ram=str(ram)))
    for compiler,exe in wire_clients.items():
        for hz in (12000000,16000000,168000000):
            previous=None
            for variant,provider in {'reference':reference['provider'],**{key:build['providers'][key] for key in ('fast','diagnostic')}}.items():
                text=run('wire-'+compiler+'-'+str(hz)+'-'+variant,[exe,provider,descriptor,hz])
                values=[json.loads(line) for line in text.splitlines() if line.startswith('{')];assert len(values)==1
                if previous is None:previous=values[0]
                else:assert previous==values[0],(compiler,hz,variant)
                assert 'RCU callbacks drained and thread joined; pending=0' in text and 'quarantined' not in text
                wire.append(dict(compiler=compiler,hz=hz,variant=variant,state=values[0]))
    for compiler in ('gcc','msvc'):
        name='corrupt-'+compiler
        text=run(name,[client['executables'][compiler],build['providers']['corrupt'],descriptor,168000000,'prefix',16,1024,1024,4,out/(name+'.json'),out/(name+'.ram')],code=1)
        assert 'single capture reference mismatch' in text
        controls.append(dict(compiler=compiler,corruptWireDetected=True))
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    for report in reports.values():
        for group in ('inputs','protected','artifacts','closures','generated','reusedObjects'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    assert len(cases)==320 and sum(row['structured'] for row in cases)==292 and len(functional)==132 and len(wire)==18 and len(controls)==2
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,cases=cases,loopCases=functional,wireCases=wire,controls=controls,
        checkpointProcesses=320,equalStateAndRamProcesses=292,helperAndExceptionProcesses=28,fullLoopProcesses=132,publicSaveLoadProcesses=18,negativeControls=2,
        functionalProcesses=470,diagnosticWireBytesComparedToOriginal=True,publicBufferRulesCompared=True,providerPromoted=False,throughputMeasured=False))
    print(json.dumps(dict(passed=True,functionalProcesses=470,negativeControls=2)))

if __name__=='__main__':main()
