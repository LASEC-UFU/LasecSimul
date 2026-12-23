"""Audio frontend, real browser playback and real Core capture regression.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess,time
from pathlib import Path
from test_service_api import ROOT,sha,save

def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('output','server','baseline-server','core-report','baseline-core-report'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--disk',action='store_true',help='Also verify disk faults, recovery and 17 million rows')
    p.add_argument('--live',action='store_true',help='Also verify live playback in Chromium and a real isolated VS Code Webview')
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);extension=ROOT/'extension'
    for report,server in ((a.core_report,a.server),(a.baseline_core_report,a.baseline_server)):
        accepted=json.loads(report.read_text(encoding='utf-8'));assert accepted['passed']
        assert sha(server)==accepted['artifacts'][str(server.resolve())],server
    paths={Path(__file__).resolve(),a.server.resolve(),a.baseline_server.resolve(),a.core_report.resolve(),a.baseline_core_report.resolve(),extension/'package.json',extension/'package-lock.json',extension/'tsconfig.json',extension/'tsconfig.test.json',extension/'tsconfig.webview.json',extension/'test/e2e/run-audio-capture.cjs'}
    for prefix in ('src','media'):
        paths.update(f for f in (extension/prefix).rglob('*') if f.suffix in ('.ts','.js','.html','.json','.css') and f.is_file())
    if a.live:
        paths.update(extension/('test/e2e/'+name) for name in ('audio-live-timing.cjs','audio-live-timing.test.cjs','run-audio-live-prefill.cjs','run-audio-live-core.cjs','run-audio-live-vscode.cjs'))
    inputs={str(f):sha(f) for f in paths};save(out/'inputs.json',inputs)
    node=shutil.which('node');assert node;tools={node:sha(node)};env=dict(os.environ);commands=[]
    if a.live:
        code=Path(env.get('VSCODE_EXECUTABLE_PATH',str(extension/'.vscode-test/vscode-win32-x64-archive-1.128.0/Code.exe'))).resolve()
        assert code.is_file(),code
        env['VSCODE_EXECUTABLE_PATH']=str(code);tools[str(code)]=sha(code)
        products=[f for f in code.parent.glob('*/resources/app/product.json')]
        direct=code.parent/'resources/app/product.json'
        if direct.is_file():products.append(direct)
        assert len(products)==1,products
        product=products[0];tools[str(product)]=sha(product)
        package=product.with_name('package.json');tools[str(package)]=sha(package)
    def run(name,cmd,expected=0):
        started=time.monotonic()
        with (out/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=extension,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,seconds=time.monotonic()-started));save(out/'commands.json',commands)
        assert r.returncode==expected,name
    tsc=extension/'node_modules/typescript/lib/tsc.js';tools[str(tsc)]=sha(tsc)
    for config in ('tsconfig.json','tsconfig.webview.json','tsconfig.test.json'):run(config,[node,str(tsc),'-p',config])
    for test in ('ui/webview/electrical/AudioCaptureBuffer','ui/webview/electrical/LivePcmQueue','audio/LiveAudioEncoder','visual/ElectricalHistoryFlow','visual/ElectricalHistorySubscription','visual/electricalPanels','ipc/CoreClient'):
        run(test.replace('/','-'),[node,'out-test/src/'+test+'.test.js'])
    journal=None;disk=None
    if a.disk:
        env['LASECSIMUL_AUDIO_JOURNAL_TEST_OUTPUT']=str(out/'journal');env['LASECSIMUL_AUDIO_LONG_ROWS']='17000000'
        run('audio-journal',[node,'--expose-gc','out-test/src/audio/AudioJournal.test.js'])
        journal=json.loads((out/'journal/report.json').read_text());assert journal['passed'] and journal['longRows']==17000000
    env['LASECSIMUL_TEST_AUDIO_SERVER']=str(a.baseline_server.resolve())
    run('unchanged-dc-negative',[node,'out-test/src/visual/audioCapture.realCore.test.js'],1)
    assert 'audio stalled before retention fence' in (out/'unchanged-dc-negative.log').read_text(encoding='utf-8')
    env['LASECSIMUL_TEST_AUDIO_SERVER']=str(a.server.resolve())
    run('audio-real-Core',[node,'out-test/src/visual/audioCapture.realCore.test.js'])
    if a.disk:
        env['LASECSIMUL_AUDIO_DISK_TEST_OUTPUT']=str(out/'disk-Core')
        run('audio-disk-Core',[node,'out-test/src/visual/audioDisk.realCore.test.js'])
        disk=json.loads((out/'disk-Core/report.json').read_text());assert disk['passed'] and disk['realCoreFactors']==7
    run('audio-browser',[node,'test/e2e/run-audio-capture.cjs',str(out/'browser')])
    browser=json.loads((out/'browser/report.json').read_text());assert browser['passed']
    live=None;live_vscode=None;prefill=None
    if a.live:
        run('audio-live-timing',[node,'test/e2e/audio-live-timing.test.cjs'])
        run('audio-live-prefill',[node,'test/e2e/run-audio-live-prefill.cjs',str(out/'live-prefill')])
        prefill=json.loads((out/'live-prefill/report.json').read_text());assert prefill['passed']
        run('audio-live-Core-browser',[node,'test/e2e/run-audio-live-core.cjs',str(out/'live-browser')])
        live=json.loads((out/'live-browser/report.json').read_text());assert live['passed']
        run('audio-live-VSCode',[node,'test/e2e/run-audio-live-vscode.cjs',str(out/'live-vscode')])
        live_vscode=json.loads((out/'live-vscode/report.json').read_text());assert live_vscode['passed']
    for f,h in {**inputs,**tools}.items():assert sha(f)==h,f
    compiled={str(f):sha(f) for folder in ('out','out-webview','out-test/src') for f in (extension/folder).rglob('*') if f.is_file() and f.suffix=='.js'}
    save(out/'report.json',dict(passed=True,inputs=inputs,tools=tools,compiled=compiled,commands=commands,realCoreFactors=7,baselineRejected=True,browser=browser,journal=journal,diskCore=disk,livePrefill=prefill,liveBrowser=live,liveVSCode=live_vscode,scope='recording, optional disk recovery and live playback, WAV/CSV export; functional pass does not approve sustained speed or audio quality'))
    print('Audio extension campaign passed: '+str(out))
if __name__=='__main__':main()
