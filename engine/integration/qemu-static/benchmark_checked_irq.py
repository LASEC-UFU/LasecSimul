"""Functional-first IRQ baseline of the checked/Core composition, not legacy QEMU.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,re,shlex,shutil,statistics,subprocess,time
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment
from test_context_retirement import verify as verify_native

def tokens(text):
    return [value[1:-1] if value.startswith('"') and value.endswith('"') else value
            for value in shlex.split(text,posix=False)]

def main():
    if not __debug__:raise SystemExit('Benchmark verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    accepted=p.add_mutually_exclusive_group(required=True)
    accepted.add_argument('--accepted',type=Path,help='Legacy accepted Core epoch directory')
    accepted.add_argument('--core-manifest',type=Path,help='Verified current complete Core campaign report')
    p.add_argument('--native-manifest',type=Path,help='Verify native source/object/dependency closure before and after measuring')
    p.add_argument('--idle-horizon',choices=('0','1'),default='1')
    p.add_argument('--empty-pump',choices=('0','1'),default='0')
    p.add_argument('--discrete-admission-candidate',action='store_true',
                   help='Private same-time MMIO admission experiment; not production promotion')
    p.add_argument('--future-write-admission-candidate',action='store_true',
                   help='Private bounded future-write staging experiment; not production promotion')
    p.add_argument('--split-mmio-admission-candidate',action='store_true',
                   help='Private split read/write bounds with per-instruction staged writes; not production promotion')
    for name in ('descriptor','library','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--smoke',action='store_true');p.add_argument('--duration-ms',type=int,default=500)
    a=p.parse_args();a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False)
    manifest=a.core_manifest if a.core_manifest else a.accepted/'epoch.json'
    epoch=json.loads(manifest.read_text(encoding='utf-8'))
    if a.core_manifest:
        assert epoch['passed'] and Path(epoch['build']).is_dir()
        assert all(group in epoch for group in ('inputs','protected','artifacts'))
    native=json.loads(a.native_manifest.read_text()) if a.native_manifest else None
    if native:
        assert native['passed'] and a.library.resolve()==Path(native['provider']).resolve()
    def verify():
        if not a.core_manifest:
            for name,digest in epoch['sources'].items():assert sha(ROOT/name)==digest,name
        for group in (('inputs','external','protected','tools','artifacts') if a.core_manifest else ('external','protected')):
            for name,digest in epoch.get(group,{}).items():assert sha(name)==digest,name
        if native:verify_native(native)
    verify();build=Path(epoch['build']) if a.core_manifest else a.accepted/'build';commands=[]
    source=ROOT/'engine/tests/core_checked_irq_bench.cpp';firmware=ROOT/'engine/benchmarks/firmware/stm32/checked_irq.S'
    objects=sorted((build/'CMakeFiles/lasecsimul_test_common.dir/Release').rglob('*.obj'))
    ninja_file=build/'CMakeFiles/impl-Release.ninja' if (build/'CMakeFiles/impl-Release.ninja').is_file() else build/'build.ninja'
    ninja=ninja_file.read_text(encoding='utf-8')
    target=next(name for name in ('checked_mcu_group_test','checked_xtensa_gpio_test','checked_xtensa_dual_mcu_test')
                if any(line.startswith('build Release\\'+name+'.exe:') for line in ninja.splitlines()))
    edge=next(line for line in ninja.splitlines() if line.startswith('build Release\\'+target+'.exe:'))
    section=edge+'\n'+ninja.split(edge,1)[1].split('\nbuild ')[0]
    expected=re.findall(r'CMakeFiles\\lasecsimul_test_common.dir\\[^ ]+\.obj',section.splitlines()[0])
    assert len(objects)==len(expected)==80 and {str(path.relative_to(build)) for path in objects}==set(expected)
    checked_lib=build/'Release/lqemu_checked_host.lib' if (build/'Release/lqemu_checked_host.lib').is_file() else build/'lqemu_checked_host.lib'
    paths=[*objects,ninja_file,checked_lib,source,firmware,a.library,a.descriptor,manifest,Path(__file__).resolve()]
    if a.native_manifest:paths.append(a.native_manifest)
    inputs={str(path.resolve()):sha(path) for path in paths};artifacts={}
    for path in (source,firmware,Path(__file__).resolve()):shutil.copyfile(path,a.output/(path.name+'.txt'))
    env=vc_environment()
    for key in list(env):
        if key.startswith(('LQEMU_TEST_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON=a.idle_horizon,LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP=a.empty_pump)
    if a.discrete_admission_candidate or a.future_write_admission_candidate or a.split_mmio_admission_candidate:
        env['LASECSIMUL_LQEMU_DISCRETE_ADMISSION']='1'
    settings={key:value for key,value in env.items() if key.startswith('LASECSIMUL_LQEMU_')}
    cc=Path(shutil.which('cl',path=env['PATH']));arm=Path('C:/SourceCode/tools/msys64/ucrt64/bin/arm-none-eabi-gcc.exe')
    for path in (cc,arm):inputs[str(path.resolve())]=sha(path)
    save(a.output/'inputs.json',inputs);exe=a.output/'benchmark.exe'
    def run(cmd,name,allowed=(0,),timeout=180):
        start=time.monotonic();row=dict(name=name,command=[str(v) for v in cmd],environment=settings,expected=list(allowed));commands.append(row);save(a.output/'commands.json',commands)
        with (a.output/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=timeout)
        row.update(returncode=r.returncode,seconds=time.monotonic()-start,log=name+'.log',logSha256=sha(a.output/(name+'.log')));save(a.output/'commands.json',commands)
        assert r.returncode in allowed,(name,r.returncode);return (a.output/(name+'.log')).read_text(encoding='utf-8',errors='replace')
    inc=[ROOT/path for path in ('core/src','core/include','core/build/_deps/eigen-src','core/build/_deps/nlohmann_json-src/include')]
    link_libs=[lib for lib in section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split()
               if not lib.endswith('lqemu_checked_host.lib')]
    run([str(cc),'/nologo','/std:c++20','/EHsc','/O2','/MD','/DNOMINMAX',*['/I'+str(path) for path in inc],str(source),
         '/Fo'+str(a.output)+'/', '/Fe'+str(exe),*map(str,objects),str(checked_lib),*link_libs],'build-host')
    candidate_object=None
    if a.discrete_admission_candidate or a.future_write_admission_candidate or a.split_mmio_admission_candidate:
        component=ROOT/'core/src/mcu/lqemu/McuComponentChecked.cpp'
        body=component.read_text(encoding='utf-8')
        old='4096,lqemu::CheckedCpuScheduler::Inputs::Continuous,true'
        assert body.count(old)==1
        candidate_source=a.output/'McuComponentChecked.discrete-admission.cpp'
        candidate_source.write_text(body.replace(old,'4096,lqemu::CheckedCpuScheduler::Inputs::Discrete,true'),encoding='utf-8')
        rows=json.loads((build/'compile_commands.json').read_text(encoding='utf-8'))
        compile_row=next(row for row in rows if Path(row['file']).resolve()==component.resolve() and 'CMAKE_INTDIR=\\"Release\\"' in row['command'])
        compile_cmd=tokens(compile_row['command']);candidate_object=a.output/'McuComponentChecked.discrete-admission.obj'
        compile_cmd[-1]=str(candidate_source)
        compile_cmd=['/Fo'+str(candidate_object) if value.startswith('/Fo') else
                     '/Fd'+str(a.output/'McuComponentChecked.discrete-admission.pdb') if value.startswith('/Fd') else value
                     for value in compile_cmd]
        compile_cmd.insert(1,'/I'+str(component.parent))
        run(compile_cmd,'build-discrete-admission-candidate')
        inputs[str(component.resolve())]=sha(component)
        artifacts[str(candidate_source.resolve())]=sha(candidate_source)
        artifacts[str(candidate_object.resolve())]=sha(candidate_object)
        candidate_scheduler_object=None
        if a.future_write_admission_candidate or a.split_mmio_admission_candidate:
            scheduler=ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp'
            if a.future_write_admission_candidate:
                scheduler_body=scheduler.read_text(encoding='utf-8')
                write_guard='if(m_discreteAdmission && ns>m_scheduler.nowNs())throw std::logic_error("unsettled checked MMIO write");'
                budget_guard='if(accepted>UINT64_MAX-m_result.cycles)throw std::overflow_error("checked admission counter overflow");'
                admitted_units='const uint64_t allowed=m_result.cycles+accepted-1;'
                assert scheduler_body.count(write_guard)==1 and scheduler_body.count(budget_guard)==1 and scheduler_body.count(admitted_units)==1
                scheduler_body=scheduler_body.replace(write_guard,'')
                scheduler_body=scheduler_body.replace(budget_guard,'if(budget>UINT64_MAX-m_result.cycles)throw std::overflow_error("checked admission counter overflow");')
                scheduler_body=scheduler_body.replace(admitted_units,'const uint64_t allowed=m_result.cycles+budget;')
                scheduler_source=a.output/'CheckedCpuScheduler.future-mmio.cpp'
                scheduler_source.write_text(scheduler_body,encoding='utf-8')
            else:
                scheduler_source=scheduler
            scheduler_rows=json.loads((build/'compile_commands.json').read_text(encoding='utf-8'))
            scheduler_row=next(row for row in scheduler_rows if Path(row['file']).resolve()==scheduler.resolve() and 'CMAKE_INTDIR=\\"Release\\"' in row['command'])
            scheduler_cmd=tokens(scheduler_row['command']);candidate_scheduler_object=a.output/('CheckedCpuScheduler.split-mmio.obj' if a.split_mmio_admission_candidate else 'CheckedCpuScheduler.future-mmio.obj')
            scheduler_cmd[-1]=str(scheduler_source)
            scheduler_cmd=['/Fo'+str(candidate_scheduler_object) if value.startswith('/Fo') else
                           '/Fd'+str(a.output/'CheckedCpuScheduler.candidate.pdb') if value.startswith('/Fd') else value
                           for value in scheduler_cmd]
            scheduler_cmd.insert(1,'/I'+str(scheduler.parent))
            run(scheduler_cmd,'build-future-mmio-scheduler-candidate')
            inputs[str(scheduler.resolve())]=sha(scheduler)
            artifacts[str(scheduler_source.resolve())]=sha(scheduler_source)
            artifacts[str(candidate_scheduler_object.resolve())]=sha(candidate_scheduler_object)
        exe=a.output/'benchmark-discrete-admission.exe'
        candidate_objects=[str(candidate_object)]
        if candidate_scheduler_object:candidate_objects.append(str(candidate_scheduler_object))
        run([str(cc),'/nologo','/std:c++20','/EHsc','/O2','/MD','/DNOMINMAX',*['/I'+str(path) for path in inc],str(source),
             '/Fo'+str(a.output)+'/', '/Fe'+str(exe),*map(str,objects),*candidate_objects,str(checked_lib),*link_libs],
            'link-split-mmio-candidate' if a.split_mmio_admission_candidate else 'link-future-mmio-candidate' if a.future_write_admission_candidate else 'link-discrete-admission-candidate')
        artifacts[str(exe.resolve())]=sha(exe)
        save(a.output/'inputs.json',inputs)
    env['PATH']=str(arm.parent)+';'+env['PATH']
    for rate in (1000,10000,100000):
        for broken in (False,True) if rate==100000 else (False,):
            name=f'firmware-{rate}'+('-broken' if broken else '')
            run([str(arm),'-x','assembler-with-cpp','-mcpu=cortex-m4','-mthumb','-nostdlib','-Wl,-Ttext=0x08000000','-Wl,-e,reset','-Wl,--build-id=none',
                 '-DIRQ_HZ='+str(rate),*(['-DBROKEN_COUNTER=1'] if broken else []),str(firmware),'-o',str(a.output/(name+'.elf'))],name)
    def case(rate,name,profile=False,broken=False):
        cmd=[str(exe),str(a.library),str(a.descriptor),str(a.output/(f'firmware-{rate}'+('-broken' if broken else '')+'.elf')),
             str(a.duration_ms),'100',str(rate),'0','1' if profile else '0','4']
        text=run(cmd,name,(1,) if broken else (0,))
        if broken:
            assert 'before==warmup/(1000000000/hz)-1' in text;return
        assert 'shutdown failed' not in text and 'quarantined' not in text
        record=json.loads(next(line.split('=',1)[1] for line in text.splitlines() if line.startswith('checkedIrqBench=')))
        assert record['passed'] and record['interrupts']==rate*a.duration_ms//1000 and record['affinityRestored']
        return dict(name=name,**record)
    case(100000,'counter-negative',broken=True)
    def context():
        query=['powershell','-NoProfile','-Command','Get-CimInstance Win32_Processor | Select-Object Name,NumberOfCores,NumberOfLogicalProcessors,MaxClockSpeed | ConvertTo-Json -Compress']
        cpu=subprocess.check_output(query,cwd=ROOT).decode('utf-8',errors='replace')
        power=subprocess.check_output(['powercfg','/getactivescheme'],cwd=ROOT).decode(errors='replace')
        return dict(cpu=cpu,powerScheme=power,computer=os.environ.get('COMPUTERNAME'),logicalCpus=os.cpu_count(),
                    clock=env['LASECSIMUL_LQEMU_CLOCK'],environment=settings,ownerAffinity=4,profilingInMeasuredRuns=False)
    before=context();save(a.output/'host-before.json',before)
    rows=[]
    for round in range(1 if a.smoke else 7):
        for rate in ((100000,10000,1000) if round%2==0 else (1000,10000,100000)):
            rows.append(case(rate,f'measured-{round}-{rate}'));save(a.output/'runs.json',rows)
    diagnostic=case(100000,'diagnostic-profile',profile=True)
    after=context();save(a.output/'host-after.json',after);assert before['powerScheme']==after['powerScheme']
    verify()
    for name,digest in inputs.items():assert sha(name)==digest,name
    rates={str(rate):[row['achievedFactor'] for row in rows if row['irqHz']==rate] for rate in (1000,10000,100000)}
    save(a.output/'report.json',dict(passed=True,smoke=a.smoke,coreObjectsReused=True,coreEpochSha256=sha(manifest),
         inputs=inputs,artifacts=artifacts,commands=commands,environment=settings,linkedCoreTarget=target,nativeClosureVerified=native is not None,
         experimentalCandidateMode='split-mmio-admission-staged' if a.split_mmio_admission_candidate else 'future-write-admission' if a.future_write_admission_candidate else 'discrete-admission' if a.discrete_admission_candidate else 'production',
         historicalRegressionResolved=False,historicalComparison='different backend/clock/firmware; no causal comparison',
         rates=rates,medianFactors={rate:statistics.median(values) for rate,values in rates.items()},
         rows=rows,diagnostic=diagnostic,binarySha256=sha(exe),providerSha256=sha(a.library),
         firmwareSha256={path.name:sha(path) for path in a.output.glob('*.elf')}))
    print(json.dumps(dict(passed=True,output=str(a.output),rates=rates)))
if __name__=='__main__':main()
