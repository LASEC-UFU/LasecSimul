"""Original Arduino time APIs, real Core/editor loader and retained instrument traces.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('core','native','firmware','negative','client','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--smoke',action='store_true');a=p.parse_args()
    for name in ('core','native','firmware','negative','client','output'):setattr(a,name,getattr(a,name).resolve())
    out=a.output;out.mkdir(parents=True,exist_ok=False)
    reports={key:json.loads(getattr(a,key).read_text(encoding='utf-8')) for key in ('core','native','firmware','negative','client')}
    assert reports['core']['passed'] and reports['core']['productionMain'] and reports['native']['passed'] and reports['client']['passed']
    protected={};inputs={str(Path(__file__).resolve()):sha(__file__)};commands=[];artifacts={};histories=[]
    for name,report in reports.items():
        path=getattr(a,name).resolve();protected[str(path)]=sha(path)
        groups=('inputs','protected','artifacts') if name in ('core','firmware','negative') else ('artifacts',) if name=='native' else ('inputs','outputs')
        for group in groups:
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
        if name in ('firmware','negative'):
            assert report['compiled'] and not report['sdkPatched'] and not report['libraryEntry']
            assert report['sdkCommit']=='86df345b3cf46754a5db38fb983ec2808ce31303'
            for file,digest in report['upstream'].items():assert sha(file)==digest;protected[file]=digest
    assert reports['negative']['sketchDefines']==['LQ_AVR_CLOCK_NO_DELAY'] and not reports['firmware']['sketchDefines']
    client=reports['client'];assert client['noEmitOnError'];protected[client['log']]=client['logSha256'];assert sha(client['log'])==client['logSha256']
    script=next(Path(file) for file in client['outputs'] if file.endswith('/src/mcu/checkedAvrClock.realCore.test.js') or file.endswith('\\src\\mcu\\checkedAvrClock.realCore.test.js'))
    node=Path(shutil.which('node'));inputs[str(node)]=sha(node)
    env=dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];env['NODE_PATH']=str(ROOT/'extension/node_modules');env['LASECSIMUL_LQEMU_CLOCK']='rational'
    for key in list(env):
        if key.startswith('LQEMU_'):env.pop(key)
    def run(model,rate,compiler,negative=False):
        label=model+'-'+compiler+'-'+rate+('-negative' if negative else '');history=out/(label+'.json');log=out/(label+'.log')
        native=Path(reports['native']['builds'][compiler]['engine'])/'lqemu-cpu-avr.dll'
        descriptor=a.native.parent/(model+'.lqchip');assert str(native) in reports['native']['artifacts'] and str(descriptor) in reports['native']['artifacts']
        image=reports['negative' if negative else 'firmware']['firmwares'][model]['elf']
        for key,value in dict(CORE=reports['core']['core'],PROVIDER=native,DESCRIPTOR=descriptor,FIRMWARE=image,MODEL=model,RATE=rate,OUTPUT=history).items():env['LQEMU_AVR_CLOCK_'+key]=str(value)
        cmd=[str(node),str(script)]
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=ROOT/'extension',env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=240)
        body=log.read_text(encoding='utf-8',errors='replace')
        row=dict(name=label,command=cmd,returncode=r.returncode,expectedFailure=negative,log=log.name,logSha256=sha(log),environment={k:v for k,v in env.items() if k.startswith(('LQEMU_AVR_CLOCK_','LASECSIMUL_'))})
        commands.append(row);save(out/'commands.json',commands);artifacts[str(log)]=sha(log)
        if negative:
            assert r.returncode!=0 and 'Arduino clock sketch must produce six edges' in body and not history.exists(),(label,body[-3000:])
        else:
            assert not r.returncode and 'AVR CLOCK EDITOR passed=1' in body,(label,body[-3000:])
            data=json.loads(history.read_text(encoding='utf-8'));assert data['epochs']==2 and len(data['histories'])==2
            assert len(data['traces'])==2
            for capture,trace in zip(data['histories'],data['traces']):
                assert capture['rows']==1251 and len(capture['transitions'])==6
                assert len(trace['captures'])==2
                assert all(c['pages']>=3 and c['acknowledgements']>=3 for c in trace['captures'])
                assert trace['captures'][0]['overwritten']>0
                if trace['epoch']==0:assert 20400000<=trace['heldAtNs']<=20480000
                grid=list(range(0,25000001,20000));digital=trace['digital'];analog=trace['analog']
                assert digital['timestampsNs']==grid and len(digital['values'])==1251
                edges=[];previous='0'
                for stamp,values in zip(grid,digital['values']):
                    assert len(values)==8 and values[0] in ('0','1') and values[1:]==['0']*7
                    if values[0]!=previous:previous=values[0];edges.append(dict(ns=stamp,value=previous))
                assert edges==capture['transitions']
                assert len(analog['channels'])==4
                for channel,series in enumerate(analog['channels']):
                    assert series['timestampsNs']==grid and len(series['values'])==1251
                    for index,value in enumerate(series['values']):
                        expected=5*1000/1040 if channel==0 and digital['values'][index][0]=='1' else 0
                        assert abs(value-expected)<1e-5
                baseline=next((h for h in histories if h['model']==model),None)
                if baseline:
                    for key in ('digitalSha256','analogSha256','transitions'):assert capture[key]==baseline[key],(label,key)
                histories.append(dict(model=model,rate=rate,compiler=compiler,**capture))
            artifacts[str(history)]=sha(history)
        print(label+' passed',flush=True)
    for model in ('atmega328p','atmega32u4'):
        for rate in (('0',) if a.smoke else ('0','1','1.5','2','2.5','3','switch')):run(model,rate,'msvc')
        if not a.smoke:run(model,'0','gcc');run(model,'0','msvc',True)
    for group in (inputs,protected,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,histories=histories,
        positiveProcesses=sum(not r['expectedFailure'] for r in commands),negativeProcesses=sum(r['expectedFailure'] for r in commands),
        epochs=len(histories),smoke=a.smoke,productionMain=True,vscodeSurfaceMocked=True,sdkPatched=False,ramInjected=False,
        fullHistoryWindowNs=25000000,historySampleIntervalNs=20000,productionHistoryFlow=True,
        nativeRingCapacity=1024,captureContinuesPastNativeRing=True,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,epochs=len(histories),processes=len(commands))))


if __name__=='__main__':main()
