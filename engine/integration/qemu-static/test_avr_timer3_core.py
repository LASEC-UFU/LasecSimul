"""Build Core AVR clients through fresh CMake graphs and replay Timer1/3 circuits.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import uuid
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('engine','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--build-base',type=Path,help='Copy a partial build from this campaign after verified test/runner-only corrections')
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={};protected={};artifacts={};commands=[];runs=[];executables={};builds={};gates={};cached={}
    def load(path,digest=None):
        path=Path(path).resolve();h=sha(path)
        if digest:assert h==digest,path
        protected[str(path)]=h;return json.loads(path.read_text(encoding='utf-8'))
    def bind(report,path):
        path=Path(path).resolve()
        index={Path(f).resolve():h for group in ('inputs','tools','protected','artifacts','external') for f,h in report.get(group,{}).items()}
        assert path in index and sha(path)==index[path],path;protected[str(path)]=index[path];return path
    engine=load(a.engine);assert engine['passed'] and engine['checkedExperiment']
    manifest=load(ROOT/'docs/auditoria/execucao/r07-avr-timer1-core/manifesto.json');assert manifest['passed']
    previous={k:load(v['path'],v['sha256']) for k,v in manifest['reports'].items() if k in ('core','engine','analysis')}
    sdk_package=load(ROOT/'docs/auditoria/execucao/r07-avr-arduino-digital/manifesto.json')
    framework=load(sdk_package['reports']['framework']['path'],sdk_package['reports']['framework']['sha256'])
    assert framework['compiled'] and not framework['sdkPatched'] and not framework['libraryEntry'] and not framework['frameworkStartupAccepted']
    providers={};provider_map={}
    for c in ('gcc','msvc'):
        library=Path(engine['builds'][c]['path'])/'engine/lqemu-cpu-avr.dll';providers[c]=bind(engine,library)
        old=Path(previous['engine']['builds'][c]['path'])/'engine/lqemu-cpu-avr.dll';provider_map[old.resolve()]=providers[c]
    names=subprocess.check_output(['git','ls-files','core/src','core/include','core/test','core/cmake','core/CMakeLists.txt',
        'engine/core','engine/cpu/include','engine/cpu/avr','engine/ip','engine/periph','engine/signal','engine/chips','project/schema/block-library'],cwd=ROOT,text=True).splitlines()
    names += ['core/test/core/mcu/CheckedAvrTimer3ContractTest.cpp','engine/tests/fixtures/avr_timer3_core.S',
        'engine/tests/avr_arduino_probe.c','engine/integration/qemu-static/test_service_api.py',
        'engine/integration/qemu-static/test_avr_timer3_core.py']
    for name in sorted(set(names)):
        f=ROOT/name;inputs[str(f)]=sha(f);snapshot=out/'source'/name;snapshot.parent.mkdir(parents=True,exist_ok=True);snapshot.write_bytes(f.read_bytes())
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    prefix='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'
    env['PATH']=prefix+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,cmd,current=None,expected=0,timeout=180):
        current=current or env;cmd=list(map(str,cmd));cmd[0]=shutil.which(cmd[0],path=current['PATH']) or cmd[0]
        log=out/(name+'.log')
        if name in cached:
            origin,prior=cached[name]
            def signature(args):
                return [('file',sha(v)) if Path(v).is_file() else ('argument',v) for v in args]
            if prior['returncode']==expected and signature(prior['command'])==signature(cmd):
                source=origin/prior['log'];assert sha(source)==prior['logSha256'];protected[str(source)]=sha(source)
                for v in prior['command']:
                    if Path(v).is_file():protected[v]=sha(v)
                shutil.copy2(source,log);commands.append(dict(prior,reusedExecution=True,origin=str(origin),requestedCommand=cmd,argumentDigests=signature(cmd)))
                save(out/'commands.json',commands);return log.read_text(encoding='utf-8',errors='replace')
        with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=current,stdout=file,stderr=subprocess.STDOUT,timeout=timeout)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);assert r.returncode==expected,(name,log.read_text(errors='replace')[-6000:]);return log.read_text(encoding='utf-8',errors='replace')
    firmware={}
    for mode in (0,1,4):
        elf=out/('atmega32u4-timer3-'+str(mode)+'.elf')
        run('firmware-'+str(mode),['avr-gcc','-mmcu=atmega32u4','-nostdlib','-Wl,-e,entry','-Wl,-Ttext=0',
            '-DTIMER3_MODE='+str(mode),ROOT/'engine/tests/fixtures/avr_timer3_core.S','-o',elf])
        run('own-listing-'+str(mode),['avr-objdump','-d',elf]);artifacts[str(elf)]=sha(elf);firmware[mode]=elf
    targets=dict(timer1='checked_avr_timer1_test',contract='checked_avr_timer1_contract_test',timer3contract='checked_avr_timer3_contract_test',
        timer0='checked_avr_timer_test',gpio='checked_avr_gpio_test',clock='checked_avr_clock_c_test',ctor='checked_avr_arduino_digital_test')
    phase=None
    if a.build_base:
        phase=a.build_base.resolve();old_commands=load(phase/'commands.json')
        if (phase/'runs.json').is_file():
            passed={r['name'] for r in load(phase/'runs.json') if r['passed']}
            cached={r['name']:(phase,r) for r in old_commands if r['name'] in passed and r['returncode']==r.get('expected',0)}
        for snapshot in (phase/'source').rglob('*'):
            if not snapshot.is_file():continue
            relative=snapshot.relative_to(phase/'source');protected[str(snapshot)]=sha(snapshot)
            if relative.as_posix()=='engine/integration/qemu-static/test_avr_timer3_core.py':continue
            if relative.as_posix()=='core/test/core/mcu/CheckedAvrTimer3ContractTest.cpp':
                previous_text=snapshot.read_text().replace('->QemuModule*','->lasecsimul::QemuModule*')
                insertion='    for(unsigned base:{0x80u,0x90u}){write(base+5,0,0);write(base+4,0,0);} // Suppress the first compare at zero.\n'
                anchor='    write(0x6f,2,0);write(0x71,2,0);write(0x81,10,7);write(0x91,10,7);'
                if insertion not in previous_text:previous_text=previous_text.replace(anchor,insertion+anchor)
                assert previous_text==(ROOT/relative).read_text();continue
            assert sha(ROOT/relative)==sha(snapshot),relative
    # Every Core graph starts empty. No old host archive/common objects or
    # adapter overlay participates. Compilers and tests remain sequential.
    for compiler in ('gcc','msvc'):
        current=vc_environment() if compiler=='msvc' else dict(env);current['PATH']=prefix+current['PATH']
        cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=current['PATH']);cxx=cc if compiler=='msvc' else shutil.which('g++',path=current['PATH'])
        for tool in (cc,cxx):inputs[tool]=sha(tool)
        directory=out/compiler;directory.mkdir();build=directory/'build';assert not build.exists()
        before={}
        if phase and (phase/compiler/'build').is_dir():
            original=phase/compiler/'build';before={f.relative_to(original).as_posix():sha(f) for f in original.rglob('*.obj')}
            for f,h in before.items():protected[str(original/f)]=h
            assert any(r['name']==compiler+'-configure' and not r['returncode'] for r in old_commands)
            shutil.copytree(original,build,copy_function=shutil.copy2)
            cache=build/'CMakeCache.txt';cache.rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));cache.write_bytes(b'')
        run(compiler+'-configure',['cmake','-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cxx,'-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
            '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),
            '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
            '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets.values())],current,timeout=300)
        run(compiler+'-build',['cmake','--build',build,'--target','checked_mcu_campaign','--parallel','2'],current,timeout=1800)
        objects={str(f):sha(f) for f in build.rglob('*.obj')};assert len(objects)>=80
        artifacts.update(objects);artifacts[str(build/'compile_commands.json')]=sha(build/'compile_commands.json')
        executables[compiler]={k:build/(v+'.exe') for k,v in targets.items()}
        for exe in executables[compiler].values():artifacts[str(exe)]=sha(exe)
        host=build/('liblqemu_checked_host.a' if compiler=='gcc' else 'lqemu_checked_host.lib');artifacts[str(host)]=sha(host)
        unchanged=sum(sha(build/f)==h for f,h in before.items())
        builds[compiler]=dict(path=str(build),fresh=not bool(before),objects=objects,hostArchive=str(host),commonObjectsReused=0,
            sameCampaignObjectsBefore=before,sameCampaignObjectsUnchanged=unchanged,partialBuildOrigin=str(phase) if before else None)
        save(directory/'build-state.json',builds[compiler])
        probe=directory/'probe.exe';sources=[ROOT/'engine/tests/avr_arduino_probe.c',*[ROOT/('engine/cpu/avr/'+n+'.c') for n in ('prototype','gpio','timer0','timer1')]]
        cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/D_CRT_SECURE_NO_WARNINGS','/I'+str(ROOT/'engine/cpu/avr'),*sources,'/Fo'+str(directory)+'/', '/Fe'+str(probe)] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+str(ROOT/'engine/cpu/avr'),*sources,'-o',probe]
        run(compiler+'-probe-build',cmd,current);artifacts[str(probe)]=sha(probe)
    old_commands={c['name']:c for c in previous['core']['commands']}
    analysis_commands={c['name']:c for c in previous['analysis']['commands']}
    def record(name,kind,body,epochs=0):
        if epochs:assert 'epochs=2' in body,name
        runs.append(dict(name=name,kind=kind,epochs=epochs,passed=True));save(out/'runs.json',runs)
    for compiler in ('gcc','msvc'):
        ex=executables[compiler]
        for row in previous['core']['runs']:
            if row['kind'] not in ('timer1','contract','ctor','clock') or not row['name'].startswith(compiler+'-'):continue
            cmd=list(old_commands[row['name']]['command']);cmd[0]=ex[row['kind']]
            cmd[1]=provider_map[Path(cmd[1]).resolve()]
            for file in cmd[2:4]:bind(previous['core'],file)
            name='regression-'+row['name'];body=run(name,cmd);record(name,row['kind'],body,row.get('epochs',0))
        for row in previous['analysis']['runs']:
            if not row['name'].startswith(compiler+'-'):continue
            cmd=list(analysis_commands[row['name']]['command']);cmd[0]=ex[row['kind']];cmd[1]=providers[compiler]
            for file in cmd[2:4]:bind(previous['analysis'],file)
            name='regression-'+row['name'];body=run(name,cmd);record(name,row['kind'],body,2)
        descriptor=Path(a.engine).resolve().parent/'atmega32u4-16mhz-cpu.lqchip'
        # The Engine report records the descriptor generation command but not
        # its output digest. Bind its bytes to the published Timer1 descriptor.
        reference=next(f for f in previous['core']['protected'] if Path(f).name==descriptor.name)
        expected=previous['core']['protected'][reference];assert sha(descriptor)==expected;protected[str(descriptor)]=expected
        name=compiler+'-timer3-contract';body=run(name,[ex['timer3contract'],providers[compiler],descriptor,firmware[4]])
        assert 'IRQ=threeSourcesIndependent' in body;record(name,'timer3contract',body)
        for mode,first_flag in ((0,152),(1,4104),(4,2360)):
            for provider_name,provider in providers.items():
                for rate in ('1','1.5','2','2.5','3','0','switch'):
                    for origin in (0,1000000000003):
                        name=compiler+'-timer3-mode'+str(mode)+'-'+provider_name+'-'+rate+'-'+str(origin)
                        body=run(name,[ex['timer1'],provider,descriptor,firmware[mode],rate,origin,mode,first_flag,3])
                        assert 'AVR Timer3/Core:' in body;record(name,'timer3',body,2)
        for model in ('atmega328p','atmega32u4'):
            f=framework['firmwares'][model];binary=bind(framework,f['binary']);s=f['symbols']
            name=compiler+'-'+model+'-framework-probe';body=run(name,[out/compiler/'probe.exe',binary,model,*[s['avr_digital_'+k] for k in ('input_pin','output_pin','results')]],expected=1)
            match=re.search(r'pc=(\d+) opcode=(0x[0-9a-f]+) status=(-?\d+) cycles=(\d+) ioAddress=(0x[0-9a-f]+) writes=(\d+) results=(\d+),(\d+)',body);assert match
            pc,opcode,status,cycles,address,writes,first,second=[int(v,0) for v in match.groups()]
            assert status<0 and not writes and [first,second]==[165,165]
            before=previous['analysis']['frameworkAfter'][model]
            if model=='atmega328p':assert pc==before['pc'] and address==before['ioAddress'] and cycles==before['cycles']
            else:assert cycles>before['cycles'] and address!=before['ioAddress']
            gate=dict(pc=pc,opcode=opcode,cycles=cycles,ioAddress=address)
            if model in gates:assert gates[model]==gate
            gates[model]=gate;record(name,'framework',body)
    counts={k:sum(r['kind']==k for r in runs) for k in ('timer1','contract','ctor','clock','gpio','timer0','timer3contract','timer3','framework')}
    assert counts==dict(timer1=136,contract=4,ctor=8,clock=60,gpio=4,timer0=16,timer3contract=2,timer3=168,framework=4),counts
    for tool in ('cmake','ninja','avr-gcc','avr-objdump'):
        f=shutil.which(tool,path=env['PATH']);assert f;inputs[f]=sha(f)
    avr=Path(shutil.which('avr-gcc',path=env['PATH']))
    for name in ('io.h','iom32u4.h','iom328p.h','sfr_defs.h','common.h','portpins.h'):
        f=avr.parent.parent/'avr/include/avr'/name;inputs[str(f)]=sha(f)
    for group in (inputs,protected,artifacts):
        for file,h in group.items():assert sha(file)==h,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,runs=runs,counts=counts,
        builds=builds,executables={c:{k:str(v) for k,v in e.items()} for c,e in executables.items()},frameworkBefore=previous['analysis']['frameworkAfter'],frameworkAfter=gates,
        originalFirmwareUnchanged=True,coreBuildFresh=not bool(phase),coreBuildOriginFresh=True,coreCommonObjectsReused=0,
        compilationResumed=bool(phase),compilationOrigin=str(phase) if phase else None,
        executionsReused=sum(bool(c.get('reusedExecution')) for c in commands),
        compilerJobs=2,testsSequential=True,
        frameworkStartupAccepted=False,physicalTimingCertified=False,performanceGainDemonstrated=False,fullAuditComplete=False))
    print('AVR Timer3/fresh Core passed: '+str(out))


if __name__=='__main__':main()
