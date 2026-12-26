"""Measure restore-versus-rollback semantics of an accepted ARM DLL.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import time
from native_packet_sdk import sha, save


def main():
    if not __debug__:
        raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('native','reference','descriptor','output'):
        p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args()
    out=a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    native=json.loads(a.native.read_text(encoding='utf-8'))
    reference=json.loads(a.reference.read_text(encoding='utf-8'))
    assert native['passed'] and reference['passed']
    root=Path(__file__).resolve().parents[3]
    source=root/'engine/tests/cpu_checked_snapshot_time_client.c'
    compiler=Path(native['sdkRoot'])/'bin/gcc.exe'
    descriptor=a.descriptor.resolve()
    protected={}

    def bind(f,expected=None):
        f=Path(f).resolve()
        h=sha(f)
        if expected is not None:
            assert h==expected,f
        protected[str(f)]=h
        return f

    bind(a.native);bind(a.reference);bind(__file__);bind(source);bind(compiler)
    for name in ('cpu.h','cpu_checked.h','cpu_clock.h'):
        bind(root/'engine/cpu/include/lqemu'/name)
    # Bind the descriptor to an executed accepted campaign, not just a path.
    assert any(len(row['command'])>2 and Path(row['command'][2]).resolve()==descriptor and
        row['returncode']==0 for row in reference['commands'])
    descriptor_hashes={h for f,h in reference['protected'].items() if Path(f).resolve()==descriptor}
    assert len(descriptor_hashes)==1
    bind(descriptor,next(iter(descriptor_hashes)))
    providers={
        'primary':bind(native['provider'],native['providerSha256']),
        'legacy':bind(native['legacyDefinitionProvider'],native['legacyDefinitionProviderSha256']),
    }
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):
            env.pop(key)
    env['PATH']=str(compiler.parent)+';'+env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    commands=[]

    def run(name,cmd,expected):
        log=out/(name+'.log')
        start=time.perf_counter()
        with log.open('wb') as stream:
            process=subprocess.run([str(x) for x in cmd],cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=90)
        commands.append(dict(name=name,command=[str(x) for x in cmd],returncode=process.returncode,
            expected=expected,log=log.name,logSha256=sha(log),elapsedSeconds=time.perf_counter()-start))
        save(out/'commands.json',commands)
        assert process.returncode==expected,(name,log.read_text(errors='replace')[-4000:])
        return log.read_text(encoding='utf-8')

    exe=out/'snapshot-time.exe'
    run('compile',[compiler,'-std=c11','-O2','-Wall','-Wextra','-Werror','-municode','-static-libgcc',
        '-I'+str(root/'engine/cpu/include'),source,'-o',exe],0)
    artifacts={str(exe):sha(exe)}
    observations=[]

    def observation(body):
        rows=[json.loads(line) for line in body.splitlines() if line.startswith('{')]
        assert len(rows)==1 and 'quarantined' not in body and 'shutdown failed' not in body
        assert 'RCU callbacks drained and thread joined; pending=0' in body
        return rows[0]

    for backend,dll in providers.items():
        for hz in (12000000,16000000,168000000):
            cmd=[exe,dll,descriptor,str(hz)]
            row=observation(run(f'{backend}-{hz}',cmd,0))
            assert row['hz']==hz and row['registersRestored'] and row['ramExcluded'] and row['replayRamEqual']
            assert row['invalidRefusals']==2 and row['timeRollback'] is False
            assert row['loadedOwnPs']==row['advancedOwnPs']>row['savedOwnPs']
            assert row['loadedGlobalNs']>row['savedGlobalNs']
            assert row['replayedOwnPs']>row['advancedOwnPs']
            negative=observation(run(f'require-rollback-{backend}-{hz}',cmd+['require-rollback'],3))
            assert negative==row
            observations.append(dict(backend=backend,**row))
    for f,h in protected.items():
        assert sha(f)==h,f
    report=dict(passed=True,inputs=protected,artifacts=artifacts,commands=commands,observations=observations,
        functionalProcesses=12,expectedRollbackFailures=6,invalidRefusals=24,
        productionChanged=False,nativeRebuilt=False,compilerJobs=1,pcTelemetryPublished=False,
        continuousReservationImplemented=False,fullAuditComplete=False)
    save(out/'report.json',report)
    print(json.dumps(dict(passed=True,functionalProcesses=12,expectedRollbackFailures=6,observations=observations)))


if __name__=='__main__':
    main()
