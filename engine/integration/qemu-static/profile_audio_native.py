"""Profile the accepted Core/audio composition without rebuilding unchanged sources.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,os,shutil,subprocess,time
from pathlib import Path
from test_service_api import ROOT,sha,save

def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('output','extension-report','server'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--window-ms',type=int,default=1500)
    a=p.parse_args();assert 650<=a.window_ms<=10000
    extension=ROOT/'extension';accepted=json.loads(a.extension_report.read_text(encoding='utf-8'));assert accepted['passed']
    script=(extension/'test/e2e/run-audio-live-vscode.cjs').resolve()
    # Only the diagnostic harness may differ. Production inputs, all compiled
    # modules and accepted tools must still match the successful campaign.
    excluded={str(script)}
    reused={f:h for f,h in accepted['inputs'].items() if f not in excluded}
    for f,h in {**reused,**accepted['compiled'],**accepted['tools']}.items():assert sha(f)==h,f
    production={str(f.resolve()) for prefix in ('src','media') for f in (extension/prefix).rglob('*') if f.is_file() and f.suffix in ('.ts','.js','.html','.json','.css')}
    assert production.issubset(reused),'New production input requires a fresh compilation/regression campaign'
    server=a.server.resolve();assert sha(server)==accepted['inputs'][str(server)]
    node=shutil.which('node');assert node and sha(node)==accepted['tools'][node]
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(Path(__file__).resolve()):sha(__file__),str(a.extension_report.resolve()):sha(a.extension_report),str(script):sha(script),str(extension/'test/e2e/audio-live-timing.cjs'):sha(extension/'test/e2e/audio-live-timing.cjs')}
    save(out/'inputs.json',inputs)
    env=dict(os.environ)
    for key in ('LASECSIMUL_AUDIO_RECORDING_EXPERIMENT','LASECSIMUL_AUDIO_PUMP_EXPERIMENT','LASECSIMUL_AUDIO_PUMP_LEGACY_HTML_SHA256'):env.pop(key,None)
    env['LASECSIMUL_TEST_AUDIO_SERVER']=str(server);env['LASECSIMUL_AUDIO_PROFILE_ONLY']='1';env['LASECSIMUL_AUDIO_PROFILE_WINDOW_MS']=str(a.window_ms)
    code=next(Path(f) for f in accepted['tools'] if Path(f).name.lower()=='code.exe');env['VSCODE_EXECUTABLE_PATH']=str(code)
    runs=[];commands=[]
    for index,enabled in enumerate((False,True,True,False)):
        env['LASECSIMUL_AUDIO_NATIVE_PROFILE']='1' if enabled else '0';name=f'native-{index}-'+('on' if enabled else 'off');cmd=[node,str(script),str(out/name)];started=time.monotonic()
        with (out/(name+'.log')).open('wb') as log:result=subprocess.run(cmd,cwd=extension,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=cmd,returncode=result.returncode,nativeProfile=enabled,seconds=time.monotonic()-started));save(out/'commands.json',commands);assert result.returncode==0,name
        report=json.loads((out/name/'report.json').read_text(encoding='utf-8'));assert report['passed'] and report['nativeProfile']==enabled and report['profileOnly'] and report['productionRecording'] and report['pumpMode']=='production' and report['recordingRows']==4096
        for case in report['cadence']:
            assert case['profileStart']['core']['enabled']==enabled and case['profileEnd']['core']['enabled']==enabled
            if enabled:assert case['profileEnd']['core']['ipc']['requests']>case['profileStart']['core']['ipc']['requests']
        runs.append(dict(name=name,nativeProfile=enabled,report=report));print(f'Finished {name}',flush=True)
    for f,h in {**inputs,**reused,**accepted['compiled'],**accepted['tools']}.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,reusedInputs=reused,reusedCompiled=accepted['compiled'],tools=accepted['tools'],commands=commands,runs=runs,scope='Existing Core profiling on/off in a real isolated VS Code fixture; no production source changes or rebuild; inclusive overlapping timings are not an exclusive CPU budget'))
    print('Native audio profile passed: '+str(out))
if __name__=='__main__':main()
