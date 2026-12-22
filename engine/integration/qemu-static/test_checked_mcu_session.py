"""Freeze and exercise the checked backend through the complete Core session.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,os,shutil,subprocess,time,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('library','descriptor','fractional','build','dist','output','preserved'):p.add_argument('--'+key,type=Path,required=True)
    p.add_argument('--stm32-usart',action='store_true')
    p.add_argument('--stm32-usart-pair',action='store_true')
    p.add_argument('--peripheral-memory',action='store_true')
    p.add_argument('--stm32-dma',action='store_true')
    p.add_argument('--usart-dma',action='store_true')
    p.add_argument('--dma-burst',action='store_true')
    p.add_argument('--usart-burst',action='store_true')
    p.add_argument('--stm32-f401',action='store_true')
    p.add_argument('--stm32-f401-clock',action='store_true')
    p.add_argument('--stm32-f401-hal-io',action='store_true')
    p.add_argument('--stm32-f401-hal',action='store_true')
    p.add_argument('--smoke',action='store_true');p.add_argument('--files',action='store_true');p.add_argument('--stm32-gpio',action='store_true');p.add_argument('--stm32-exti',action='store_true');p.add_argument('--stm32-rcc',action='store_true');p.add_argument('--cpu-frequency',action='store_true');p.add_argument('--stm32-clock',action='store_true');p.add_argument('--stm32-timer',action='store_true');p.add_argument('--stm32-pwm',action='store_true');p.add_argument('--stm32-capture',action='store_true');p.add_argument('--stm32-center',action='store_true');p.add_argument('--stm32-slave',action='store_true');p.add_argument('--stm32-etr',action='store_true');p.add_argument('--stm32-linked',action='store_true');p.add_argument('--tick-oracle',type=Path);a=p.parse_args()
    if a.stm32_f401_hal_io:a.stm32_f401_hal=True
    if a.stm32_f401_hal:a.stm32_f401_clock=True
    if a.stm32_f401_clock:a.stm32_f401=True
    if a.stm32_f401:a.usart_burst=True
    if a.usart_burst:a.dma_burst=True
    if a.dma_burst:a.usart_dma=True
    if a.usart_dma:a.stm32_dma=True
    if a.stm32_dma:a.peripheral_memory=True
    if a.peripheral_memory:a.stm32_usart_pair=True
    if a.stm32_usart_pair:a.stm32_usart=True
    if a.stm32_usart:a.stm32_linked=True
    if a.stm32_linked:a.stm32_etr=True
    if a.stm32_etr:a.stm32_slave=True
    if a.stm32_slave:a.stm32_center=True
    if a.stm32_center:a.stm32_capture=True
    if a.stm32_capture:a.stm32_pwm=True
    if a.stm32_pwm:a.stm32_timer=True
    if a.stm32_timer:a.stm32_clock=True;assert a.tick_oracle and a.tick_oracle.is_file()
    if a.stm32_clock:a.cpu_frequency=True
    if a.cpu_frequency:a.stm32_rcc=True
    if a.stm32_rcc:a.stm32_exti=True
    if a.stm32_exti:a.stm32_gpio=True;a.files=True
    lib=json.loads(a.library.read_text());dll=Path(lib['dll']);assert lib['passed'] and sha(dll)==lib['dllSha256']
    for name,digest in lib['sourceBindings'].items():assert sha(name)==digest,name
    protected={r['path']:r['sha256'] for r in json.loads(a.preserved.read_text())}
    for name,digest in protected.items():assert sha(name)==digest,name
    dist=a.dist.resolve();dist.mkdir(parents=True,exist_ok=False)
    file_cases=None
    if a.files:
        from checked_firmware_fixtures import fixtures
        file_cases=fixtures(dist/'fixtures',a.descriptor)
    if a.stm32_f401:
        os.sys.path.insert(0,str(ROOT/'engine/tools'))
        from compile_chip import compile_descriptor
        f401_descriptor=dist/'stm32f401re.lqchip'
        f401_descriptor.write_bytes(compile_descriptor(ROOT/'engine/chips/stm32f401re.xml',3)[0])
        f401_files=fixtures(dist/'f401-fixtures',f401_descriptor,stack_top=0x20017ff0)
    paths=[ROOT/'core/CMakeLists.txt',Path(__file__),a.library,a.descriptor,a.fractional,a.preserved,
           ROOT/'test/core/simulation/SchedulerTest.cpp',ROOT/'engine/core/src/time.c',
           ROOT/'engine/chips/src/chip.c',ROOT/'engine/chips/src/chip_cpu.c',ROOT/'engine/core/src/memory.c',
           ROOT/'engine/core/src/chip_memory.c',a.build/'generated/BlockLibrarySpecData.cpp']
    if a.files:
        paths.append(Path(__file__).with_name('checked_firmware_fixtures.py'))
        paths.extend(p for p in (dist/'fixtures').rglob('*') if p.is_file())
    if a.stm32_gpio:
        paths.extend([ROOT/'engine/CMakeLists.txt',ROOT/'engine/tests/st_gpio_test.c',ROOT/'engine/tests/fixtures/st_gpio_core.S'])
        paths.extend(p for folder in (ROOT/'engine/ip/include',ROOT/'engine/ip/src') for p in folder.rglob('*') if p.is_file())
        compiler=Path(shutil.which('arm-none-eabi-gcc'));paths.append(compiler)
    if a.stm32_exti:paths.extend([ROOT/'engine/tests/st_exti_test.c',ROOT/'engine/tests/fixtures/st_exti_core.S'])
    if a.stm32_rcc:paths.extend([ROOT/'engine/tests/st_rcc_test.c',ROOT/'engine/tests/fixtures/st_rcc_core.S'])
    if a.cpu_frequency:paths.append(ROOT/'engine/tests/fixtures/checked_cpu_frequency.S')
    if a.stm32_clock:
        paths.extend([ROOT/'engine/tests/fixtures/st_clock_core.S',ROOT/'engine/tests/st_rcc_clock_test.c',ROOT/'engine/tools/compile_chip.py'])
        paths.extend((ROOT/'engine/chips').glob('*.xml'))
    if a.stm32_timer:
        paths.extend([ROOT/'engine/tests/fixtures/st_timer_core.S',ROOT/'engine/tests/st_timer_test.c',ROOT/'engine/tests/tick_clock_test.c',a.tick_oracle])
        paths.extend(p for folder in (ROOT/'engine/periph/include',ROOT/'engine/periph/src') for p in folder.rglob('*') if p.is_file())
    if a.stm32_pwm:paths.extend([ROOT/'engine/tests/st_timer_pwm_test.c',ROOT/'engine/tests/fixtures/st_pwm_core.S'])
    if a.stm32_capture:paths.extend([ROOT/'engine/tests/st_timer_capture_test.c',ROOT/'engine/tests/fixtures/st_capture_core.S'])
    if a.stm32_center:paths.extend([ROOT/'engine/tests/st_timer_center_test.c',ROOT/'engine/tests/fixtures/st_center_core.S'])
    if a.stm32_slave:paths.extend([ROOT/'engine/tests/st_timer_slave_test.c',ROOT/'engine/tests/fixtures/st_slave_core.S'])
    if a.stm32_etr:paths.extend([ROOT/'engine/tests/st_timer_etr_test.c',ROOT/'engine/tests/fixtures/st_etr_core.S'])
    if a.stm32_linked:paths.extend([ROOT/'engine/tests/st_timer_link_test.c',ROOT/'engine/tests/fixtures/st_link_core.S'])
    paths.extend([ROOT/'engine/signal/src/uart.c',ROOT/'engine/signal/include/lqemu/uart.h'])
    if a.stm32_usart:paths.extend([ROOT/'engine/tests/st_usart_test.c',ROOT/'engine/tests/fixtures/st_usart_core.S'])
    if a.stm32_usart_pair:paths.extend([ROOT/'engine/tests/fixtures/st_usart_pair_core.S',Path(__file__).with_name('checked_usart_pair_oracle.py'),Path(__file__).with_name('checked_usart_oracle.py')])
    if a.peripheral_memory:paths.append(ROOT/'engine/tests/fixtures/checked_peripheral_memory.S')
    if a.stm32_dma:paths.extend([ROOT/'engine/tests/fixtures/st_dma_core.S',ROOT/'engine/tests/st_dma_test.c',Path(__file__).with_name('checked_dma_oracle.py')])
    if a.usart_dma:paths.extend([ROOT/'engine/tests/fixtures/st_dma_usart_core.S',ROOT/'engine/tests/st_dma_peripheral_test.c',Path(__file__).with_name('checked_usart_dma_oracle.py')])
    if a.dma_burst:paths.extend([ROOT/'engine/tests/st_dma_burst_test.c',Path(__file__).with_name('checked_dma_burst_oracle.py')])
    if a.stm32_f401:
        paths.extend([ROOT/'engine/tools/compile_chip.py',f401_descriptor,ROOT/'engine/tests/memory_tail_test.c',Path(__file__).with_name('test_checked_memory_tail.py'),Path(__file__).with_name('analyze_checked_usart_burst.py')])
        paths.extend(ROOT/'engine/chips'/name for name in ('stm32f401re.xml','stm32f4.xml','stm32.xml','cortex-m4f.xml'))
        paths.extend(p for p in (dist/'f401-fixtures').rglob('*') if p.is_file())
    if a.stm32_f401_clock:paths.extend([ROOT/'engine/tests/st_rcc_limits_test.c',Path(__file__).with_name('checked_f401_clock_oracle.py')])
    if a.stm32_f401_hal:
        from build_checked_f401_hal import inputs as hal_inputs
        paths.extend(hal_inputs());paths.extend([ROOT/'engine/tests/st_clock_control_test.c',Path(__file__).with_name('checked_f401_hal_oracle.py')])
    if a.stm32_f401_hal_io:
        from build_checked_f401_hal_io import inputs as io_inputs
        paths.extend(io_inputs());paths.extend(Path(__file__).with_name(name) for name in ('checked_f401_hal_io_oracle.py','analyze_checked_f401_hal_io.py'))
    for folder in (ROOT/'core/src',ROOT/'core/include',ROOT/'core/cmake',ROOT/'core/test/core/mcu',
                   ROOT/'project/schema/block-library',ROOT/'engine/cpu/include',ROOT/'engine/core/include',ROOT/'engine/chips/include',
                   a.build/'_deps/eigen-src/Eigen',a.build/'_deps/nlohmann_json-src/include'):
        paths.extend(p for p in folder.rglob('*') if p.is_file())
    paths.extend((a.build/'_deps/eigen-src').glob('COPYING*'))
    data={p.resolve():p.read_bytes() for p in paths}
    manifest={str(p):hashlib.sha256(b).hexdigest() for p,b in data.items()}
    (dist/'prebuild-sources.json').write_text(json.dumps(manifest,indent=2))
    (dist/'prebuild-source-members.json').write_text(json.dumps({str(p):str(i) for i,p in enumerate(data)},indent=2))
    with zipfile.ZipFile(dist/'prebuild-sources.zip','w',zipfile.ZIP_DEFLATED) as z:
        for i,b in enumerate(data.values()):z.writestr(str(i),b)
    targets=['checked_mcu_session_test','scheduler_test','mcu_component_test','checked_cpu_continuous_test','checked_cpu_driver_test','checked_cpu_scheduler_test']
    if a.files:targets+=['checked_firmware_loader_test','checked_firmware_ipc_test']
    if a.stm32_gpio:targets+=['checked_st_gpio_ip_test','checked_stm32_gpio_test']
    if a.stm32_exti:targets+=['checked_st_exti_ip_test','checked_stm32_exti_test']
    if a.stm32_rcc:targets+=['checked_st_rcc_ip_test','checked_stm32_rcc_test']
    if a.cpu_frequency:targets+=['checked_cpu_frequency_test']
    if a.stm32_clock:targets+=['checked_st_rcc_clock_ip_test','checked_stm32_clock_test']
    if a.stm32_timer:targets+=['checked_tick_clock_test','checked_st_timer_ip_test','checked_stm32_timer_test']
    if a.stm32_pwm:targets+=['checked_st_timer_pwm_ip_test','checked_stm32_pwm_test']
    if a.stm32_capture:targets+=['checked_st_timer_capture_ip_test','checked_stm32_capture_test']
    if a.stm32_center:targets+=['checked_st_timer_center_ip_test','checked_stm32_center_test']
    if a.stm32_slave:targets+=['checked_st_timer_slave_ip_test','checked_stm32_slave_test']
    if a.stm32_etr:targets+=['checked_st_timer_etr_ip_test','checked_stm32_etr_test']
    if a.stm32_linked:targets+=['checked_st_timer_link_ip_test','checked_stm32_link_test']
    if a.stm32_usart:targets+=['checked_st_usart_ip_test','checked_stm32_usart_test']
    if a.stm32_usart_pair:targets+=['checked_stm32_usart_pair_test']
    if a.peripheral_memory:targets+=['checked_memory_bus_test','checked_peripheral_memory_test']
    if a.stm32_dma:targets+=['checked_st_dma_ip_test','checked_stm32_dma_test']
    if a.usart_dma:targets+=['checked_st_dma_peripheral_ip_test','checked_stm32_usart_dma_test']
    if a.dma_burst:targets+=['checked_st_dma_burst_ip_test']
    if a.stm32_f401_clock:targets+=['checked_st_rcc_limits_ip_test']
    if a.stm32_f401_hal:targets+=['checked_st_clock_control_ip_test','checked_stm32_hal_test']
    if a.stm32_f401_hal_io:targets+=['checked_stm32_hal_io_test']
    if a.smoke:targets=['checked_firmware_loader_test',targets[0],'checked_firmware_ipc_test'] if a.files else targets[:1]
    if a.smoke and a.stm32_gpio:targets=['checked_st_gpio_ip_test','checked_stm32_gpio_test']
    if a.smoke and a.stm32_exti:targets=['checked_st_exti_ip_test','checked_stm32_exti_test']
    if a.smoke and a.stm32_rcc:targets=['checked_st_rcc_ip_test','checked_stm32_rcc_test']
    if a.smoke and a.cpu_frequency:targets=['checked_cpu_frequency_test']
    if a.smoke and a.stm32_clock:targets=['checked_st_rcc_clock_ip_test','checked_stm32_clock_test']
    if a.smoke and a.stm32_timer:targets=['checked_tick_clock_test','checked_st_timer_ip_test','checked_stm32_timer_test']
    if a.smoke and a.stm32_pwm:targets=['checked_st_timer_pwm_ip_test','checked_stm32_pwm_test']
    if a.smoke and a.stm32_capture:targets=['checked_st_timer_capture_ip_test','checked_stm32_capture_test']
    if a.smoke and a.stm32_center:targets=['checked_st_timer_center_ip_test','checked_stm32_center_test']
    if a.smoke and a.stm32_slave:targets=['checked_st_timer_slave_ip_test','checked_stm32_slave_test']
    if a.smoke and a.stm32_etr:targets=['checked_st_timer_etr_ip_test','checked_stm32_etr_test']
    if a.smoke and a.stm32_linked:targets=['checked_st_timer_link_ip_test','checked_stm32_link_test']
    if a.smoke and a.stm32_usart:targets=['checked_st_usart_ip_test','checked_stm32_usart_test']
    if a.smoke and a.stm32_usart_pair:targets=['checked_stm32_usart_pair_test']
    if a.smoke and a.peripheral_memory:targets=['checked_memory_bus_test','checked_peripheral_memory_test']
    if a.smoke and a.stm32_dma:targets=['checked_st_dma_ip_test','checked_stm32_dma_test']
    if a.smoke and a.usart_dma:targets=['checked_st_dma_peripheral_ip_test','checked_stm32_usart_dma_test']
    if a.smoke and a.dma_burst:targets=['checked_st_dma_burst_ip_test','checked_stm32_dma_test']
    if a.smoke and a.usart_burst:targets=['checked_st_dma_peripheral_ip_test','checked_stm32_usart_dma_test']
    if a.smoke and a.stm32_f401:targets=['checked_firmware_loader_test','checked_stm32_gpio_test','checked_stm32_exti_test']
    if a.smoke and a.stm32_f401_clock:targets=['checked_st_rcc_limits_ip_test','checked_stm32_clock_test']
    if a.smoke and a.stm32_f401_hal:targets=['checked_st_clock_control_ip_test','checked_stm32_hal_test']
    if a.smoke and a.stm32_f401_hal_io:targets=['checked_stm32_hal_io_test']
    object_roots=[a.build/(target+'.dir')/'Release' for target in ['lasecsimul_test_common','lqemu_checked_host','checked_scheduler_runtime',*targets]]
    before={str(p.resolve()):sha(p) for folder in object_roots for p in folder.rglob('*.obj')}
    (dist/'prebuild-objects.json').write_text(json.dumps(before,indent=2))
    commands=[['cmake','-S',str(ROOT/'core'),'-B',str(a.build),'-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)],['cmake','--build',str(a.build),'--config','Release','--parallel','2','--target','checked_mcu_campaign']]
    if a.stm32_gpio:
        firmware=dist/'gpio.elf'
        commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_gpio_core.S'),'-o',str(firmware)])
    if a.stm32_exti:
        exti_firmware=dist/'exti.elf'
        commands.insert(1,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_exti_core.S'),'-o',str(exti_firmware)])
    if a.stm32_rcc:
        rcc_firmware=dist/'rcc.elf';rcc_fault=dist/'rcc-bad-clock.elf'
        for index,output in enumerate((rcc_firmware,rcc_fault)):
            commands.insert(2+index,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib',*(['-DBAD_CLOCK=1'] if index else []),'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_rcc_core.S'),'-o',str(output)])
    if a.cpu_frequency:
        frequency_firmware=dist/'frequency.elf'
        commands.insert(4,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/checked_cpu_frequency.S'),'-o',str(frequency_firmware)])
    if a.stm32_clock:
        clock_descriptor=dist/'clock-profile.lqchip';clock_firmware=dist/'clock.elf';clock_irq=dist/'clock-irq.elf';clock_bad=dist/'clock-bad.elf'
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f405-clock.xml'),'--format','3','--output',str(clock_descriptor)])
        for output,extra in ((clock_firmware,[]),(clock_irq,['-DRCC_IRQ=1']),(clock_bad,['-DBAD_PLL=1'])):
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib',*extra,'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_clock_core.S'),'-o',str(output)])
    if a.stm32_timer:
        timer_descriptor=dist/'timer-profile.lqchip';timer_firmware=dist/'timer.elf'
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f405-timers.xml'),'--format','3','--output',str(timer_descriptor)])
        commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_timer_core.S'),'-o',str(timer_firmware)])
    if a.stm32_pwm:
        pwm_descriptor=dist/'pwm-profile.lqchip';pwm_firmware=dist/'pwm.elf';pwm_compare=dist/'pwm-compare.elf'
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f405-pwm.xml'),'--format','3','--output',str(pwm_descriptor)])
        for output,extra in ((pwm_firmware,[]),(pwm_compare,['-DCOMPARE_IRQ=1'])):
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib',*extra,'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_pwm_core.S'),'-o',str(output)])
    if a.stm32_capture:
        capture_descriptor=dist/'capture-profile.lqchip';capture_firmware={}
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f405-capture.xml'),'--format','3','--output',str(capture_descriptor)])
        for mode,define in (('normal',None),('filter','IC_FILTER'),('prescale','IC_PRESCALE'),('over','OVERCAPTURE'),('ambiguous','AMBIGUOUS')):
            capture_firmware[mode]=dist/('capture-'+mode+'.elf')
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib',*(['-D'+define+'=1'] if define else []),'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_capture_core.S'),'-o',str(capture_firmware[mode])])
    if a.stm32_center:
        center_descriptor=dist/'center-profile.lqchip';center_firmware={}
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f405-center.xml'),'--format','3','--output',str(center_descriptor)])
        for cms in (1,2,3):
            for compare in (False,True):
                mode=('cms' if compare else 'update')+str(cms);center_firmware[mode]=dist/('center-'+mode+'.elf')
                commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-DCENTER_CMS='+str(cms),*(['-DCOMPARE_IRQ=1'] if compare else []),'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_center_core.S'),'-o',str(center_firmware[mode])])
    if a.stm32_slave:
        slave_descriptor=dist/'slave-profile.lqchip';slave_firmware={}
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f405-slave.xml'),'--format','3','--output',str(slave_descriptor)])
        for mode,sms,extra in (('enc1',1,[]),('enc2',2,[]),('enc3',3,[]),('enc3-filter',3,['-DIC_FILTER=1']),('enc3-inverted',3,['-DINVERT_ENCODER=1']),('reset',4,[]),('gated',5,[]),('trigger',6,[]),('external',7,[]),('onepulse',6,['-DONE_PULSE=1'])):
            slave_firmware[mode]=dist/('slave-'+mode+'.elf')
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-DSLAVE_MODE='+str(sms),*extra,'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_slave_core.S'),'-o',str(slave_firmware[mode])])
    if a.stm32_etr:
        etr_descriptor=dist/'etr-profile.lqchip';etr_firmware={}
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f405-etr.xml'),'--format','3','--output',str(etr_descriptor)])
        configs=(('mode2',0x4000,8,True,[]),('div2',0x5000,8,True,[]),('div4',0x6000,8,True,[]),('div8',0x7000,8,True,[]),('filter',0x4300,8,True,[]),('inverted',0xc000,8,True,[]),('mode1',0x77,8,True,[]),('reset',0x74,64,False,[]),('gated',0x75,64,False,[]),('trigger',0x76,64,False,['-DTRIGGER_START=1']),('clear',0,1,False,['-DCLEAR_OUTPUT=1']),('clear-center',0,1,False,['-DCLEAR_OUTPUT=1','-DCENTER_OUTPUT=1']),('mixed-gated',0x4065,64,True,[]),('mixed-reset',0x4064,64,True,[]),('mixed-trigger',0x4066,64,True,['-DTRIGGER_START=1']),('priority',0x4067,64,True,[]))
        for mode,smcr,irq,external,extra in (*configs,('binding',0,0,False,['-DBINDING=1']),('ambiguous',0x4000,8,True,['-DAMBIGUOUS=1'])):
            etr_firmware[mode]=dist/('etr-'+mode+'.elf')
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-DETR_SMCR='+str(smcr),'-DIRQ_MASK='+str(irq),*(['-DEXTERNAL_COUNT=1'] if external else []),*extra,'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_etr_core.S'),'-o',str(etr_firmware[mode])])
    if a.stm32_linked:
        link_descriptor=dist/'link-profile.lqchip';link_firmware={}
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f405-linked.xml'),'--format','3','--output',str(link_descriptor)])
        configs=(('update-clock',2,7,[]),('update-reset',2,4,[]),('update-trigger',2,6,[]),('update-gated',2,5,[]),('enable-trigger',1,6,[]),('enable-gated',1,5,[]),('reset-reset',0,4,[]),('compare-clock',3,7,[]),('oc1-gated',4,5,[]),('oc1-clock',4,7,[]),('oc2-clock',5,7,[]),('oc3-clock',6,7,[]),('oc4-clock',7,7,[]),('oc1-center-clock',4,7,['-DCENTER_MASTER=1']))
        trc_configs=[('trc-ch'+str(c+1)+'-div'+str(1<<d),2,0,['-DTRC_CHANNEL='+str(c),'-DTRC_DIV='+str(d),'-DTRC_POL='+str((0,1,5)[(c+d)%3])]) for c in range(4) for d in range(4)]
        trc_configs.extend(('trc-'+name,2,sms,['-DTRC_CHANNEL='+str(c),'-DTRC_DIV='+str(d),'-DTRC_POL=0']) for name,sms,c,d in (('reset',4,0,0),('clock',7,2,1),('gated',5,3,2),('trigger',6,1,0)))
        configs=(*configs,*trc_configs)
        for mode,mms,sms,extra in (*configs,('bad-itr',2,7,['-DBAD_ITR=1']),('bad-trc',2,0,['-DBAD_TRC=1','-DTRC_CHANNEL=0','-DTRC_DIV=0','-DTRC_POL=0'])):
            link_firmware[mode]=dist/('link-'+mode+'.elf')
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-DMASTER_MMS='+str(mms),'-DSLAVE_SMS='+str(sms),*extra,'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_link_core.S'),'-o',str(link_firmware[mode])])
    if a.stm32_usart:
        usart_descriptor=dist/'usart-profile.lqchip';usart_firmware={}
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f405-usart.xml'),'--format','3','--output',str(usart_descriptor)])
        configs=(('n81',0,0,17,[]),('e72',0x400,0x2000,17,[]),('o815',0x1600,0x3000,17,[]),('n905',0x1000,0x1000,17,[]),('over8',0x8000,0,0x21,[]),('n82',0,0x2000,17,[]),('dma',0,0,17,['-DBAD_DMA=1']),('wrong-af',0,0,17,['-DWRONG_AF=1']))
        for mode,fmt,stop,brr,extra in configs:
            usart_firmware[mode]=dist/('usart-'+mode+'.elf')
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-DUSART_FORMAT='+str(fmt),'-DUSART_STOP='+str(stop),'-DUSART_BRR='+str(brr),*extra,'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_usart_core.S'),'-o',str(usart_firmware[mode])])
    if a.stm32_usart_pair:
        pair_descriptor=dist/'pair-profile.lqchip';pair_firmware={}
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f405-usart-pair.xml'),'--format','3','--output',str(pair_descriptor)])
        configs=(('n81',0,0,17,[]),('e72',0x400,0x2000,17,[]),('o815',0x1600,0x3000,17,[]),('n905',0x1000,0x1000,17,[]),('over8',0x8000,0,0x21,[]),('n82',0,0x2000,17,[]),('ambiguous',0,0,17,['-DAMBIGUOUS=1']),('wrong-af',0,0,17,['-DWRONG_AF=1']))
        for mode,fmt,stop,brr,extra in configs:
            pair_firmware[mode]=dist/('pair-'+mode+'.elf')
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-DUSART_FORMAT='+str(fmt),'-DUSART_STOP='+str(stop),'-DUSART_BRR='+str(brr),*extra,'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_usart_pair_core.S'),'-o',str(pair_firmware[mode])])
    if a.peripheral_memory:
        memory_firmware=dist/'peripheral-memory.elf'
        commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/checked_peripheral_memory.S'),'-o',str(memory_firmware)])
    if a.stm32_dma:
        dma_descriptor=dist/'dma-profile.lqchip';dma_firmware={}
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f405-dma.xml'),'--format','3','--output',str(dma_descriptor)])
        for ps in range(3):
            for ms in range(3):
                index=ps*3+ms;mode=f'pack{ps}{ms}';dma_firmware[mode]=dist/(mode+'.elf')
                commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib',f'-DDMA_PSIZE={ps}',f'-DDMA_MSIZE={ms}',f'-DDMA_STREAM={index%8}',f'-DDMA_FTH={index%4}',f'-DDMA_AUTO_FIFO={int(index==4)}','-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_dma_core.S'),'-o',str(dma_firmware[mode])])
        for fault in range(1,5):
            mode='error'+str(fault);dma_firmware[mode]=dist/(mode+'.elf')
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-DDMA_PSIZE=2','-DDMA_MSIZE=2','-DDMA_STREAM=7','-DDMA_FTH=3',f'-DDMA_ERROR={fault}','-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_dma_core.S'),'-o',str(dma_firmware[mode])])
        dma_firmware['clock']=dist/'dma-clock.elf'
        commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-DDMA_PSIZE=2','-DDMA_MSIZE=1','-DDMA_STREAM=7','-DDMA_FTH=3','-DDMA_CLOCK=1','-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_dma_core.S'),'-o',str(dma_firmware['clock'])])
    if a.dma_burst:
        burst_firmware={}
        from checked_dma_burst_oracle import CONFIGS
        for mode,(ps,ms,pb,mb,size,fth,fe) in CONFIGS.items():
            burst_firmware[mode]=dist/(mode+'.elf')
            defines=dict(DMA_PSIZE=ps,DMA_MSIZE=ms,DMA_PBURST=pb,DMA_MBURST=mb,DMA_BYTES=size,DMA_FTH=fth,DMA_FE=fe,DMA_STREAM=0)
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib',*['-D'+k+'='+str(v) for k,v in defines.items()],'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_dma_core.S'),'-o',str(burst_firmware[mode])])
    if a.usart_dma:
        usart_dma_descriptor=dist/'usart-dma-profile.lqchip';usart_dma_firmware={}
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f405-dma-usart.xml'),'--format','3','--output',str(usart_dma_descriptor)])
        for mode,define in (('direct',None),('fifo','DMA_FIFO'),('wide','DMA_WIDE'),('alt','DMA_ALT'),('circular','DMA_CIRCULAR'),('double','DMA_DOUBLE'),('wrong','DMA_WRONG_CHANNEL'),('badpar','DMA_BAD_PAR')):
            usart_dma_firmware[mode]=dist/('usart-dma-'+mode+'.elf')
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib',*(['-D'+define+'=1'] if define else []),'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_dma_usart_core.S'),'-o',str(usart_dma_firmware[mode])])
    if a.usart_burst:
        for mode,defines in (('mb4',['DMA_MBURST=1']),('mb8',['DMA_MBURST=2']),('mb4-circular',['DMA_MBURST=1','DMA_CIRCULAR=1']),('mb4-double',['DMA_MBURST=1','DMA_DOUBLE=1'])):
            usart_dma_firmware[mode]=dist/('usart-dma-'+mode+'.elf')
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib',*['-D'+d for d in defines],'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_dma_usart_core.S'),'-o',str(usart_dma_firmware[mode])])
    if a.stm32_f401:
        f401_firmware={}
        for kind in ('gpio','exti'):
            f401_firmware[kind]=dist/('f401-'+kind+'.elf')
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-DSTACK_TOP=0x20017ff0','-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/('engine/tests/fixtures/st_'+kind+'_core.S')),'-o',str(f401_firmware[kind])])
    if a.stm32_f401_clock:
        f401_clock_descriptor=dist/'f401-clock-profile.lqchip';f401_clock_firmware={}
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f401re-clock.xml'),'--format','3','--output',str(f401_clock_descriptor)])
        for mode,extra in (('normal',[]),('irq',['-DRCC_IRQ=1']),('bad-pll',['-DBAD_PLL=1']),('overclock',[])):
            f401_clock_firmware[mode]=dist/('f401-clock-'+mode+'.elf')
            pll='0x07405408' if mode=='overclock' else '0x07415408'
            commands.insert(0,[str(compiler),'-mcpu=cortex-m4','-mthumb','-nostdlib','-DSTACK_TOP=0x20017ff0','-DRCC_AHB_FIXED=0','-DRCC_PLL_WORD='+pll,*extra,'-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_clock_core.S'),'-o',str(f401_clock_firmware[mode])])
    if a.stm32_f401_hal:
        from build_checked_f401_hal import command as hal_command
        hal_descriptor=dist/'f401-hal-profile.lqchip';hal_firmware={}
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f401re-hal.xml'),'--format','3','--output',str(hal_descriptor)])
        for mode in ('normal','bad-flash','bad-vos','bad-gpio-byte','bad-flash-byte'):
            hal_firmware[mode]=dist/('f401-hal-'+mode+'.elf');commands.insert(0,hal_command(compiler,hal_firmware[mode],mode))
    if a.stm32_f401_hal_io:
        from build_checked_f401_hal_io import command as io_command
        io_descriptor=dist/'f401-hal-io-profile.lqchip';io_firmware=dist/'f401-hal-io.elf'
        commands.insert(0,[str(Path(os.sys.executable)),str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f401re-hal-io.xml'),'--format','3','--output',str(io_descriptor)])
        commands.insert(0,io_command(compiler,io_firmware,'normal'))
    if a.smoke and a.stm32_f401_hal_io:commands=commands[:2]+commands[-2:]
    build_durations=[]
    for i,command in enumerate(commands):
        started=time.monotonic_ns()
        with (dist/f'build-{i}.log').open('wb') as log:r=subprocess.run(command,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT)
        build_durations.append(time.monotonic_ns()-started)
        assert not r.returncode,('build',i)
    executables={}
    for name in targets:
        exe=dist/(name+'.exe');shutil.copy2(a.build/'Release'/exe.name,exe);executables[name]=dict(path=str(exe),sha256=sha(exe))
    cases=[]
    for clock in ('legacy','rational'):
        cases.extend(('mcu',clock,rate,'normal',a.descriptor,16000000,0) for rate in ('1','1.5','2','2.5','3','0'))
        cases.extend(('mcu',clock,'0',mode,a.descriptor,16000000,1000 if mode=='origin' else 0) for mode in ('origin','bad-width'))
    cases.extend(('mcu','rational',rate,'normal',a.fractional,168000000,0) for rate in ('0','3'))
    for clock in ('legacy','rational'):
        for kind in ('continuous','driver','session'):
            cases.extend((kind,clock,rate,'normal',a.descriptor,16000000,0) for rate in ('1','1.5','2','2.5','3','0'))
        cases.extend(('driver',clock,'0',mode,a.descriptor,16000000,0) for mode in ('boundary','small','read-throw','write-throw','commit-throw','cancel'))
        cases.append(('session',clock,'0','throw',a.descriptor,16000000,0))
    cases.extend(('continuous','rational',rate,'normal',a.fractional,168000000,0) for rate in ('0','3'))
    cases.extend(('driver','rational',rate,'normal',a.fractional,168000000,0) for rate in ('0','1','3'))
    cases.append(('driver','rational','0','small',a.fractional,168000000,0))
    cases.extend((kind,'legacy','0','normal',a.descriptor,16000000,0) for kind in ('scheduler','legacy-mcu'))
    if a.files:
        extras=[('cold','legacy','0','normal',a.descriptor,16000000,0)]
        extras.extend(('file-mcu',clock,rate,fmt,a.descriptor,16000000,0) for clock in ('legacy','rational') for rate in ('1','3','0') for fmt in ('bin','elf'))
        extras.extend(('file-mcu','rational','0',fmt,a.fractional,168000000,0) for fmt in ('bin','elf'))
        extras.extend(('file-mcu','rational','0',fmt,a.descriptor,16000000,1000) for fmt in ('bin','elf'))
        extras.extend(('ipc',clock,rate,fmt,a.descriptor,16000000,0) for clock in ('legacy','rational') for rate in ('0','3') for fmt in ('bin','elf'))
        extras.extend(('ipc','rational','0',fmt,a.fractional,168000000,0) for fmt in ('bin','elf'))
        extras.extend(('ipc',clock,'0','bin-unicode',file_cases['unicodeDescriptor'],16000000,0) for clock in ('legacy','rational'))
        cases=extras+cases
    if a.smoke:cases=([cases[0],cases[1],cases[2],next(c for c in cases if c[0]=='ipc' and c[3]=='elf')] if a.files else cases[:1])
    if a.stm32_gpio:
        extras=[('gpio-ip','legacy','0','normal',a.descriptor,16000000,0)]
        extras.extend(('gpio',clock,rate,'normal',a.descriptor,16000000,0) for clock in ('legacy','rational') for rate in ('1','1.5','2','2.5','3','0'))
        extras.extend(('gpio','rational',rate,'normal',a.fractional,168000000,0) for rate in ('0','3'))
        cases=extras[:2] if a.smoke else extras+cases
    if a.stm32_exti:
        extras=[('exti-ip','legacy','0','normal',a.descriptor,16000000,0)]
        extras.extend(('exti',clock,rate,'normal',a.descriptor,16000000,0) for clock in ('legacy','rational') for rate in ('1','1.5','2','2.5','3','0'))
        extras.extend(('exti','rational',rate,'normal',a.fractional,168000000,0) for rate in ('0','3'))
        cases=extras[:2] if a.smoke else extras+cases
    if a.stm32_rcc:
        extras=[('rcc-ip','legacy','0','normal',a.descriptor,16000000,0)]
        extras.extend(('rcc',clock,rate,'normal',a.descriptor,16000000,0) for clock in ('legacy','rational') for rate in ('1','1.5','2','2.5','3','0'))
        extras.extend(('rcc',clock,'0','bad-clock',a.descriptor,16000000,0) for clock in ('legacy','rational'))
        cases=[extras[0],extras[1],extras[-1]] if a.smoke else extras+cases
    if a.cpu_frequency:
        extras=[('frequency','rational',rate,'normal',a.descriptor,16000000,origin) for origin in (0,1000) for rate in ('1','1.5','2','2.5','3','0')]
        extras.extend(('frequency','legacy','0','unsupported',a.descriptor,16000000,origin) for origin in (0,1000))
        cases=[extras[0],extras[-1]] if a.smoke else extras+cases
    if a.stm32_clock:
        extras=[('clock-ip','legacy','0','normal',clock_descriptor,16000000,0)]
        extras.extend(('clock','rational',rate,mode,clock_descriptor,16000000,origin) for origin in (0,1000) for rate in ('1','1.5','2','2.5','3','0') for mode in ('normal','irq'))
        extras.extend(('clock','legacy','0','normal',clock_descriptor,16000000,origin) for origin in (0,1000))
        extras.extend(('clock','rational','0','stop',clock_descriptor,16000000,origin) for origin in (0,1000))
        extras.extend(('clock','rational','0','bad-pll',clock_descriptor,16000000,origin) for origin in (0,1000))
        cases=[extras[0],extras[1],extras[2],extras[-5],extras[-3],extras[-1]] if a.smoke else extras+cases
    if a.stm32_timer:
        extras=[('tick','legacy','0','normal',timer_descriptor,16000000,0),('tick-oracle','legacy','0','normal',timer_descriptor,16000000,0),('timer-ip','legacy','0','normal',timer_descriptor,16000000,0)]
        extras.extend(('timer','rational',rate,'normal',timer_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0'))
        extras.extend(('timer','rational','0','stop',timer_descriptor,16000000,origin) for origin in (0,1234))
        extras.extend(('timer','legacy','0','normal',timer_descriptor,16000000,origin) for origin in (0,1234))
        cases=[*extras[:4],extras[-3],extras[-1]] if a.smoke else extras+cases
    if a.stm32_pwm:
        extras=[('pwm-ip','legacy','0','normal',pwm_descriptor,16000000,0)]
        extras.extend(('pwm','rational',rate,mode,pwm_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in ('normal','compare'))
        extras.extend(('pwm','rational','0','stop',pwm_descriptor,16000000,origin) for origin in (0,1234))
        extras.extend(('pwm','legacy','0','normal',pwm_descriptor,16000000,origin) for origin in (0,1234))
        cases=[extras[0],extras[1],extras[2],extras[-3],extras[-1]] if a.smoke else extras+cases
    if a.stm32_capture:
        extras=[('capture-ip','legacy','0','normal',capture_descriptor,16000000,0)]
        extras.extend(('capture','rational',rate,mode,capture_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in ('normal','filter','prescale','over'))
        extras.extend(('capture','rational','0',mode,capture_descriptor,16000000,origin) for origin in (0,1234) for mode in ('stop','ambiguous'))
        extras.extend(('capture','legacy','0','normal',capture_descriptor,16000000,origin) for origin in (0,1234))
        cases=[extras[0],*extras[1:5],*extras[-6:]] if a.smoke else extras+cases
    if a.stm32_center:
        extras=[('center-ip','legacy','0','normal',center_descriptor,16000000,0)]
        extras.extend(('center','rational',rate,mode,center_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in ('cms1','cms2','cms3','update1','update2','update3'))
        extras.extend(('center','rational','0','stop',center_descriptor,16000000,origin) for origin in (0,1234))
        extras.extend(('center','legacy','0','cms1',center_descriptor,16000000,origin) for origin in (0,1234))
        cases=[extras[0],*extras[1:7],*extras[-4:]] if a.smoke else extras+cases
    if a.stm32_slave:
        extras=[('slave-ip','legacy','0','normal',slave_descriptor,16000000,0)]
        extras.extend(('slave','rational',rate,mode,slave_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in slave_firmware)
        extras.extend(('slave','rational','0','stop',slave_descriptor,16000000,origin) for origin in (0,1234))
        extras.extend(('slave','legacy','0','enc3',slave_descriptor,16000000,origin) for origin in (0,1234))
        cases=[extras[0],*extras[1:11],*extras[-4:]] if a.smoke else extras+cases
    if a.stm32_etr:
        extras=[('etr-ip','legacy','0','normal',etr_descriptor,16000000,0)]
        extras.extend(('etr','rational',rate,mode,etr_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in etr_firmware if mode!='ambiguous')
        extras.extend(('etr','rational','0',mode,etr_descriptor,16000000,origin) for origin in (0,1234) for mode in ('stop','ambiguous'))
        extras.extend(('etr','legacy','0','mode2',etr_descriptor,16000000,origin) for origin in (0,1234))
        cases=[extras[0],*extras[1:17],*extras[-6:]] if a.smoke else extras+cases
    if a.stm32_linked:
        extras=[('link-ip','legacy','0','normal',link_descriptor,16000000,0)]
        extras.extend(('link','rational',rate,mode,link_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in link_firmware if mode not in ('bad-itr','bad-trc'))
        extras.extend(('link','rational','0',mode,link_descriptor,16000000,origin) for origin in (0,1234) for mode in ('stop','bad-itr','bad-trc','trc-stop'))
        extras.extend(('link','legacy','0','update-clock',link_descriptor,16000000,origin) for origin in (0,1234))
        cases=[extras[0],*extras[1:35],*extras[-10:]] if a.smoke else extras+cases
    if a.stm32_usart:
        extras=[('usart-ip','legacy','0','normal',usart_descriptor,16000000,0)]
        extras.extend(('usart','rational',rate,mode,usart_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in usart_firmware if mode not in ('dma','wrong-af'))
        extras.extend(('usart','rational','0',mode,usart_descriptor,16000000,origin) for origin in (0,1234) for mode in ('stop','dma','wrong-af'))
        extras.extend(('usart','legacy','0','n81',usart_descriptor,16000000,origin) for origin in (0,1234))
        cases=[extras[0],*extras[1:7],*extras[-8:]] if a.smoke else extras+cases
    if a.stm32_usart_pair:
        extras=[('pair','rational',rate,mode,pair_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in pair_firmware if mode not in ('ambiguous','wrong-af')]
        extras.extend(('pair','rational','0',mode,pair_descriptor,16000000,origin) for origin in (0,1234) for mode in ('stop','ambiguous','wrong-af'))
        extras.extend(('pair','legacy','0','n81',pair_descriptor,16000000,origin) for origin in (0,1234))
        cases=[*extras[:6],*extras[-8:]] if a.smoke else extras+cases
    if a.peripheral_memory:
        extras=[('memory-bus','legacy','0','normal',usart_descriptor,16000000,0)]
        extras.extend(('peripheral-memory','rational',rate,mode,usart_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in ('normal','stop'))
        extras.extend(('peripheral-memory','rational','0',mode,usart_descriptor,16000000,origin) for origin in (0,1234) for mode in ('bad-bind','omit-invalidate'))
        extras.extend(('peripheral-memory','legacy','0','normal',usart_descriptor,16000000,origin) for origin in (0,1234))
        cases=[extras[0],*extras[1:3],*extras[-6:]] if a.smoke else extras+cases
    if a.stm32_dma:
        extras=[('dma-ip','legacy','0','normal',dma_descriptor,16000000,0)]
        extras.extend(('dma','rational',rate,mode,dma_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in (*dma_firmware,'stop'))
        extras.extend(('dma','legacy','0','pack00',dma_descriptor,16000000,origin) for origin in (0,1234))
        cases=[r for r in extras if r[0]=='dma-ip' or (r[2]=='0' and r[6]==0) or r[1]=='legacy'] if a.smoke else extras+cases
    if a.usart_dma:
        extras=[('peripheral-dma-ip','legacy','0','normal',usart_dma_descriptor,16000000,0)]
        extras.extend(('usart-dma','rational',rate,mode,usart_dma_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in (*usart_dma_firmware,'stop'))
        extras.extend(('usart-dma','legacy','0','direct',usart_dma_descriptor,16000000,origin) for origin in (0,1234))
        cases=[r for r in extras if r[0]=='peripheral-dma-ip' or (r[2]=='0' and r[6]==0) or r[1]=='legacy'] if a.smoke else extras+cases
    names=dict(mcu='checked_mcu_session_test',continuous='checked_cpu_continuous_test',driver='checked_cpu_driver_test',session='checked_cpu_scheduler_test',scheduler='scheduler_test',cold='checked_firmware_loader_test',ipc='checked_firmware_ipc_test',**{'legacy-mcu':'mcu_component_test','file-mcu':'checked_mcu_session_test'})
    names.update({'gpio':'checked_stm32_gpio_test','gpio-ip':'checked_st_gpio_ip_test'})
    names.update({'exti':'checked_stm32_exti_test','exti-ip':'checked_st_exti_ip_test'})
    names.update({'rcc':'checked_stm32_rcc_test','rcc-ip':'checked_st_rcc_ip_test'})
    names.update({'frequency':'checked_cpu_frequency_test'})
    names.update({'clock':'checked_stm32_clock_test','clock-ip':'checked_st_rcc_clock_ip_test'})
    names.update({'timer':'checked_stm32_timer_test','timer-ip':'checked_st_timer_ip_test','tick':'checked_tick_clock_test','tick-oracle':'checked_tick_clock_test'})
    names.update({'pwm':'checked_stm32_pwm_test','pwm-ip':'checked_st_timer_pwm_ip_test'})
    names.update({'capture':'checked_stm32_capture_test','capture-ip':'checked_st_timer_capture_ip_test'})
    names.update({'center':'checked_stm32_center_test','center-ip':'checked_st_timer_center_ip_test'})
    names.update({'slave':'checked_stm32_slave_test','slave-ip':'checked_st_timer_slave_ip_test'})
    names.update({'etr':'checked_stm32_etr_test','etr-ip':'checked_st_timer_etr_ip_test'})
    names.update({'link':'checked_stm32_link_test','link-ip':'checked_st_timer_link_ip_test'})
    names.update({'usart':'checked_stm32_usart_test','usart-ip':'checked_st_usart_ip_test'})
    names.update({'pair':'checked_stm32_usart_pair_test'})
    names.update({'memory-bus':'checked_memory_bus_test','peripheral-memory':'checked_peripheral_memory_test'})
    if a.dma_burst:
        extras=[('dma-burst-ip','legacy','0','normal',dma_descriptor,16000000,0)]
        extras.extend(('dma-burst','rational',rate,mode,dma_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in (*burst_firmware,'stop'))
        extras.extend(('dma-burst','legacy','0','b4-byte',dma_descriptor,16000000,origin) for origin in (0,1234))
        cases=[r for r in extras if r[0]=='dma-burst-ip' or (r[2]=='0' and r[6]==0) or r[1]=='legacy'] if a.smoke else extras+cases
    if a.smoke and a.usart_burst:
        cases=[('peripheral-dma-ip','legacy','0','normal',usart_dma_descriptor,16000000,0)]
        cases.extend(('usart-dma','rational','0',mode,usart_dma_descriptor,16000000,0) for mode in ('mb4','mb8','mb4-circular','mb4-double','stop'))
        cases.extend(('usart-dma','legacy','0','mb4',usart_dma_descriptor,16000000,origin) for origin in (0,1234))
    if a.stm32_f401:
        extras=[('f401-cold','legacy','0','normal',f401_descriptor,16000000,0)]
        extras.extend((kind,clock,rate,'f401',f401_descriptor,16000000,0) for kind in ('gpio','exti') for clock in ('legacy','rational') for rate in ('1','1.5','2','2.5','3','0'))
        cases=[extras[0],next(r for r in extras if r[0]=='gpio' and r[1]=='rational' and r[2]=='0'),next(r for r in extras if r[0]=='exti' and r[1]=='rational' and r[2]=='0')] if a.smoke else extras+cases
        names['f401-cold']='checked_firmware_loader_test'
    if a.stm32_f401_clock:
        extras=[('rcc-limits-ip','legacy','0','normal',f401_clock_descriptor,16000000,0)]
        extras.extend(('f401-clock','rational',rate,mode,f401_clock_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in ('normal','irq','stop','bad-pll','overclock'))
        extras.extend(('f401-clock','legacy','0','normal',f401_clock_descriptor,16000000,origin) for origin in (0,1234))
        cases=[r for r in extras if r[0]=='rcc-limits-ip' or (r[2]=='0' and r[6]==0) or r[1]=='legacy'] if a.smoke else extras+cases
        names.update({'f401-clock':'checked_stm32_clock_test','rcc-limits-ip':'checked_st_rcc_limits_ip_test'})
    if a.stm32_f401_hal:
        extras=[('clock-control-ip','legacy','0','normal',hal_descriptor,16000000,0)]
        extras.extend(('f401-hal','rational',rate,mode,hal_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in ('normal','bad-flash','bad-vos','bad-gpio-byte','bad-flash-byte','stop'))
        extras.extend(('f401-hal','legacy','0','normal',hal_descriptor,16000000,origin) for origin in (0,1234))
        cases=[r for r in extras if r[0]=='clock-control-ip' or (r[2]=='0' and r[6]==0) or r[1]=='legacy'] if a.smoke else extras+cases
        names.update({'f401-hal':'checked_stm32_hal_test','clock-control-ip':'checked_st_clock_control_ip_test'})
    if a.stm32_f401_hal_io:
        extras=[('f401-hal-io','rational',rate,mode,io_descriptor,16000000,origin) for origin in (0,1234) for rate in ('1','1.5','2','2.5','3','0') for mode in ('normal','disconnected','stop')]
        extras.extend(('f401-hal-io','legacy','0','normal',io_descriptor,16000000,origin) for origin in (0,1234))
        cases=[r for r in extras if (r[2]=='0' and r[6]==0) or r[1]=='legacy'] if a.smoke else extras+cases
        names['f401-hal-io']='checked_stm32_hal_io_test'
    names.update({'dma-burst':'checked_stm32_dma_test','dma-burst-ip':'checked_st_dma_burst_ip_test'})
    names.update({'dma':'checked_stm32_dma_test','dma-ip':'checked_st_dma_ip_test'})
    names.update({'usart-dma':'checked_stm32_usart_dma_test','peripheral-dma-ip':'checked_st_dma_peripheral_ip_test'})
    runs=[]
    for kind,clock,rate,mode,descriptor,hz,origin in cases:
        command=[executables[names[kind]]['path']]
        if kind=='f401-hal-io':command+=[str(dll),str(descriptor),str(io_firmware),rate,str(origin),mode]
        elif kind=='f401-hal':command+=[str(dll),str(descriptor),str(hal_firmware.get(mode,hal_firmware['normal'])),rate,str(origin),mode]
        elif kind=='f401-clock':command+=[str(dll),str(descriptor),str(f401_clock_firmware.get(mode,f401_clock_firmware['normal'])),rate,str(origin),'bad-pll' if mode=='overclock' else mode,'84000000','5','50','0']
        elif kind=='dma-burst':command+=[str(dll),str(descriptor),str(burst_firmware.get(mode,burst_firmware['b16-byte'])),rate,str(origin),mode]
        elif kind=='usart-dma':command+=[str(dll),str(descriptor),str(usart_dma_firmware.get(mode,usart_dma_firmware['mb8' if a.usart_burst and mode=='stop' else 'direct'])),rate,str(origin),mode]
        elif kind=='dma':command+=[str(dll),str(descriptor),str(dma_firmware.get(mode,dma_firmware['pack00'])),rate,str(origin),mode]
        elif kind=='peripheral-memory':command+=[str(dll),str(descriptor),str(memory_firmware),rate,str(origin),mode]
        elif kind=='pair':command+=[str(dll),str(descriptor),str(pair_firmware.get(mode,pair_firmware['n81'])),rate,str(origin),mode]
        elif kind=='usart':command+=[str(dll),str(descriptor),str(usart_firmware.get(mode,usart_firmware['n81'])),rate,str(origin),mode]
        elif kind=='link':command+=[str(dll),str(descriptor),str(link_firmware.get(mode,link_firmware['trc-ch1-div1'] if mode=='trc-stop' else link_firmware['update-clock'])),rate,str(origin),mode]
        elif kind=='etr':command+=[str(dll),str(descriptor),str(etr_firmware.get(mode,etr_firmware['mode2'])),rate,str(origin),mode]
        elif kind=='slave':command+=[str(dll),str(descriptor),str(slave_firmware.get(mode,slave_firmware['enc3'])),rate,str(origin),mode]
        elif kind=='center':command+=[str(dll),str(descriptor),str(center_firmware.get(mode,center_firmware['cms1'])),rate,str(origin),mode]
        elif kind=='capture':command+=[str(dll),str(descriptor),str(capture_firmware.get(mode,capture_firmware['normal'])),rate,str(origin),mode]
        elif kind=='pwm':command+=[str(dll),str(descriptor),str(pwm_compare if mode=='compare' else pwm_firmware),rate,str(origin)]+([mode] if mode in ('compare','stop') else [])
        elif kind=='timer':command+=[str(dll),str(descriptor),str(timer_firmware),rate,str(origin)]+(['stop'] if mode=='stop' else [])
        elif kind=='tick-oracle':command+=['oracle']
        elif kind=='clock':command+=[str(dll),str(descriptor),str(clock_irq if mode=='irq' else clock_bad if mode=='bad-pll' else clock_firmware),rate,str(origin)]+([mode] if mode in ('irq','stop','bad-pll') else [])
        elif kind=='frequency':command+=[str(dll),str(descriptor),str(frequency_firmware),rate,str(origin)]+(['unsupported'] if mode=='unsupported' else [])
        elif kind in ('gpio','exti'):
            command+=[str(dll),str(descriptor),str(f401_firmware[kind] if mode=='f401' else exti_firmware if kind=='exti' else firmware),rate,str(hz)]
            if mode=='f401':command+=['5','50']
        elif kind=='rcc':command+=[str(dll),str(descriptor),str(rcc_fault if mode=='bad-clock' else rcc_firmware),rate,str(hz)]+(['bad-clock'] if mode=='bad-clock' else [])
        elif kind=='f401-cold':command+=[str(f401_files['manifest'])]
        elif kind=='cold':command+=[str(file_cases['manifest'])]
        elif kind=='ipc':command+=[str(dll),str(descriptor),str(file_cases['unicodeRaw' if mode=='bin-unicode' else 'raw' if mode=='bin' else 'elf']),rate,str(hz),'bin' if mode=='bin-unicode' else mode]
        elif kind not in ('scheduler','legacy-mcu','gpio-ip','exti-ip','rcc-ip','clock-ip','timer-ip','tick','pwm-ip','capture-ip','center-ip','slave-ip','etr-ip','link-ip','usart-ip','memory-bus','dma-ip','peripheral-dma-ip','dma-burst-ip','rcc-limits-ip','clock-control-ip'):command+=[str(dll),str(descriptor),rate]
        if kind in ('mcu','file-mcu'):command+=[str(hz),str(origin)]+(['bad-width'] if mode=='bad-width' else [])
        if kind=='file-mcu':command+=[mode+'-file',str(file_cases['raw' if mode=='bin' else 'elf'])]
        elif kind=='driver' or mode=='throw':command+=[mode]
        env=os.environ.copy();env['LASECSIMUL_LQEMU_CLOCK']=clock
        try:
            r=subprocess.run(command,cwd=ROOT,env=env,input=a.tick_oracle.read_bytes() if kind=='tick-oracle' else None,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60)
            output=r.stdout;code=r.returncode;timed_out=False
        except subprocess.TimeoutExpired as e:output=e.stdout or b'';code=None;timed_out=True
        log=dist/f'case-{len(runs)}.log';log.write_bytes(output)
        ok=code==0 and (kind in ('scheduler','legacy-mcu','cold','f401-cold','gpio-ip','exti-ip','rcc-ip','clock-ip','timer-ip','tick','tick-oracle','pwm-ip','capture-ip','center-ip','slave-ip','etr-ip','link-ip','usart-ip','memory-bus','dma-ip','peripheral-dma-ip','dma-burst-ip','rcc-limits-ip','clock-control-ip') or (kind=='peripheral-memory' and mode=='bad-bind' and b'binding=refused native=unstarted leases=retired' in output) or b'RCU callbacks drained and thread joined; pending=0' in output)
        runs.append(dict(kind=kind,clock=clock,rate=rate,mode=mode,hz=hz,origin=origin,command=command,passed=ok,
                         returncode=code,timedOut=timed_out,output=output.decode(errors='replace'),logSha256=sha(log)))
        print(kind,clock,rate,mode,'passed' if ok else 'FAILED',flush=True)
    after={str(p.resolve()):sha(p) for folder in object_roots for p in folder.rglob('*.obj')}
    assert all(p.read_bytes()==b for p,b in data.items())
    for name,digest in protected.items():assert sha(name)==digest,name
    assert sha(dll)==lib['dllSha256']
    result=dict(passed=all(r['passed'] for r in runs),runs=runs,sourceBindings=manifest,executables=executables,
                buildCommands=commands,buildDurationsNs=build_durations,sourceZipSha256=sha(dist/'prebuild-sources.zip'),preserved=protected,
                dll=str(dll),dllSha256=sha(dll),smoke=a.smoke,files=a.files,
                fileFixtures={k:str(v) if isinstance(v,Path) else v for k,v in file_cases.items()} if file_cases else None,objects=after,
                unchangedObjects={p:d for p,d in before.items() if after.get(p)==d},
                scope='Explicit owned-image API through actual SimulationSession/McuComponent/modules/pins; M4F, 32-bit module access; file/IPC, GPIO/EXTI, fixed or nominal dynamic RCC, timer/PWM support selected by campaign flags; no full-board, UI or throughput acceptance')
    if a.smoke and a.stm32_f401_hal_io:
        result['stm32F401HalIo']=True
        result['halIoInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',io_descriptor),('firmware',io_firmware)]}
        result['scope']='Focused F401 HAL UART/TIM only; inherited firmware builds omitted, full regression retained separately'
        a.output.write_text(json.dumps(result,indent=2)+'\n');return 0 if result['passed'] else 1
    if a.stm32_gpio:result['gpioFirmware']=dict(path=str(firmware),sha256=sha(firmware));result['stm32GpioOnly']=True
    if a.stm32_exti:result['extiFirmware']=dict(path=str(exti_firmware),sha256=sha(exti_firmware));result['stm32Exti']=True;result['stm32GpioOnly']=False
    if a.stm32_rcc:
        result['rccFirmware']=dict(path=str(rcc_firmware),sha256=sha(rcc_firmware));result['rccFaultFirmware']=dict(path=str(rcc_fault),sha256=sha(rcc_fault));result['stm32RccFixedHsi']=True
    if a.cpu_frequency:result['frequencyFirmware']=dict(path=str(frequency_firmware),sha256=sha(frequency_firmware));result['cpuFrequency']=True
    if a.stm32_clock:
        result['stm32Clock']=True
        result['clockInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in (('descriptor',clock_descriptor),('firmware',clock_firmware),('irqFirmware',clock_irq),('badPllFirmware',clock_bad))}
    if a.stm32_timer:
        result['stm32Timer']=True;result['timerInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in (('descriptor',timer_descriptor),('firmware',timer_firmware),('oracle',a.tick_oracle))}
    if a.stm32_pwm:
        result['stm32Pwm']=True;result['pwmInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in (('descriptor',pwm_descriptor),('firmware',pwm_firmware),('compareFirmware',pwm_compare))}
    if a.stm32_capture:
        result['stm32Capture']=True;result['captureInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',capture_descriptor),*capture_firmware.items()]}
    if a.stm32_center:
        result['stm32Center']=True;result['centerInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',center_descriptor),*center_firmware.items()]}
    if a.stm32_slave:
        result['stm32Slave']=True;result['slaveInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',slave_descriptor),*slave_firmware.items()]}
    if a.stm32_etr:
        result['stm32Etr']=True;result['etrInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',etr_descriptor),*etr_firmware.items()]}
    if a.stm32_linked:
        result['stm32Linked']=True;result['linkInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',link_descriptor),*link_firmware.items()]}
    if a.stm32_usart:
        result['stm32Usart']=True;result['usartInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',usart_descriptor),*usart_firmware.items()]}
    if a.stm32_usart_pair:
        result['stm32UsartPair']=True;result['pairInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',pair_descriptor),*pair_firmware.items()]}
    if a.peripheral_memory:
        result['peripheralMemory']=True;result['peripheralMemoryFirmware']=dict(path=str(memory_firmware),sha256=sha(memory_firmware))
    if a.stm32_dma:
        result['stm32Dma']=True;result['dmaInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',dma_descriptor),*dma_firmware.items()]}
    if a.stm32_f401_hal:
        result['stm32F401Hal']=True;result['halInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',hal_descriptor),*hal_firmware.items()]}
    if a.stm32_f401_clock:
        result['stm32F401Clock']=True;result['f401ClockInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',f401_clock_descriptor),*f401_clock_firmware.items()]}
    if a.stm32_f401:
        result['stm32F401']=True;result['f401Inputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',f401_descriptor),*f401_firmware.items()]};result['f401Loader']={key:str(value) if isinstance(value,Path) else value for key,value in f401_files.items()}
    if a.dma_burst:
        result['dmaBurst']=True;result['burstInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',dma_descriptor),*burst_firmware.items()]}
    if a.usart_dma:
        result['usartDma']=True;result['usartDmaInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',usart_dma_descriptor),*usart_dma_firmware.items()]}
    if a.stm32_f401_hal_io:
        result['stm32F401HalIo']=True;result['halIoInputs']={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',io_descriptor),('firmware',io_firmware)]}
    a.output.write_text(json.dumps(result,indent=2)+'\n');return 0 if result['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
