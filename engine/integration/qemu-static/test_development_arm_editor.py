"""Exercise the official main/editor with the versioned ARM DLL and no SDK PATH.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_service_api import ROOT,sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('core','runtime','reference','compilation','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();core=json.loads(a.core.read_text());runtime=json.loads(a.runtime.read_text());reference=json.loads(a.reference.read_text());compilation=json.loads(a.compilation.read_text())
    assert all(r['passed'] for r in (core,runtime,reference,compilation))
    assert core['productionMain'] and runtime['sdkPathRemoved'] and runtime['smokePassed'] and not compilation['returncode']
    def canonical(values):
        result={}
        for file,digest in values.items():
            key=str(Path(file).resolve());assert key not in result or result[key]==digest
            result[key]=digest
        return result
    compiled_outputs=canonical(compilation['outputs']);reference_inputs=canonical(reference['inputs']);reference_artifacts=canonical(reference['artifacts'])
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(f.resolve()):sha(f) for f in (a.core,a.runtime,a.reference,a.compilation,Path(__file__))}
    for report in (core,runtime):
        for group in ('inputs','protected','artifacts'):
            for f,h in report.get(group,{}).items():assert sha(f)==h,f
    for group in ('inputs','outputs'):
        for f,h in compilation[group].items():assert sha(f)==h,f;inputs[str(Path(f).resolve())]=h
    assert sha(compilation['log'])==compilation['logSha256']
    provider=Path(runtime['provider']);assert sha(provider)==runtime['providerSha256']
    manifest=Path(runtime['runtimeManifest']);installed=json.loads(manifest.read_text())
    for name,h in installed['files'].items():assert sha(provider.parent/name)==h
    windows=Path(os.environ['SystemRoot']);env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['PATH']=';'.join(map(str,(provider.parent,windows/'System32',windows)))
    env['NODE_PATH']=str(ROOT/'extension/node_modules')
    env['LASECSIMUL_LQEMU_CLOCK']='rational';env['LASECSIMUL_LQEMU_DISCRETE_ADMISSION']='0'
    commands=[];histories=[];artifacts={};rates=[]
    for row in reference['commands']:
        name=row['name'];assert name.startswith('hal-') or name=='gpio-instead-of-hal'
        previous=row['environment'];run_env=dict(env)
        for key,value in previous.items():
            if key.startswith('LQEMU_F411_EDITOR_') and key not in ('LQEMU_F411_EDITOR_CORE','LQEMU_F411_EDITOR_PROVIDER','LQEMU_F411_EDITOR_HISTORY_OUT'):
                run_env[key]=value
                if key not in ('LQEMU_F411_EDITOR_RATE',):
                    file=Path(value).resolve();assert sha(file)==reference_inputs[str(file)],file;inputs[str(file)]=sha(file)
        run_env['LQEMU_F411_EDITOR_CORE']=core['core'];run_env['LQEMU_F411_EDITOR_PROVIDER']=str(provider)
        rate=previous['LQEMU_F411_EDITOR_RATE'];negative=bool(row['expectedFailure'])
        history=out/('negative-history.json' if negative else 'history-'+rate+'.json');run_env['LQEMU_F411_EDITOR_HISTORY_OUT']=str(history)
        cmd=row['command'];script=Path(cmd[1]).resolve()
        assert sha(script)==compiled_outputs[str(script)]
        executable=Path(cmd[0]).resolve();assert sha(executable)==reference_inputs[str(executable)];inputs[str(executable)]=sha(executable)
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=ROOT/'extension',env=run_env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        body=log.read_text(encoding='utf-8',errors='replace');artifacts[str(log)]=sha(log)
        commands.append(dict(name=name,command=cmd,cwd=str(ROOT/'extension'),returncode=r.returncode,expectedFailure=negative,
            environment={k:v for k,v in run_env.items() if k.startswith(('LASECSIMUL_','LQEMU_')) or k=='PATH'},log=str(log),logSha256=sha(log)))
        save(out/'commands.json',commands)
        if negative:
            assert r.returncode!=0 and 'AssertionError' in body and '+ []' in body and 'F411 EDITOR passed=1' not in body
            assert not history.exists()
        else:
            assert not r.returncode and 'F411 EDITOR passed=1 epochs=4 HAL=2' in body and 'GPIO=8 shutdown=clean' in body,(name,body[-2000:])
            assert 'shutdown failed' not in body and 'quarantined' not in body
            old=Path(previous['LQEMU_F411_EDITOR_HISTORY_OUT']).resolve();assert sha(old)==reference_artifacts[str(old)]
            current=json.loads(history.read_text());assert current==json.loads(old.read_text()),name
            assert current['epochs']==4 and len(current['histories'])==2
            assert all(h['rows']==h['analogRows']==601 for h in current['histories'])
            histories.append(current);rates.append(rate);artifacts[str(history)]=sha(history);inputs[str(old)]=sha(old)
        print(name+' passed',flush=True)
    assert len(commands)==8 and len(histories)==7 and rates==['0','1','1.5','2','2.5','3','switch']
    for report in (core,runtime):
        for group in ('inputs','protected','artifacts'):
            for f,h in report.get(group,{}).items():assert sha(f)==h,f
    for f,h in inputs.items():assert sha(f)==h,f
    for name,h in installed['files'].items():assert sha(provider.parent/name)==h
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,histories=histories,
        positiveProcesses=7,negativeProcesses=1,epochs=28,requestedRates=rates,digitalRows=8414,analogRowsPerChannel=8414,
        core=core['core'],provider=str(provider),providerSha256=runtime['providerSha256'],sdkPathRemoved=True,
        productionMain=True,vscodeSurfaceMocked=True,compiledTestsReused=True,allCompilationInputsVerified=True,
        baselineHistoriesEqual=True,globalSettingsChanged=False,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,epochs=28,positiveProcesses=7,negativeProcesses=1,sdkPathRequired=False)))


if __name__=='__main__':main()
