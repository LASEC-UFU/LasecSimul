"""Replay frozen two-core idle clients against a verified full native provider.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,subprocess
from pathlib import Path
from test_service_api import ROOT,save,sha
from test_context_retirement import verify as verify_native

def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['reference','native-manifest','output']:p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    ref=a.reference.resolve();report=json.loads(ref.read_text());assert report['passed'] and report['planned']
    epoch_path=ref.parent/'epoch.json';assert sha(epoch_path)==report['epochSha256'];epoch=json.loads(epoch_path.read_text())
    native=json.loads(a.native_manifest.read_text());assert native['passed'];verify_native(native)
    provider=Path(native['provider']);assert sha(provider)==native['providerSha256']
    inputs={**epoch['inputs'],**epoch['external'],**report['executables'],
            str(ref):sha(ref),str(epoch_path):sha(epoch_path),str(a.native_manifest.resolve()):sha(a.native_manifest),
            str(provider):sha(provider),str(Path(__file__).resolve()):sha(__file__)}
    for build in report['buildState'].values():inputs.update(build['objects'])
    def verify():
        for f,h in inputs.items():assert sha(f)==h,f
    verify();save(out/'inputs.json',inputs);rows=[]
    env=dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    for key in list(env):
        if key.startswith('LASECSIMUL_TEST_'):env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',
               LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='0',LASECSIMUL_TEST_PLANNED_IDLE='1')
    for previous in report['runs']:
        cmd=list(previous['command']);assert sha(cmd[0])==report['executables'][cmd[0]]
        old_log=ref.parent/previous['log'];assert sha(old_log)==previous['logSha256'];inputs[str(old_log)]=sha(old_log)
        cmd[1]=str(provider);label=previous['label'];log=out/(label+'.log')
        with log.open('wb') as stream:
            result=subprocess.run(cmd,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=90)
        text=log.read_text(encoding='utf-8',errors='replace');old=old_log.read_text(encoding='utf-8',errors='replace')
        assert result.returncode==0 and 'PLANNED_IDLE enabled=1 queries=6' in text,label
        assert 'SERVICE_IDLE cohorts=3 sessions=6 cyclesAccounted=1 mappingsReleased=1 terminalClosed=1' in text
        assert 'quarantined' not in text and 'shutdown failed' not in text
        assert 'trace=' in text and text.split('trace=')[-1].strip()==old.split('trace=')[-1].strip(),label
        rows.append(dict(label=label,command=cmd,returncode=result.returncode,passed=True,log=log.name,logSha256=sha(log)))
        save(out/'runs.json',rows)
    verify();verify_native(native)
    # Keep the original compiled-object receipt; all replay rows above were
    # actually executed against the new DLL. The pair runner can reuse it.
    save(out/'epoch.json',dict(inputs=inputs,external=epoch['external'],smoke=report['smoke']))
    result=dict(report);result.update(runs=rows,providerSha256=sha(provider),epochSha256=sha(out/'epoch.json'),
        reference=str(ref),referenceSha256=sha(ref),reusedExecutables=True,compiled=False,
        scope='Actual two-core idle replay on full provider; compiled clients reused by hash; exact traces against partial reference')
    save(out/'report.json',result)
    print(json.dumps(dict(passed=True,runs=len(rows),output=str(out))))

if __name__=='__main__':main()
