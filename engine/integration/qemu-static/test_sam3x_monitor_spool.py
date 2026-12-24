"""Validate disk-backed SAM monitor queues without changing virtual clock data.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
import uuid
import zipfile
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('baseline-manifest','queue-contract','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--smoke',action='store_true');p.add_argument('--build-base',type=Path)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    manifest=json.loads(a.baseline_manifest.read_text(encoding='utf-8'));baseline_path=Path(manifest['reports']['campaign']['path'])
    assert sha(baseline_path)==manifest['reports']['campaign']['sha256']
    baseline=json.loads(baseline_path.read_text(encoding='utf-8'));contract=json.loads(a.queue_contract.read_text(encoding='utf-8'))
    assert manifest['passed'] and baseline['passed'] and not baseline['smoke'] and len(baseline['runs'])==32 and contract['passed']
    archive=a.baseline_manifest.parent/manifest['archive'];assert sha(archive)==manifest['archiveSha256']
    protected={str(a.baseline_manifest.resolve()):sha(a.baseline_manifest),str(baseline_path):sha(baseline_path),str(archive):sha(archive),
        str(a.queue_contract.resolve()):sha(a.queue_contract)}
    allowed={str(ROOT/name) for name in ('core/CMakeLists.txt','core/include/lasecsimul/QemuModule.hpp','core/src/mcu/McuComponent.cpp',
        'core/src/mcu/lqemu/CheckedSam3xAdapter.cpp','core/test/core/mcu/CheckedSam3xUartProfileTest.cpp')}
    delta={};phase_delta={};commands=[];artifacts={};runs=[]
    with zipfile.ZipFile(archive) as z:
        for group in ('inputs','protected','artifacts'):
            for name,digest in baseline.get(group,{}).items():
                if sha(name)==digest:protected[name]=digest;continue
                formatting=name==manifest['sourceFormatting']['source'] and digest==manifest['sourceFormatting']['beforeSha256'] and sha(name)==manifest['sourceFormatting']['afterSha256']
                assert name in allowed or formatting,name
                entry='history/source-format/state-before.ts' if formatting else 'source/'+Path(name).relative_to(ROOT).as_posix()
                body=z.read(entry);assert hashlib.sha256(body).hexdigest()==digest
                snapshot=out/'baseline source'/Path(name).relative_to(ROOT);snapshot.parent.mkdir(parents=True,exist_ok=True);snapshot.write_bytes(body)
                protected[str(snapshot)]=digest;delta[name]=dict(before=digest,after=sha(name),snapshot=str(snapshot),formatOnly=formatting)
    for group in ('inputs','artifacts'):
        for name,digest in contract[group].items():assert sha(name)==digest,name;protected[name]=digest
    selected=subprocess.check_output(['git','ls-files','core/src','core/include','core/test','core/CMakeLists.txt','engine/ip',
        'engine/periph','engine/core','engine/signal','engine/chips','engine/cpu/include','extension/src','extension/test/e2e/checked-sam3x-browser.cjs'],cwd=ROOT,text=True).splitlines()
    selected+=['core/include/lasecsimul/MonitorByteQueue.hpp','core/src/mcu/MonitorByteQueue.cpp',
        'core/test/core/mcu/MonitorByteQueueTest.cpp','core/test/core/mcu/CheckedMonitorStorageTest.cpp',
        'engine/integration/qemu-static/test_sam3x_monitor_spool.py','engine/integration/qemu-static/test_service_api.py']
    inputs={str(ROOT/name):sha(ROOT/name) for name in set(selected)}
    for name in set(selected):
        source=ROOT/name;copy=out/'source'/name;copy.parent.mkdir(parents=True,exist_ok=True);copy.write_bytes(source.read_bytes())
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    msvc=vc_environment();msvc['PATH']=env['PATH']+';'+msvc['PATH'];cc=shutil.which('cl',path=msvc['PATH']);inputs[cc]=sha(cc)
    node=Path('C:/Program Files/nodejs/node.exe');inputs[str(node)]=sha(node)

    def run(name,command,current=None,timeout=900):
        command=list(map(str,command));current=current or env;start=time.monotonic()
        r=subprocess.run(command,cwd=ROOT,env=current,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
        log=out/(name+'.log');log.write_bytes(r.stdout)
        commands.append(dict(name=name,command=command,returncode=r.returncode,seconds=time.monotonic()-start,log=log.name,logSha256=sha(log),
            environment={k:v for k,v in current.items() if k.startswith(('LQEMU_','LASECSIMUL_LQEMU_'))}))
        save(out/'commands.json',commands);assert not r.returncode,(name,r.stdout[-15000:].decode(errors='replace'))
        return r.stdout.decode(errors='replace')

    targets=['checked_monitor_storage_test','monitor_byte_queue_test','checked_sam3x_uart_profile_test',
        'checked_sam3x_arduino_uart_test','checked_sam3x_arduino_adc_corpus_test','checked_sam3x_ipc_test','mcu_usart_monitor_test']
    original=Path(baseline['build'])
    if a.build_base:
        phase=json.loads(a.build_base.read_text(encoding='utf-8'));original=Path(phase['build']);protected[str(a.build_base.resolve())]=sha(a.build_base)
        for group in ('protected','artifacts'):
            for name,digest in phase[group].items():assert sha(name)==digest,name;protected[name]=digest
        for name,digest in phase['inputs'].items():
            if sha(name)==digest:continue
            assert name in allowed or Path(name).resolve()==Path(__file__).resolve() or Path(name).name in ('CheckedMonitorStorageTest.cpp','MonitorByteQueue.cpp','MonitorByteQueue.hpp'),name
            snapshot=a.build_base.parent/'source'/Path(name).relative_to(ROOT);assert sha(snapshot)==digest,name
            protected[str(snapshot)]=digest;phase_delta[name]=dict(before=digest,after=sha(name),snapshot=str(snapshot))
    for path in original.rglob('*.obj'):protected[str(path)]=sha(path)
    for name in ('CMakeCache.txt','build.ninja','lqemu_checked_host.lib'):protected[str(original/name)]=sha(original/name)
    build=out/'build';shutil.copytree(original,build,copy_function=shutil.copy2)
    (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));(build/'CMakeCache.txt').write_bytes(b'')
    run('configure',['cmake','-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cc,
        '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),'-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
        '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)],msvc)
    run('build',['cmake','--build',build,'--target','checked_mcu_campaign','--parallel','2'],msvc)
    for name in targets:artifacts[str(build/(name+'.exe'))]=sha(build/(name+'.exe'))
    artifacts[str(build/'lqemu_checked_host.lib')]=sha(build/'lqemu_checked_host.lib')
    ts=Path(baseline['ts']);web=Path(baseline['web'])
    # No TS/Webview source changes. Reuse their exact validated executables,
    # including the earlier explicit CRLF->LF/no-JS-change proof.
    save(out/'build-phase.json',dict(inputs=inputs,protected=protected,artifacts=artifacts,build=str(build),sourceDelta=delta,phaseDelta=phase_delta))
    old={c['name']:c for c in baseline['commands']}
    assert 'read-failure=prefix-rolled-back' in run('core-storage',[build/'checked_monitor_storage_test.exe'])
    assert 'long=17000000' in run('cmake-queue',[build/'monitor_byte_queue_test.exe'])
    profile=list(old['profile']['command']);profile[0]=str(build/'checked_sam3x_uart_profile_test.exe')
    assert 'spoolTX=65537 spoolRX=16385 dropped=0 storage-failure=staged' in run('sam-profile',profile)
    plugin=ROOT/'mcu-adapters/espressif-esp32/build/win-x64/adapter.dll';protected[str(plugin)]=sha(plugin)
    text=run('legacy-monitor',[build/'mcu_usart_monitor_test.exe']);assert 'PULADO' not in text and text.count('OK:')>=10
    for case in baseline['runs']:
        if case['kind'] not in ('editor','legacy','native'):continue
        if a.smoke and case['name']!='editor-0-idle1':continue
        command=list(old[case['name']]['command']);current=dict(env);current.update(old[case['name']]['environment']);name='replay-'+case['name']
        if case['kind'] in ('editor','legacy'):
            for key,value in list(current.items()):
                if key.startswith('LQEMU_') and key.endswith('_HOST'):current[key]=str(build/'checked_sam3x_ipc_test.exe')
                elif key.startswith('LQEMU_') and key.endswith(('_STATE_OUT','_MESSAGES_OUT')):current[key]=str(out/(name+('-messages.json' if key.endswith('_MESSAGES_OUT') else '-state.json')))
        else:command[0]=str(build/Path(command[0]).name)
        text=run(name,command,current)
        if case['kind']=='editor':assert 'SAM EDITOR UART monitor=80/80' in text
        if case['kind']=='native':
            old_log=baseline_path.parent/old[case['name']]['log'];assert sha(old_log)==old[case['name']]['logSha256'];protected[str(old_log)]=sha(old_log)
            trace=lambda body:[s for s in body.splitlines() if s.startswith(('UART TRACE ','UART STATE ','ARDUINO TRACE ','ARDUINO STATE '))]
            assert trace(text)==trace(old_log.read_text(encoding='utf-8')),name
        for key,value in current.items():
            if key.startswith('LQEMU_') and key.endswith(('_STATE_OUT','_MESSAGES_OUT')) and Path(value).is_file():artifacts[value]=sha(value)
        runs.append(dict(name=name,kind=case['kind'],epochs=case['epochs'],passed=True,traceEqual=case['kind']=='native'))
    if not a.smoke:
        text=run('browser',[node,ROOT/'extension/test/e2e/checked-sam3x-browser.cjs',ts,web,
            out/'replay-editor-0-idle1-state.json',out/'browser',out/'replay-editor-0-idle1-messages.json'])
        assert 'CHECKED BROWSER passed=1 pins=103' in text
        browser=json.loads((out/'browser/report.json').read_text(encoding='utf-8'));assert browser['passed'] and browser['uartMonitor']
        artifacts[str(out/'browser/report.json')]=sha(out/'browser/report.json')
        for name,digest in browser['artifacts'].items():assert sha(name)==digest;artifacts[name]=digest
    for group in (inputs,protected,artifacts):
        for name,digest in group.items():assert sha(name)==digest,name
    save(out/'report.json',dict(passed=True,smoke=a.smoke,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,runs=runs,
        build=str(build),ts=str(ts),web=str(web),sourceDelta=delta,phaseDelta=phase_delta,
        processes=len(runs)+4+(not a.smoke),epochs=sum(r['epochs'] for r in runs),compilerJobs=2,testsSequential=True,
        corePayloadBytesPerDirection=32768,powerLossDurability=False,fullLosslessEndToEnd=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,smoke=a.smoke,processes=len(runs)+4+(not a.smoke),epochs=sum(r['epochs'] for r in runs),output=str(out))))


if __name__=='__main__':main()
