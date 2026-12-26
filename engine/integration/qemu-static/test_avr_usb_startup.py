"""Disconnected Leonardo USB startup through original Arduino and real Core.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import uuid
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('reference','framework','output'):p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--smoke',action='store_true');p.add_argument('--cache-root',type=Path);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    prior=json.loads(a.reference.read_text(encoding='utf-8'));framework=json.loads(a.framework.read_text(encoding='utf-8'))
    assert prior['passed'] and framework['compiled'] and not framework['sdkPatched'] and not framework['libraryEntry']
    protected={str(a.reference.resolve()):sha(a.reference),str(a.framework.resolve()):sha(a.framework)}
    for f,h in framework['artifacts'].items():assert sha(f)==h,f;protected[f]=h
    for f,h in framework['upstream'].items():assert sha(f)==h,f;protected[f]=h
    names=subprocess.check_output(['git','ls-files','core','engine','project/schema/block-library'],cwd=ROOT,text=True).splitlines()
    names += ['engine/cpu/avr/usb.c','engine/cpu/avr/usb.h','engine/tests/avr_usb_test.c','engine/tests/avr_io_skip_test.c',
              'core/test/core/mcu/CheckedAvrUsbContractTest.cpp',Path(__file__).relative_to(ROOT).as_posix()]
    inputs={str(ROOT/n):sha(ROOT/n) for n in sorted(set(names)) if (ROOT/n).is_file()}
    for f in inputs:
        relative=Path(f).relative_to(ROOT);copy=out/'source'/relative;copy.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(f,copy)
    env=dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    for k in list(env):
        if k.startswith(('LQEMU_','LASECSIMUL_')):env.pop(k)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    commands,artifacts,runs,builds,providers,descriptors=[],{},[],{},{},{}
    def run(name,cmd,current=env,expected=0,timeout=180):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=ROOT,env=current,stdout=stream,stderr=subprocess.STDOUT,timeout=timeout)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        artifacts[str(log)]=sha(log)
        assert r.returncode==expected,(name,log.read_text(errors='replace')[-3000:])
        return log.read_text(encoding='utf-8',errors='replace')
    for model in ('atmega328p','atmega32u4'):
        f=out/(model+'.lqchip');run('descriptor-'+model,[sys.executable,'-B',ROOT/'engine/tools/compile_chip.py',ROOT/('engine/chips/'+model+'-16mhz-cpu.xml'),'--format',3,'--output',f]);descriptors[model]=f;artifacts[str(f)]=sha(f)
    targets=['checked_avr_usb_contract_test','checked_avr_arduino_digital_test','checked_avr_gpio_test',
             'checked_avr_timer_test','checked_avr_timer1_contract_test','checked_avr_timer3_contract_test','checked_avr_timer4_contract_test',
             'checked_avr_adc32u4_contract_test','checked_avr_usart_contract_test','checked_avr_usart_test','checked_avr_adc_contract_test','checked_avr_timer2_contract_test']
    for compiler in ('gcc','msvc'):
        current=env if compiler=='gcc' else vc_environment()
        if compiler=='msvc':
            current['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+current['PATH'];current['VSLANG']='1033'
        current['LASECSIMUL_LQEMU_CLOCK']='rational'
        cc=shutil.which('gcc' if compiler=='gcc' else 'cl',path=current['PATH']);assert cc;inputs[cc]=sha(cc)
        direct=out/(compiler+'-model');direct.mkdir();exe=direct/'usb-test.exe'
        args=['-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-I'+str(ROOT/'engine/cpu/avr'),ROOT/'engine/cpu/avr/usb.c',ROOT/'engine/tests/avr_usb_test.c','-o',exe] if compiler=='gcc' else [
            '/nologo','/std:c11','/O2','/W4','/WX','/D_CRT_SECURE_NO_WARNINGS','/I'+str(ROOT/'engine/cpu/avr'),ROOT/'engine/cpu/avr/usb.c',ROOT/'engine/tests/avr_usb_test.c','/Fo'+str(direct)+'\\','/Fe'+str(exe)]
        run(compiler+'-model-build',[cc,*args],current);body=run(compiler+'-model',[exe],current);assert 'nominalLockCycles=80000' in body;artifacts[str(exe)]=sha(exe)
        provider=Path(prior['builds'][compiler]['engine'])/'lqemu-cpu-avr.dll'
        expected=prior['artifacts'].get(str(provider),prior['protected'].get(str(provider)));assert expected and sha(provider)==expected
        protected[str(provider)]=sha(provider)
        engine=out/(compiler+'-engine');core=out/(compiler+'-core')
        if a.cache_root:
            for kind,target in (('engine',engine),('core',core)):
                cache=a.cache_root/(compiler+'-'+kind)
                if not cache.is_dir():continue
                for f in cache.rglob('*'):
                    if f.is_file():protected[str(f)]=sha(f)
                shutil.copytree(cache,target,copy_function=shutil.copy2)
                cfg=target/'CMakeCache.txt'
                if cfg.exists():cfg.rename(target/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));cfg.write_bytes(b'')
        ecmd=next(r['command'].copy() for r in prior['commands'] if r['name']==compiler+'-engine-configure');ecmd[ecmd.index('-B')+1]=str(engine)
        run(compiler+'-engine-configure',ecmd,current,timeout=300)
        run(compiler+'-engine-build',['cmake','--build',engine,'--parallel',1],current,timeout=1800)
        body=run(compiler+'-engine-tests',['ctest','--test-dir',engine,'--output-on-failure','-j','1'],current,timeout=600);assert '100% tests passed' in body
        providers[compiler]=engine/'lqemu-cpu-avr.dll';artifacts[str(providers[compiler])]=sha(providers[compiler])
        ccmd=next(r['command'].copy() for r in prior['commands'] if r['name']==compiler+'-core-configure');ccmd[ccmd.index('-B')+1]=str(core)
        ccmd=[('-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)) if v.startswith('-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS=') else v for v in ccmd]
        ccmd += ['-DFETCHCONTENT_FULLY_DISCONNECTED=ON','-DFETCHCONTENT_UPDATES_DISCONNECTED=ON']
        run(compiler+'-core-configure',ccmd,current,timeout=300)
        run(compiler+'-core-build',['cmake','--build',core,'--target','checked_mcu_campaign','--parallel','1'],current,timeout=1800)
        objects={str(f):sha(f) for f in core.rglob('*.obj')};artifacts.update(objects)
        for f in core.glob('*.exe'):artifacts[str(f)]=sha(f)
        for f in (core/'compile_commands.json',core/('liblqemu_checked_host.a' if compiler=='gcc' else 'lqemu_checked_host.lib')):artifacts[str(f)]=sha(f)
        builds[compiler]=dict(core=str(core),engine=str(engine),objects=objects,compiler=cc);save(out/'builds.json',builds)
    def check(name,kind,cmd,epochs=2,expected=0):
        body=run(name,cmd,expected=expected,timeout=180)
        if not expected and epochs:assert 'epochs='+str(epochs) in body
        found=re.search(r'epochs=(\d+)',body)
        runs.append(dict(name=name,kind=kind,epochs=int(found[1]) if found else None,expectedFailure=bool(expected)));save(out/'runs.json',runs);return body
    rates=('0',) if a.smoke else ('1','1.5','2','2.5','3','0','switch')
    origins=(0,) if a.smoke else (0,1000000000003)
    for compiler,build in builds.items():
        core=Path(build['core'])
        for native,provider in providers.items():
            for model in ('atmega328p','atmega32u4'):
                f=framework['firmwares'][model];args=[provider,descriptors[model],f['elf']]
                check(compiler+'-'+native+'-'+model+'-usb-contract','usb-contract',[core/'checked_avr_usb_contract_test.exe',*args],epochs=2 if model=='atmega32u4' else 0)
            f=framework['firmwares']['atmega32u4'];s=f['symbols'];args=[provider,descriptors['atmega32u4'],f['elf']]
            for rate in rates:
                for origin in origins:
                    check(compiler+'-'+native+'-startup-'+rate+'-'+str(origin),'original-framework',
                        [core/'checked_avr_arduino_digital_test.exe',*args,rate,origin,s['avr_digital_input_pin'],s['avr_digital_output_pin'],s['avr_digital_results'],'usb-startup'])
            if native==compiler:
                for control in ('wrong-output','disconnected'):
                    body=check(compiler+'-startup-'+control,'negative-circuit',
                        [core/'checked_avr_arduino_digital_test.exe',*args,'0',0,s['avr_digital_input_pin'],s['avr_digital_output_pin'],s['avr_digital_results'],'usb-startup-'+control],epochs=None,expected=1)
                    assert 'line ' in body and ('ram[' in body or 'nodeVoltageOfPin' in body)
        # Re-run each changed register-count contract on the matching provider.
        for target in ('checked_avr_timer_test','checked_avr_timer1_contract_test','checked_avr_timer3_contract_test','checked_avr_timer4_contract_test','checked_avr_adc32u4_contract_test','checked_avr_usart_contract_test'):
            row=next(r for r in prior['commands'] if Path(r['command'][0]).name.lower()==target+'.exe' and len(r['command'])>=4 and
                'atmega32u4' in str(r['command'][2]) and Path(r['command'][1]).resolve()==(Path(prior['builds'][compiler]['engine'])/'lqemu-cpu-avr.dll').resolve())
            cmd=row['command'].copy();cmd[0]=str(core/(target+'.exe'));cmd[1]=str(providers[compiler]);cmd[2]=str(descriptors['atmega32u4'])
            protected[cmd[3]]=sha(cmd[3]);check(compiler+'-'+target,'peripheral-regression',cmd,epochs=None)
    for group in (inputs,protected,artifacts):
        for f,h in group.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,runs=runs,builds=builds,
        frameworkStartupAccepted=True,framework=framework['firmwares'],sdkCommit=framework['sdkCommit'],sdkPatched=False,usbHostConnected=False,
        usbEnumerationAccepted=False,pllTimingPhysical=False,nominalPllLockCycles=80000,compilerJobs=1,fullRegressionMatrix=False,smoke=a.smoke,
        developmentCacheUsed=bool(a.cache_root),
        fullAuditComplete=False))
    print(json.dumps(dict(passed=True,runs=len(runs),frameworkStartupAccepted=True,usbHostConnected=False)))


if __name__=='__main__':main()
