"""Validate completed-frame monitors through Core properties, IPC and editor.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import uuid
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__: raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('baseline','ip','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--baseline-ref',default='c96c2d1ef09943a4969a42d1fbea9b11df0b8b10')
    p.add_argument('--smoke',action='store_true')
    p.add_argument('--build-base',type=Path)
    p.add_argument('--editor-reference',type=Path)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    baseline=json.loads(a.baseline.read_text(encoding='utf-8'));ip=json.loads(a.ip.read_text(encoding='utf-8'))
    assert baseline['passed'] and not baseline['smoke'] and len(baseline['runs'])==98 and ip['passed']
    protected={str(a.baseline.resolve()):sha(a.baseline),str(a.ip.resolve()):sha(a.ip)};delta={};phase_delta={};commands=[];runs=[];artifacts={}
    allowed={str(ROOT/name) for name in (
        'core/src/mcu/lqemu/CheckedSam3xAdapter.cpp','core/src/mcu/lqemu/CheckedSam3xAdapter.hpp',
        'core/src/mcu/lqemu/CheckedMcuFactory.cpp','core/src/mcu/lqemu/CheckedMcuFactory.hpp',
        'core/src/mcu/McuComponent.cpp','core/src/app/CoreApplication.cpp',
        'core/test/core/mcu/CheckedSam3xUartProfileTest.cpp','core/test/core/mcu/CheckedSam3xArduinoUartTest.cpp',
        'engine/ip/src/sam_uart.c','engine/ip/include/lqemu/sam_uart.h','engine/tests/sam_uart_test.c',
        'engine/integration/qemu-static/test_sam3x_uart_ip.py')}
    for group in ('inputs','protected','artifacts'):
        for name,digest in baseline.get(group,{}).items():
            if sha(name)==digest:protected[name]=digest;continue
            assert name in allowed,name
            path=Path(name);relative=path.relative_to(ROOT)
            historical=subprocess.check_output(['git','show',a.baseline_ref+':'+relative.as_posix()],cwd=ROOT)
            import hashlib
            assert hashlib.sha256(historical).hexdigest()==digest,name
            snapshot=out/'baseline source'/relative;snapshot.parent.mkdir(parents=True,exist_ok=True);snapshot.write_bytes(historical)
            protected[str(snapshot)]=digest;delta[name]=dict(before=digest,after=sha(path),snapshot=str(snapshot))
    for group in ('inputs','artifacts'):
        for name,digest in ip[group].items():assert sha(name)==digest,name;protected[name]=digest
    selected=subprocess.check_output(['git','ls-files','core/src','core/include','core/test','core/CMakeLists.txt','engine/ip',
        'engine/periph','engine/signal','engine/core','engine/cpu/include','engine/chips','extension/src','extension/tsconfig.json',
        'extension/tsconfig.test.json','extension/tsconfig.webview.json'],cwd=ROOT,text=True).splitlines()
    selected+=['engine/integration/qemu-static/test_sam3x_uart_monitor.py','engine/integration/qemu-static/test_service_api.py',
        'extension/test/e2e/checked-sam3x-browser.cjs','extension/src/mcu/mcuSerialMonitor.test.ts']
    inputs={str(ROOT/name):sha(ROOT/name) for name in selected}
    for name in selected:
        path=ROOT/name;target=out/'source'/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(path.read_bytes())
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    msvc=vc_environment();msvc['PATH']=env['PATH']+';'+msvc['PATH'];cc=shutil.which('cl',path=msvc['PATH']);inputs[cc]=sha(cc)
    node=Path('C:/Program Files/nodejs/node.exe');tsc=ROOT/'extension/node_modules/typescript/bin/tsc';inputs[str(node)]=sha(node);inputs[str(tsc)]=sha(tsc)

    def run(name,command,current=None,timeout=600):
        command=list(map(str,command));current=current or env;start=time.monotonic()
        r=subprocess.run(command,cwd=ROOT,env=current,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
        log=out/(name+'.log');log.write_bytes(r.stdout)
        commands.append(dict(name=name,command=command,returncode=r.returncode,seconds=time.monotonic()-start,log=log.name,logSha256=sha(log),
            environment={k:v for k,v in current.items() if k.startswith(('LQEMU_','LASECSIMUL_LQEMU_'))}))
        save(out/'commands.json',commands);assert not r.returncode,(name,r.stdout[-12000:].decode(errors='replace'))
        return r.stdout.decode(errors='replace')

    targets=['checked_sam3x_uart_profile_test','checked_sam3x_arduino_uart_test','checked_sam3x_ipc_test','checked_sam3x_arduino_adc_corpus_test']
    original=Path(baseline['build'])
    if a.build_base:
        previous=json.loads(a.build_base.read_text(encoding='utf-8'));original=Path(previous['build'])
        protected[str(a.build_base.resolve())]=sha(a.build_base)
        for group in ('artifacts','protected'):
            for name,digest in previous[group].items():assert sha(name)==digest,name;protected[name]=digest
        for name,digest in previous['inputs'].items():
            if sha(name)!=digest:
                assert name in allowed or Path(name).resolve()==Path(__file__).resolve() or Path(name).is_relative_to(ROOT/'extension/src') or Path(name)==ROOT/'extension/test/e2e/checked-sam3x-browser.cjs',name
                snapshot=a.build_base.parent/'source'/Path(name).relative_to(ROOT);assert sha(snapshot)==digest,name
                protected[str(snapshot)]=digest
                phase_delta[name]=dict(before=digest,after=sha(name),snapshot=str(snapshot))
    for path in original.rglob('*.obj'):protected[str(path)]=sha(path)
    for name in ('CMakeCache.txt','build.ninja','lqemu_checked_host.lib'):protected[str(original/name)]=sha(original/name)
    build=out/'build';shutil.copytree(original,build,copy_function=shutil.copy2)
    (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));(build/'CMakeCache.txt').write_bytes(b'')
    run('configure',['cmake','-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cc,
        '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),'-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
        '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)],msvc)
    run('build',['cmake','--build',build,'--target','checked_mcu_campaign','--parallel','2'],msvc)
    for target in targets:artifacts[str(build/(target+'.exe'))]=sha(build/(target+'.exe'))
    artifacts[str(build/'lqemu_checked_host.lib')]=sha(build/'lqemu_checked_host.lib')
    ts=out/'ts';run('typescript',[node,tsc,'-p',ROOT/'extension/tsconfig.test.json','--outDir',ts,'--pretty','false'])
    web=out/'web';run('webview',[node,tsc,'-p',ROOT/'extension/tsconfig.webview.json','--outDir',web,'--pretty','false'])
    for folder in (ts,web):
        for path in folder.rglob('*.js'):artifacts[str(path)]=sha(path)
    save(out/'build-phase.json',dict(inputs=inputs,protected=protected,artifacts=artifacts,build=str(build),ts=str(ts),web=str(web),sourceDelta=delta,phaseDelta=phase_delta))
    descriptor=Path(baseline['descriptor']);provider=Path(baseline['provider']);firmware=baseline['firmware']
    previous={c['name']:c for c in baseline['commands']}
    assert 'monitor=completed-only' in run('profile',[build/'checked_sam3x_uart_profile_test.exe',descriptor,previous['adc-profile']['command'][1]])
    for script in ('mcu/checkedMcuInsertion.test.js','project/checkedMcuProject.test.js','mcu/checkedMcuFirmware.test.js','mcu/mcuSerialMonitor.test.js'):
        run('unit-'+Path(script).stem,[node,ts/'src'/script]);runs.append(dict(name='unit-'+Path(script).stem,kind='unit',epochs=0,passed=True))
    for factor in (('0',) if a.smoke else ('1','1.5','2','2.5','3','0','switch')):
        for idle in (('1',) if a.smoke else ('0','1')):
            name='editor-'+factor+'-idle'+idle;state=out/(name+'-state.json');messages=out/(name+'-messages.json')
            current=dict(env,LQEMU_SAM_REAL_HOST=str(build/'checked_sam3x_ipc_test.exe'),LQEMU_SAM_REAL_PROVIDER=str(provider),
                LQEMU_SAM_REAL_DESCRIPTOR=str(descriptor),LQEMU_SAM_REAL_FIRMWARE=firmware,LQEMU_SAM_EDITOR_RATE=factor,LQEMU_SAM_EDITOR_UART='1',
                LQEMU_SAM_EDITOR_STATE_OUT=str(state),LQEMU_SAM_MONITOR_MESSAGES_OUT=str(messages),LASECSIMUL_LQEMU_IDLE_HORIZON=idle)
            text=run(name,[node,ts/'src/mcu/checkedSam3xEditor.realCore.test.js'],current)
            assert 'SAM EDITOR UART monitor=80/80 epochs=2 canWrite=false injection=refused overflow=0 runtime-capabilities=fresh descriptor-changes=refused' in text
            artifacts[str(state)]=sha(state);artifacts[str(messages)]=sha(messages);runs.append(dict(name=name,kind='editor',factor=factor,idle=idle,epochs=2,passed=True))
    if not a.smoke:
        browser_out=out/'browser'
        text=run('browser',[node,ROOT/'extension/test/e2e/checked-sam3x-browser.cjs',ts,web,out/'editor-0-idle1-state.json',browser_out,out/'editor-0-idle1-messages.json'])
        assert 'CHECKED BROWSER passed=1 pins=103' in text
        browser=json.loads((browser_out/'report.json').read_text(encoding='utf-8'));assert browser['passed'] and browser['uartMonitor']
        for group in ('inputs','artifacts'):
            for name,digest in browser[group].items():assert sha(name)==digest,name;artifacts[name]=digest
        artifacts[str(browser_out/'report.json')]=sha(browser_out/'report.json');runs.append(dict(name='browser',kind='browser',epochs=0,passed=True))
        assert a.editor_reference,'full campaign requires an accepted editor reference'
        reference=json.loads(a.editor_reference.read_text(encoding='utf-8'));assert reference['passed'] and not reference['smoke']
        protected[str(a.editor_reference.resolve())]=sha(a.editor_reference)
        known={name:digest for group in ('inputs','protected','artifacts','tools') for name,digest in reference.get(group,{}).items()}
        for label,old_name in (('sam-adc','ui-0-idle1'),('avr328','control-avr328'),('avr32u4','control-avr32u4')):
            old=next(c for c in reference['commands'] if c['name']==old_name);current=dict(env);current.update(old['environment'])
            for key,value in list(current.items()):
                if key.startswith('LQEMU_') and key.endswith('_HOST'):current[key]=str(build/'checked_sam3x_ipc_test.exe')
                elif key.startswith('LQEMU_') and key.endswith('_STATE_OUT'):current[key]=str(out/('legacy-'+label+'-state.json'))
                elif key.startswith('LQEMU_') and key.endswith(('_PROVIDER','_FIRMWARE','_DESCRIPTOR')):
                    assert value in known and sha(value)==known[value],value;protected[value]=known[value]
            text=run('legacy-'+label,[node,ts/'src/mcu'/Path(old['command'][1]).name],current)
            assert 'epochs=2' in text and 'shutdown=clean' in text
            runs.append(dict(name='legacy-'+label,kind='legacy',epochs=2,passed=True))
    for case in baseline['runs']:
        if case['kind']=='uart' and case['factor']=='0' and case['idle']=='1':pass
        elif case['kind']=='regression' and ('native-0-' in case['name']) and case['name'].endswith('idle1'):pass
        elif case['kind']=='negative':pass
        else:continue
        if a.smoke and case['kind']!='uart':continue
        if a.smoke and any(r['kind']=='native' for r in runs):break
        old=previous[case['name']];name='replay-'+case['name'];command=list(old['command']);command[0]=str(build/Path(command[0]).name)
        current=dict(env);current.update(old['environment']);text=run(name,command,current)
        old_log=a.baseline.parent/old['log'];assert sha(old_log)==old['logSha256'];protected[str(old_log)]=sha(old_log)
        trace=lambda body:[s for s in body.splitlines() if s.startswith(('UART TRACE ','UART STATE ','ARDUINO TRACE ','ARDUINO STATE '))]
        assert trace(text)==trace(old_log.read_text(encoding='utf-8')),name
        if case['kind'] in ('uart','negative'):assert text.count('duplicates=0 dropped=0')==case['epochs']
        runs.append(dict(name=name,kind='native',epochs=case['epochs'],traceEqual=True,passed=True))
    for group in (inputs,protected,artifacts):
        for name,digest in group.items():assert sha(name)==digest,name
    save(out/'report.json',dict(passed=True,smoke=a.smoke,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,runs=runs,
        sourceDelta=delta,phaseDelta=phase_delta,build=str(build),ts=str(ts),web=str(web),provider=str(provider),providerSha256=sha(provider),
        nativeRebuiltHere=False,compilerJobs=2,testsSequential=True,fullDueBoardAccepted=False,fullAuditComplete=False,receiveInjectionAccepted=False))
    print(json.dumps(dict(passed=True,smoke=a.smoke,processes=len(runs)+1,epochs=sum(r['epochs'] for r in runs),output=str(out))))


if __name__=='__main__':main()
