"""Core cold-loader campaign, with optional AVR checked/Scheduler execution.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
import re
from pathlib import Path
import shutil
import struct
import subprocess
import sys

from test_service_api import ROOT, sha, save, vc_environment
from checked_firmware_fixtures import fixtures


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--avr-checked', action='store_true', help='Also build/run the opt-in checked AVR experiment')
    parser.add_argument('--arm-provider', type=Path, help='Pinned existing ARM DLL for fresh-host interoperability regressions')
    parser.add_argument('--legacy-avr-provider', type=Path, help='Existing v1 planning DLL without interrupt receipts, for refusal/compatibility')
    parser.add_argument('--reuse-builds', type=Path, help='Prior isolated output; reuse matching CMake projects/caches, recording object identities')
    parser.add_argument('--jobs',type=int,default=2)
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    names = ['core/src/mcu/lqemu/CheckedFirmwareLoader.cpp',
             'core/src/mcu/CheckedFirmwareLoader.hpp', 'core/src/mcu/CheckedFirmware.hpp',
             'core/test/core/mcu/CheckedFirmwareLoaderTest.cpp',
             'engine/tools/compile_chip.py', 'engine/tests/chip_compiler_test.py',
             'engine/tests/fixtures/avr_crt.c', 'engine/CMakeLists.txt']
    tracked = subprocess.check_output(['git', 'ls-files', 'engine', 'core/src', 'core/include'], cwd=ROOT, text=True).splitlines()
    names += [name for name in tracked if Path(name).suffix in ('.c', '.cpp', '.h', '.hpp', '.py', '.xml')]
    names += ['engine/tests/avr_word_move_test.c','engine/tests/avr_logic_test.c','engine/tests/fixtures/avr_logic.c']
    names += ['engine/tests/avr_indirect_test.c','engine/tests/fixtures/avr_indirect.c']
    names += ['engine/tests/avr_skip_test.c']
    names += ['engine/tests/avr_indirect_flow_test.c']
    names += ['engine/tests/avr_timer1_test.c','engine/cpu/avr/timer1.c','engine/cpu/avr/timer1.h']
    names += ['engine/tests/avr_timer2_test.c','engine/cpu/avr/timer2.c','engine/cpu/avr/timer2.h']
    names += ['engine/tests/avr_adc32u4_test.c','engine/tests/avr_adc_test.c','engine/cpu/avr/adc.c','engine/cpu/avr/adc.h']
    names += ['engine/tests/avr_usart_test.c','engine/cpu/avr/usart.c','engine/cpu/avr/usart.h']
    names += ['engine/tests/avr_unary_test.c']
    names += ['engine/tests/avr_timer4_test.c','engine/cpu/avr/timer4.c','engine/cpu/avr/timer4.h']
    names += ['engine/chips/'+model+'-16mhz-cpu.xml' for model in ('atmega328p', 'atmega32u4')]
    if args.avr_checked:
        names += ['engine/cpu/avr/checked.c', 'engine/cpu/avr/exports.def', 'engine/tests/avr_checked_test.cpp',
                  'core/test/core/mcu/CheckedAvrExecutionTest.cpp','engine/cpu/include/lqemu/cpu_step.h',
                  'engine/cpu/include/lqemu/cpu_step_events.h','core/src/mcu/lqemu/CheckedIrqAcceptance.hpp',
                  'engine/tests/avr_step_test.cpp','core/test/core/mcu/CheckedAvrSchedulerTest.cpp',
                  'core/test/core/mcu/CheckedCpuSchedulerTest.cpp','core/test/core/mcu/CheckedCpuContinuousTest.cpp']
    names += ['engine/integration/qemu-static/' + name for name in
              ('test_avr_loader.py', 'checked_firmware_fixtures.py', 'test_service_api.py')]
    inputs = {str(ROOT / name): sha(ROOT / name) for name in names}
    save(out / 'inputs.json', inputs)
    env = dict(os.environ)
    prefix = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'
    env['PATH'] = prefix + env['PATH']
    tool_inputs = {}
    if args.arm_provider:
        args.arm_provider=args.arm_provider.resolve()
        tool_inputs[str(args.arm_provider)]=sha(args.arm_provider)
    if args.legacy_avr_provider:
        args.legacy_avr_provider=args.legacy_avr_provider.resolve()
        tool_inputs[str(args.legacy_avr_provider)]=sha(args.legacy_avr_provider)
    for tool in ('avr-gcc', 'avr-readelf', 'avr-objcopy', 'avr-objdump', 'gcc', 'g++', 'cmake', 'ninja'):
        path = shutil.which(tool, path=env['PATH'])
        assert path, tool
        tool_inputs[path] = sha(path)
    commands = []
    artifacts = {}

    def run(name, cmd, environment=env, expected=0):
        cmd = list(cmd)
        cmd[0] = shutil.which(cmd[0], path=environment['PATH']) or cmd[0]
        with (out / (name + '.log')).open('wb') as log:
            result = subprocess.run(cmd, cwd=ROOT, env=environment, stdout=log,
                                    stderr=subprocess.STDOUT, timeout=300)
        commands.append(dict(name=name, command=cmd, returncode=result.returncode, expected=expected))
        save(out / 'commands.json', commands)
        assert result.returncode == expected, name

    def descriptor(model, source=None):
        target = out / (model + '.lqchip')
        run('descriptor-' + model, [sys.executable, str(ROOT / 'engine/tools/compile_chip.py'),
            str(source or ROOT / ('engine/chips/' + model + '.xml')), '--format', '3', '--output', str(target)])
        artifacts[str(target)] = sha(target)
        return target

    arm = descriptor('stm32f405')
    arm_cases = fixtures(out / 'arm', arm)
    cases = []
    for model in ('atmega328p', 'atmega32u4'):
        desc = descriptor(model + '-16mhz-cpu')
        elf = out / (model + '.elf')
        binary = out / (model + '.bin')
        run(model + '-compile', ['avr-gcc', '-mmcu=' + model, '-Os',
            str(ROOT / 'engine/tests/fixtures/avr_crt.c'), '-o', str(elf)])
        run(model + '-headers', ['avr-readelf', '-h', '-l', str(elf)])
        run(model + '-binary', ['avr-objcopy', '-O', 'binary', str(elf), str(binary)])
        if args.avr_checked:
            gpio = out / (model + '-gpio.elf')
            run(model+'-gpio-compile', ['avr-gcc', '-mmcu='+model, '-Os',
                str(ROOT/'engine/tests/fixtures/avr_gpio.c'), '-o', str(gpio)])
            artifacts[str(gpio)] = sha(gpio)
            logical=out/(model+'-logic.elf')
            run(model+'-logic-compile',['avr-gcc','-mmcu='+model,'-Os',str(ROOT/'engine/tests/fixtures/avr_logic.c'),'-o',str(logical)])
            run(model+'-logic-symbols',['avr-readelf','-s',str(logical)])
            symbols=(out/(model+'-logic-symbols.log')).read_text()
            assert '00800100' in next(line for line in symbols.splitlines() if line.rstrip().endswith(' inputs'))
            assert '00800102' in next(line for line in symbols.splitlines() if line.rstrip().endswith(' results'))
            # Only the own function is disassembled; no CRT/vendor listing.
            run(model+'-logic-own-disassembly',['avr-objdump','-d','--disassemble=transform',str(logical)])
            disassembly=(out/(model+'-logic-own-disassembly.log')).read_text()
            for mnemonic in ('and','or','eor','andi','ori','com','swap'):assert re.search(r'\t'+mnemonic+r'\s',disassembly),mnemonic
            artifacts[str(logical)]=sha(logical)
            indirect=out/(model+'-indirect.elf')
            run(model+'-indirect-compile',['avr-gcc','-mmcu='+model,'-Os',str(ROOT/'engine/tests/fixtures/avr_indirect.c'),'-o',str(indirect)])
            run(model+'-indirect-symbols',['avr-readelf','-s',str(indirect)])
            symbols=(out/(model+'-indirect-symbols.log')).read_text()
            assert '00800100' in next(line for line in symbols.splitlines() if line.rstrip().endswith(' outputs'))
            assert '00800109' in next(line for line in symbols.splitlines() if line.rstrip().endswith(' inputs'))
            run(model+'-indirect-own-disassembly',['avr-objdump','-d','--disassemble=transform',str(indirect)])
            listing=(out/(model+'-indirect-own-disassembly.log')).read_text()
            for instruction in (r'ld\s+r\d+, X',r'st\s+X, r\d+',r'ldd\s+r\d+, Y\+63',r'std\s+Y\+63, r\d+'):
                assert re.search(instruction,listing),instruction
            artifacts[str(indirect)]=sha(indirect)
        data = elf.read_bytes()
        ph = struct.unpack_from('<I', data, 28)[0]
        count = struct.unpack_from('<H', data, 44)[0]
        probes = []
        for i in range(count):
            typ, off, vma, lma, files, size, flags, align = struct.unpack_from('<8I', data, ph + 32*i)
            if typ != 1 or not size:
                continue
            if files:
                probes.append(dict(address=lma, bytes=list(data[off:off+files])))
            if vma >= 0x800100:
                probes.append(dict(address=vma, bytes=[0]*size))
        ram_size = 2560 if model == 'atmega32u4' else 2048
        probes.append(dict(address=0x800100+ram_size-1, bytes=[0]))

        def add(label, payload, valid=False, **fields):
            path = out / (model + '-' + label)
            path.write_bytes(payload)
            cases.append(dict(file=str(path), descriptor=str(desc), valid=valid,
                              model=model, probes=probes, **fields))

        add('real.elf', data, True)
        add('raw.bin', binary.read_bytes(), True)
        for label, at, value, fmt in (
            ('machine', 18, 40, 'H'), ('architecture', 36, 6, 'I'),
            ('entry', 24, 2, 'I'), ('dynamic', ph, 2, 'I'),
            ('odd-text', ph+16, 1, 'I'), ('relocated-text', ph+12, 2, 'I'),
            ('odd-vma', ph+8, 1, 'I'), ('non-executable-reset', ph+24, 4, 'I'),
            ('flash-overflow', ph+20, 32770, 'I'),
            ('sram-overflow', ph+32+20, ram_size+1, 'I')):
            changed = bytearray(data)
            struct.pack_into('<'+fmt, changed, at, value)
            add(label + '.elf', changed)
        add('odd.bin', b'\0\0\0')
        add('short.bin', b'\0')
        add('base.bin', binary.read_bytes(), base=2)
        add('memory-budget.bin', binary.read_bytes(), memoryLimit=1024)
        add('file-budget.elf', data, fileLimit=16)
        cases.append(dict(file=str(elf), descriptor=str(arm), valid=False))
        cases.append(dict(file=str(arm_cases['elf']), descriptor=str(desc), valid=False))
        # Well-formed descriptors with wrong chip geometry must be refused.
        xml = (ROOT / ('engine/chips/' + model + '-16mhz-cpu.xml')).read_text(encoding='utf-8')
        for label, before, after in [('ram', 'size="'+str(ram_size)+'"', 'size="4096"'),
                                     ('clock', 'reset-hz="16000000"', 'reset-hz="8000000"')]:
            path = out / (model+'-'+label+'.xml')
            path.write_text(xml.replace(before, after), encoding='utf-8')
            wrong = descriptor(model+'-'+label, path)
            cases.append(dict(file=str(elf), descriptor=str(wrong), valid=False))
        artifacts.update({str(p): sha(p) for p in (elf, binary)})
    manifest = out / 'avr-cases.json'
    save(manifest, dict(descriptor=str(arm), cases=cases))
    project = out / 'project'
    project.mkdir()
    cmake = '''cmake_minimum_required(VERSION 3.20)
project(loader_gate C CXX)
set(CMAKE_CXX_STANDARD 20)
enable_testing()
add_subdirectory("@ROOT@/engine" engine)
add_executable(loader "@ROOT@/core/src/mcu/lqemu/CheckedFirmwareLoader.cpp"
  "@ROOT@/core/test/core/mcu/CheckedFirmwareLoaderTest.cpp")
target_include_directories(loader PRIVATE "@ROOT@/core/src" "@ROOT@/core/build/_deps/nlohmann_json-src/include")
target_link_libraries(loader PRIVATE lqemu_chip_memory)
if(LQEMU_WITH_AVR_CHECKED_EXPERIMENT)
  add_executable(avr_execution "@ROOT@/core/src/mcu/lqemu/CheckedFirmwareLoader.cpp"
    "@ROOT@/core/test/core/mcu/CheckedAvrExecutionTest.cpp")
  target_include_directories(avr_execution PRIVATE "@ROOT@/core/src" "@ROOT@/engine/cpu/avr")
  target_link_libraries(avr_execution PRIVATE lqemu_cpu lqemu_chip_memory ${CMAKE_DL_LIBS})
  add_library(planned_core_host STATIC
    "@ROOT@/core/src/mcu/lqemu/CheckedCpuSession.cpp"
    "@ROOT@/core/src/mcu/lqemu/CheckedCpuService.cpp"
    "@ROOT@/core/src/mcu/lqemu/CheckedCpuScheduler.cpp"
    "@ROOT@/core/src/simulation/Scheduler.cpp")
  target_include_directories(planned_core_host PUBLIC "@ROOT@/core/src" "@ROOT@/core/include"
    "@ROOT@/core/build/_deps/eigen-src")
  target_link_libraries(planned_core_host PUBLIC lqemu_cpu lqemu_time lqemu_chip)
  add_executable(avr_scheduler "@ROOT@/core/test/core/mcu/CheckedAvrSchedulerTest.cpp")
  target_link_libraries(avr_scheduler PRIVATE planned_core_host)
  foreach(test Scheduler Continuous)
    add_executable(arm_${test} "@ROOT@/core/test/core/mcu/CheckedCpu${test}Test.cpp")
    target_link_libraries(arm_${test} PRIVATE planned_core_host)
    if(MINGW)
      target_link_options(arm_${test} PRIVATE -municode)
    endif()
  endforeach()
endif()
'''.replace('@ROOT@', ROOT.as_posix())
    (project / 'CMakeLists.txt').write_text(cmake, encoding='utf-8')
    negative_controls=0;builds={}
    for compiler in ('gcc', 'msvc'):
        host_env = vc_environment() if compiler == 'msvc' else dict(env)
        host_env['PATH'] = prefix + host_env['PATH']
        cc = shutil.which('cl', path=host_env['PATH']) if compiler == 'msvc' else shutil.which('gcc', path=host_env['PATH'])
        cxx = cc if compiler == 'msvc' else shutil.which('g++', path=host_env['PATH'])
        build = out / ('build-' + compiler);compile_project=project;before_objects={}
        if args.reuse_builds and (args.reuse_builds/('build-'+compiler)/'CMakeCache.txt').is_file():
            compile_project=args.reuse_builds.resolve()/'project'
            assert (compile_project/'CMakeLists.txt').read_text(encoding='utf-8')==cmake
            build=args.reuse_builds.resolve()/('build-'+compiler)
            before_objects={str(p):sha(p) for p in build.rglob('*.obj')}
        builds[compiler]=dict(path=str(build),reused=bool(before_objects),beforeObjects=before_objects)
        tool_inputs[cc]=sha(cc);tool_inputs[cxx]=sha(cxx)
        run(compiler+'-configure', ['cmake', '-S', str(compile_project), '-B', str(build), '-G', 'Ninja',
            '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_C_COMPILER='+cc, '-DCMAKE_CXX_COMPILER='+cxx,
            '-DLQEMU_WITH_AVR_CHECKED_EXPERIMENT='+('ON' if args.avr_checked else 'OFF')], host_env)
        assert args.jobs>0
        run(compiler+'-build', ['cmake', '--build', str(build), '-j', str(args.jobs)], host_env)
        builds[compiler]['unchangedObjects']=sum(sha(p)==h for p,h in before_objects.items())
        run(compiler+'-portable', ['ctest', '--test-dir', str(build), '--output-on-failure'], host_env)
        exe = build / 'loader.exe'
        run(compiler+'-avr', [str(exe), str(manifest)], host_env)
        run(compiler+'-arm', [str(exe), str(arm_cases['manifest'])], host_env)
        artifacts[str(exe)] = sha(exe)
        if args.avr_checked:
            client=build/'avr_execution.exe';library=build/'engine/lqemu-cpu-avr.dll'
            for model in ('atmega328p', 'atmega32u4'):
                for payload in ('crt', 'gpio','logic','indirect'):
                    firmware=out/(model+('-'+payload if payload!='crt' else '')+'.elf')
                    cmd=[str(client),str(out/(model+'-16mhz-cpu.lqchip')),str(firmware),model,payload]
                    for route in ('static','dll'):
                        run(compiler+'-'+model+'-'+payload+'-'+route,cmd+([str(library)] if route=='dll' else []),host_env)
            artifacts.update({str(p):sha(p) for p in (client,library,build/'engine/avr_checked_test.exe')})
            for model in ('atmega328p', 'atmega32u4'):
                for mode in ('rc','odd','irq','cancel'):
                    for rate in ('1','1.5','2','2.5','3','0','switch'):
                        run(compiler+'-scheduler-'+model+'-'+mode+'-'+rate,
                            [str(build/'avr_scheduler.exe'),str(library),str(out/(model+'-16mhz-cpu.lqchip')),model,mode,rate],host_env)
            artifacts.update({str(p):sha(p) for p in (build/'avr_scheduler.exe',build/'engine/avr_step_test.exe')})
            if args.legacy_avr_provider:
                for model in ('atmega328p','atmega32u4'):
                    run(compiler+'-missing-receipt-'+model,[str(build/'avr_scheduler.exe'),str(args.legacy_avr_provider),str(out/(model+'-16mhz-cpu.lqchip')),model,'missing','0'],host_env)
                    run(compiler+'-legacy-api-'+model,[str(client),str(out/(model+'-16mhz-cpu.lqchip')),str(out/(model+'.elf')),model,'crt',str(args.legacy_avr_provider)],host_env)
            if args.arm_provider:
                for clock,rates in [('rational',('1','1.5','2','2.5','3','0')),('legacy',('1',))]:
                    arm_env=dict(host_env);arm_env['LASECSIMUL_LQEMU_CLOCK']=clock
                    for rate in rates:
                        for test in ('Scheduler','Continuous'):
                            cmd=[str(build/('arm_'+test+'.exe')),str(args.arm_provider),str(arm),rate]
                            run(compiler+'-arm-'+test+'-'+clock+'-'+rate,cmd,arm_env)
                            if test=='Scheduler':run(compiler+'-arm-'+test+'-throw-'+clock+'-'+rate,cmd+['throw'],arm_env)
            # Link a mutated provider ahead of the original static archive. The
            # unchanged ABI test must reject semantic defects, not compiler errors.
            source=(ROOT/'engine/cpu/avr/checked.c').read_text(encoding='utf-8')
            variants={
                'io-permission-mask':('(cpu->io_access[address-IO_FIRST]&access)',
                    '((void)access,cpu->io_access[address-IO_FIRST]!=0)'),
                'io-partial-overlap':('for(unsigned i=0;i<size;++i)if(cpu->io_access[first+i])return -EEXIST;',
                    'for(unsigned i=0;i<size;++i){if(cpu->io_access[first+i])return -EEXIST;cpu->io_access[first+i]=(uint8_t)access;}'),
                'pc-words':('answer.result.pc=2u*cpu->core.pc;cpu->busy=false;*out=answer;return status;',
                    'answer.result.pc=cpu->core.pc;cpu->busy=false;*out=answer;return status;'),
                'io-no-yield':('if(cpu->core.io_events!=io){answer.result.stop=LQ_STOP_EXIT;take(&cpu->exit_requested);break;}',
                    'if(cpu->core.io_events!=io){(void)io;}'),
                'irq-no-level':('cpu->core.irq_pending|=cpu->levels;', 'cpu->core.irq_pending|=0;'),
                'exit-ignored':('if(take(&cpu->exit_requested)){answer.result.stop=LQ_STOP_EXIT;break;}',
                    'if(take(&cpu->exit_requested)){answer.result.stop=LQ_STOP_BUDGET;}'),
                'counter-owner':('int status=guard(cpu);if(status)return status;\n    if(!out)return -EINVAL;\n    if(!cpu->initialized)return -EBUSY;\n    *out=cpu->core.cycles;',
                    'int status=guard(cpu);if(status && status!=-EPERM)return status;\n    if(!out)return -EINVAL;\n    if(!cpu->initialized)return -EBUSY;\n    *out=cpu->core.cycles;'),
                'phase-early':('cpu->prepared=prepared;cpu->plan=plan;',
                    'unsigned used=0;(void)lq_avr_prototype_step(&cpu->core,cpu->flash,cpu->profile->flash_bytes,cycles,&used);cpu->prepared=prepared;cpu->plan=plan;'),
                'phase-late-irq':('LqAvrPrototype candidate=cpu->prepared;unsigned used=0;',
                    'LqAvrPrototype candidate=cpu->prepared;candidate.irq_pending=cpu->levels;unsigned used=0;'),
                'phase-receipt-missing':('cpu->completed_irq=accepted_irq;',
                    'cpu->completed_irq=LQ_CPU_STEP_NO_IRQ;(void)accepted_irq;'),
                'phase-receipt-current':('cpu->completed_irq=accepted_irq;',
                    'cpu->completed_irq=cpu->levels?0:LQ_CPU_STEP_NO_IRQ;(void)accepted_irq;'),
                'phase-receipt-early':('cpu->planning=true;*out=plan;return 0;',
                    'cpu->planning=true;cpu->completed_token=plan.token;cpu->completed_irq=LQ_CPU_STEP_NO_IRQ;*out=plan;return 0;')}
            for label,(before,after) in variants.items():
                assert source.count(before)==1,label
                variant=out/(compiler+'-'+label+'.c');variant.write_text(source.replace(before,after),encoding='utf-8')
                obj=out/(compiler+'-'+label+'.obj');exe=out/(compiler+'-'+label+'.exe')
                includes=[str(ROOT/p) for p in ('engine/cpu/include','engine/chips/include','engine/cpu/avr')]
                test_name='avr_step_test' if label.startswith('phase-') else 'avr_checked_test'
                test_object=build/('engine/CMakeFiles/'+test_name+'.dir/tests/'+test_name+'.cpp.obj')
                if compiler=='gcc':
                    compile_cmd=[cc,'-std=c11','-Wall','-Wextra','-Werror','-O2',*['-I'+p for p in includes],'-c',str(variant),'-o',str(obj)]
                    link_cmd=[cxx,str(test_object),str(obj),
                        *[str(build/('engine/lib'+p+'.a')) for p in ('lqemu_cpu','lqemu_avr_prototype','lqemu_chip')],'-o',str(exe)]
                else:
                    compile_cmd=[cc,'/nologo','/std:c11','/W4','/WX','/MD','/O2',*['/I'+p for p in includes],'/c',str(variant),'/Fo'+str(obj)]
                    link_cmd=[cxx,'/nologo','/MD',str(test_object),str(obj),
                        *[str(build/('engine/'+p+'.lib')) for p in ('lqemu_cpu','lqemu_avr_prototype','lqemu_chip')],'/Fe'+str(exe)]
                run(compiler+'-negative-'+label+'-compile',compile_cmd,host_env)
                run(compiler+'-negative-'+label+'-link',link_cmd,host_env)
                run(compiler+'-negative-'+label,[str(exe),str(out/'atmega328p-16mhz-cpu.lqchip'),'atmega328p'],host_env,expected=1)
                negative_controls+=1
                artifacts.update({str(p):sha(p) for p in (variant,obj,exe)})
    for name, digest in {**inputs, **tool_inputs, **artifacts}.items():
        assert sha(name) == digest, name
    save(out / 'report.json', dict(passed=True, inputs=inputs, tools=tool_inputs, artifacts=artifacts,builds=builds,
         commands=commands, avrValid=sum(c['valid'] for c in cases),
         avrRefused=sum(not c['valid'] for c in cases),
         armValid=arm_cases['valid'], armRefused=arm_cases['refused'],
         checkedExperiment=args.avr_checked, negativeControls=negative_controls,
         checkedCrtExecutions=38912 if args.avr_checked else 0,
         checkedGpioExecutions=152 if args.avr_checked else 0,
         checkedLogicExecutions=38912 if args.avr_checked else 0,
         checkedIndirectExecutions=38912 if args.avr_checked else 0,
         plannedSchedulerExecutions=112 if args.avr_checked else 0,
         armHostRegressions=42 if args.avr_checked and args.arm_provider else 0,
         armProvider=str(args.arm_provider) if args.arm_provider else None, boardRuntimeSupport=False))
    print(json.dumps(dict(passed=True, output=str(out))))


if __name__ == '__main__':
    main()
