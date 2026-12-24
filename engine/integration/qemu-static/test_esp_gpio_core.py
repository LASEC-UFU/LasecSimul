"""Exercise real ESP32 GPIO/IO_MUX, electrical IRQ and shared pins through native Core cohorts.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,re,shutil,subprocess,time,uuid
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment
def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('provider-manifest','cold-manifest','core-manifest','regression-manifest','toolchain','output','portable-manifest'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--warm-build',type=Path)
    a=p.parse_args();native=json.loads(a.provider_manifest.read_text());cold=json.loads(a.cold_manifest.read_text());base=json.loads(a.core_manifest.read_text());regression=json.loads(a.regression_manifest.read_text())
    portable=json.loads(a.portable_manifest.read_text());assert portable['passed']
    for group in ('inputs','specification'):
        for path,digest in portable[group].items():assert sha(path)==digest,path
    assert native['passed'] and cold['passed'] and base['passed'] and regression['passed']
    for group in ('inputs','protected','dependencyHashes','generated'):
        for path,digest in native[group].items():assert sha(path)==digest,path
    assert sha(native['provider'])==native['providerSha256']
    for group in ('inputs','artifacts'):
        for path,digest in cold[group].items():assert sha(path)==digest,path
    protected={**base['protected'],**base['artifacts'],**regression['protected'],**regression['artifacts'],**regression['external']}
    original=Path(base['build']).resolve()
    for path in original.rglob('*.obj'):protected[str(path)]=sha(path)
    for name in ('build.ninja','CMakeCache.txt','lqemu_checked_host.lib'):protected[str(original/name)]=sha(original/name)
    for path,digest in protected.items():assert sha(path)==digest,path
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);build=out/'build';source_build=a.warm_build.resolve() if a.warm_build else original
    if a.warm_build:
        assert source_build!=original and not (source_build.parent/'report.json').exists()
        for path in source_build.rglob('*.obj'):protected[str(path)]=sha(path)
    shutil.copytree(source_build,build,copy_function=shutil.copy2)
    (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));(build/'CMakeCache.txt').write_bytes(b'')
    before={str(path.relative_to(build)):sha(path) for path in (build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')}
    selected=subprocess.check_output(['git','ls-files','core/src','core/include','core/test','core/CMakeLists.txt','engine/core','engine/chips','engine/cpu/include'],cwd=ROOT,text=True).splitlines()
    paths=[ROOT/name for name in selected]+[ROOT/'core/test/core/mcu/CheckedXtensaInterruptTest.cpp',ROOT/'core/src/mcu/lqemu/CheckedEsp32InterruptAdapter.cpp',ROOT/'core/src/mcu/lqemu/CheckedEsp32InterruptAdapter.hpp',ROOT/'engine/ip/src/esp_irq.c',ROOT/'engine/ip/include/lqemu/esp_irq.h',ROOT/'engine/ip/src/esp_gpio.c',ROOT/'engine/ip/include/lqemu/esp_gpio.h',ROOT/'core/src/mcu/lqemu/CheckedPinChanges.hpp',ROOT/'core/test/core/mcu/CheckedXtensaGpioTest.cpp',ROOT/'engine/tests/fixtures/xtensa_gpio.S',ROOT/'engine/tests/fixtures/xtensa_intercore.S',a.portable_manifest.resolve(),ROOT/'engine/tests/fixtures/xtensa_core_timer.S',Path(__file__).resolve(),a.provider_manifest.resolve(),a.core_manifest.resolve(),a.regression_manifest.resolve()]
    inputs={str(path):sha(path) for path in paths}
    delta={path:dict(previous=digest,current=sha(path)) for path,digest in base.get('sourceInputs',base.get('inputs',{})).items() if sha(path)!=digest}
    commands=[];runs=[];artifacts={};irq_baselines={};gpio_baselines={};env=vc_environment();env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,command,expected=0,timeout=180):
        command=[str(x) for x in command];started=time.monotonic();r=subprocess.run(command,cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
        log=out/(name+'.log');log.write_bytes(r.stdout);commands.append(dict(name=name,command=command,returncode=r.returncode,expected=expected,seconds=time.monotonic()-started,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert r.returncode==expected,(name,r.returncode,r.stdout[-3500:].decode(errors='replace'))
        return r.stdout.decode(errors='replace')
    cases=[]
    for case in cold['nativeCases']:
        if '-even' not in case['name']:continue
        model=case['model'];code=0x40080000 if model=='esp32' else 0x40378000;data=0x3ffb0000 if model=='esp32' else 0x3fc88000;hz=case['hz']
        prefix=a.toolchain.resolve()/('xtensa-'+model+'-elf-');tools={name:Path(str(prefix)+name+'.exe') for name in ('as','ld','nm','objdump')}
        for tool in tools.values():inputs[str(tool)]=sha(tool)
        obj=out/(model+'-timer.obj');elf=out/(model+'-timer.elf');ld=out/(model+'-timer.ld')
        ld.write_text('ENTRY(_start)\nMEMORY { iram (rx) : ORIGIN = '+hex(code)+', LENGTH = 4096\n dram (rw) : ORIGIN = '+hex(data)+', LENGTH = 4096 }\nSECTIONS { .code : { *(.literal) *(.text.entry) . = ORIGIN(iram) + 0x300; *(.text.vector) } > iram\n .data : { *(.data) } > dram\n .bss (NOLOAD) : { *(.bss) } > dram }\n')
        run(model+'-assemble',[tools['as'],'--no-transform','--defsym','CODE_BASE='+str(code),'-o',obj,ROOT/'engine/tests/fixtures/xtensa_core_timer.S'])
        run(model+'-link',[tools['ld'],'-T',ld,'-o',elf,obj]);symbols=run(model+'-symbols',[tools['nm'],'-n',elf]);dis=run(model+'-disassembly',[tools['objdump'],'-d',elf])
        labels={name:int(address,16) for address,name in re.findall(r'^([0-9a-fA-F]+)\s+\w\s+(\w+)\s*$',symbols,re.M)}
        insns=[int(address,16) for address in re.findall(r'^\s*([0-9a-fA-F]+):\s+[0-9a-fA-F]+\s+\S',dis,re.M)]
        def index(name):return sum(labels['_start']<=address<labels[name] for address in insns)
        assert labels['handler_read']==code+0x300 and index('output_store')==7
        # The reference translator emits an EXCP_YIELD TB after a timer write.
        # It consumes one icount unit without advancing architectural PC (see
        # XTENSA_TBFLAG_YIELD), including the write of CCOUNT which rearms all
        # compares. This profile reports native icount units, not physical
        # cycles or retired instructions. The first yield precedes CCOMPARE;
        # the second is after it and cannot change the armed deadline.
        reference=ROOT/'build/qemu/windows/src/target/xtensa'
        for name in ('translate.c','op_helper.c','exc_helper.c','cpu.h'):
            inputs[str(reference/name)]=sha(reference/name)
        assert 'gen_exception(dc, EXCP_YIELD);' in (reference/'translate.c').read_text()
        assert 'env->yield_needed = 1;' in (reference/'op_helper.c').read_text()
        assert 'env->yield_needed = 0;' in (reference/'exc_helper.c').read_text()
        # Native clock input has a 32.32-ns period and CCOUNT samples whole ns.
        # MMIO timestamps supplied to Core denote completion of their unit.
        period=(1000000000<<32)//hz;zero_ns=(index('timer_zero')+1)*1000000000//hz;compare_ns=(index('timer_compare')+2)*1000000000//hz
        at_compare=((compare_ns<<32)//period)-((zero_ns<<32)//period)
        deadline=compare_ns+((1000-at_compare)*period>>32);wake=(deadline*hz+999999999)//1000000000
        record=dict(model=model,hz=hz,descriptor=case['descriptor'],elf=str(elf),entry=labels['_start'],outputCycle=index('output_store')+1,readCycle=wake+1,echoCycle=wake+2,nativeDeadlineNs=deadline,zeroNs=zero_ns,compareNs=compare_ns,period32=period,referenceTimerYieldUnits=2)
        layout=dict(software=0x3ff000dc,map0=0x3ff00104,map1=0x3ff00218,status0=0x3ff000ec,status1=0x3ff000f8,source=24) if model=='esp32' else dict(software=0x600c0030,map0=0x600c2000,map1=0x600c2800,status0=0x600c218c,status1=0x600c298c,source=79)
        irq_obj=out/(model+'-intercore.obj');irq_elf=out/(model+'-intercore.elf')
        definitions=dict(CODE_BASE=code,SOFTWARE_BASE=layout['software'],MAP0_BASE=layout['map0'],MAP1_BASE=layout['map1'],STATUS0_BASE=layout['status0'],STATUS1_BASE=layout['status1'],SOFTWARE_SOURCE=layout['source'])
        flags=[item for name,value in definitions.items() for item in ('--defsym',name+'='+str(value))]
        run(model+'-irq-assemble',[tools['as'],'--no-transform',*flags,'-o',irq_obj,ROOT/'engine/tests/fixtures/xtensa_intercore.S'])
        run(model+'-irq-link',[tools['ld'],'-T',ld,'-o',irq_elf,irq_obj]);run(model+'-irq-disassembly',[tools['objdump'],'-d',irq_elf])
        record['intercoreElf']=str(irq_elf);record['irqLayout']=layout;artifacts[str(irq_elf)]=sha(irq_elf)
        gpio_layout=dict(base=0x3ff44000,mux=0x3ff49000,pin=0x88,out=0x530,function=2,source=22,ena=5,mux4=0x48,mux5=0x6c,mux21=0x7c,mux33=0x20) if model=='esp32' else dict(base=0x60004000,mux=0x60009000,pin=0x74,out=0x554,function=1,source=16,ena=1,mux4=0x14,mux5=0x18,mux21=0x58,mux33=0x88)
        gpio_obj=out/(model+'-gpio.obj');gpio_elf=out/(model+'-gpio.elf')
        definitions=dict(CODE_BASE=code,GPIO_BASE=gpio_layout['base'],MAP_BASE=layout['map0'],MAP1_BASE=layout['map1'],GPIO_SOURCE=gpio_layout['source'],GPIO_FUNCTION=gpio_layout['function'],GPIO_INT_ENABLE=gpio_layout['ena'],PIN_OFFSET=gpio_layout['pin'],OUTPUT_MATRIX=gpio_layout['out'])
        for pin in (4,5,21,33):definitions['MUX'+str(pin)]=gpio_layout['mux']+gpio_layout['mux'+str(pin)]
        flags=[item for name,value in definitions.items() for item in ('--defsym',name+'='+str(value))]
        run(model+'-gpio-assemble',[tools['as'],'--no-transform',*flags,'-o',gpio_obj,ROOT/'engine/tests/fixtures/xtensa_gpio.S'])
        run(model+'-gpio-link',[tools['ld'],'-T',ld,'-o',gpio_elf,gpio_obj]);run(model+'-gpio-disassembly',[tools['objdump'],'-d',gpio_elf])
        record['gpioElf']=str(gpio_elf);record['gpioLayout']=gpio_layout;artifacts[str(gpio_elf)]=sha(gpio_elf)

        cases.append(record);save(out/'timer-oracle.json',cases)
        for path in (elf,ld):artifacts[str(path)]=sha(path)
    cmake=shutil.which('cmake',path=env['PATH']);cc=shutil.which('cl',path=env['PATH'])
    regression_build=Path(regression['build']).resolve();old_rows=[row for row in regression['commands'] if Path(row['command'][0]).is_relative_to(regression_build)]
    assert len(old_rows)==280
    targets=sorted({Path(row['command'][0]).stem for row in old_rows}|{'checked_xtensa_mcu_test','checked_xtensa_service_mcu_test','checked_xtensa_dual_mcu_test','checked_xtensa_interrupt_test','checked_xtensa_gpio_test'})
    run('configure',[cmake,'-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cc,
        '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),'-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
        '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)])
    run('build',[cmake,'--build',build,'--target','checked_mcu_campaign','--parallel','2'],timeout=600)
    for case in cases:
        for factor in ('1','1.5','2','2.5','3','0'):
            for origin in (0,123456789):
                name=case['model']+'-'+factor+'-'+str(origin)
                text=run(name,[build/'checked_xtensa_mcu_test.exe',native['provider'],case['descriptor'],case['elf'],factor,origin,case['hz'],case['outputCycle'],case['readCycle'],case['echoCycle'],case['nativeDeadlineNs']],timeout=40)
                assert 'CCOMPARE=wake arena=absent leases=retired' in text and 'pins=3.3V' in text
                runs.append(dict(name=name,passed=True,**case,factor=factor,origin=origin,log=name+'.log',logSha256=sha(out/(name+'.log'))))
                service_name='service-'+name
                text=run(service_name,[build/'checked_xtensa_service_mcu_test.exe',native['provider'],case['descriptor'],case['elf'],factor,origin,case['hz'],case['outputCycle'],case['readCycle'],case['echoCycle'],case['nativeDeadlineNs'],3],timeout=40)
                assert 'XTENSA SERVICE CORE epochs=3 pins=3.3V CCOMPARE=wake arena=absent leases=retired' in text
                assert text.count('XTENSA SERVICE CIRCUIT epoch=')==3
                runs.append(dict(name=service_name,passed=True,kind='service',epochs=3,**case,factor=factor,origin=origin,log=service_name+'.log',logSha256=sha(out/(service_name+'.log'))))
                dual_name='dual-'+name
                text=run(dual_name,[build/'checked_xtensa_dual_mcu_test.exe',native['provider'],case['descriptor'],case['elf'],factor,origin,case['hz'],case['outputCycle'],case['readCycle'],case['echoCycle'],case['nativeDeadlineNs'],3],timeout=40)
                assert 'XTENSA DUAL CORE epochs=3 cores=2 shared=retired pins=3.3V CCOMPARE=wake arena=absent leases=retired' in text
                assert text.count('XTENSA DUAL CIRCUIT epoch=')==3
                runs.append(dict(name=dual_name,passed=True,kind='dual',epochs=3,cores=2,**case,factor=factor,origin=origin,log=dual_name+'.log',logSha256=sha(out/(dual_name+'.log'))))
                for idle in ('0','1'):
                    irq_name='irq-'+name+'-idle'+idle;env['LASECSIMUL_LQEMU_IDLE_HORIZON']=idle;layout=case['irqLayout']
                    text=run(irq_name,[build/'checked_xtensa_interrupt_test.exe',native['provider'],case['descriptor'],case['intercoreElf'],factor,origin,layout['software'],layout['status0']+4*((layout['source']+1)//32),layout['status1']+4*(layout['source']//32)],timeout=60)
                    env.pop('LASECSIMUL_LQEMU_IDLE_HORIZON',None)
                    assert 'epochs=3 nativeIRQ=both ACK=cleared readback=1 pins=3.3V leases=retired' in text
                    trace='\n'.join(line for line in text.splitlines() if line.startswith(('TRACE ','GPIO ')))
                    if case['model'] not in irq_baselines:irq_baselines[case['model']]=trace
                    assert irq_baselines[case['model']]==trace,('IRQ trace diverged',irq_name)
                    runs.append(dict(name=irq_name,passed=True,kind='irq',epochs=3,cores=2,idle=idle,**case,factor=factor,origin=origin,log=irq_name+'.log',logSha256=sha(out/(irq_name+'.log'))))
                for idle in ('0','1'):
                    gpio_name='gpio-'+name+'-idle'+idle;env['LASECSIMUL_LQEMU_IDLE_HORIZON']=idle
                    text=run(gpio_name,[build/'checked_xtensa_gpio_test.exe',native['provider'],case['descriptor'],case['gpioElf'],factor,origin,case['gpioLayout']['base']],timeout=60)
                    env.pop('LASECSIMUL_LQEMU_IDLE_HORIZON',None)
                    assert 'epochs=3 IRQ=electrical pads=single-owner peerAfterClose=live banks=both leases=retired' in text
                    trace='\n'.join(line for line in text.splitlines() if line.startswith('GPIO TRACE '))
                    if case['model'] not in gpio_baselines:gpio_baselines[case['model']]=trace
                    assert gpio_baselines[case['model']]==trace,('GPIO trace diverged',gpio_name)
                    runs.append(dict(name=gpio_name,passed=True,kind='gpio',epochs=3,cores=2,idle=idle,**case,factor=factor,origin=origin,log=gpio_name+'.log',logSha256=sha(out/(gpio_name+'.log'))))
    for row in old_rows:
        command=[str(build/Path(row['command'][0]).relative_to(regression_build)),*row['command'][1:]]
        run('regression-'+row['name'],command,expected=row['returncode'],timeout=60)
    for path,digest in inputs.items():assert sha(path)==digest,path
    for path,digest in protected.items():assert sha(path)==digest,path
    unchanged=sum(sha(build/name)==digest for name,digest in before.items())
    for name in targets:artifacts[str(build/(name+'.exe'))]=sha(build/(name+'.exe'))
    save(out/'report.json',dict(passed=True,scope='ESP32 GPIO/IO_MUX electrical IRQ and peer writes after closing the physical owner CPU; full traces invariant across factors and idle planning',gpioProcesses=48,gpioEpochPairs=144,gpioFirmwareExecutions=288,intercoreProcesses=48,intercoreEpochPairs=144,intercoreFirmwareExecutions=288,firmwareCircuitEpochs=72,dualCircuitEpochPairs=72,dualCircuitFirmwareExecutions=144,build=str(build),sourceBuild=str(source_build),
        inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,runs=runs,sourceDelta=delta,
        reusedCommonObjects=len(before),unchangedCommonObjects=unchanged,regressionProcesses=len(old_rows),
        provider=native['provider'],providerSha256=native['providerSha256'],nativeRuntimeRestart=False,espIdfAcceptance=False,physicalCyclesExact=False))
    print(json.dumps(dict(passed=True,xtensaRuns=len(runs),regressionProcesses=len(old_rows),unchangedCommonObjects=unchanged,output=str(out))))
if __name__=='__main__':main()
