"""Functional-first IRQ baseline of the checked/Core composition, not legacy QEMU.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,re,shutil,statistics,subprocess,time
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Benchmark verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    accepted=p.add_mutually_exclusive_group(required=True)
    accepted.add_argument('--accepted',type=Path,help='Legacy accepted Core epoch directory')
    accepted.add_argument('--core-manifest',type=Path,help='Verified current complete Core campaign report')
    for name in ('descriptor','library','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--smoke',action='store_true');p.add_argument('--duration-ms',type=int,default=500)
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    manifest=a.core_manifest if a.core_manifest else a.accepted/'epoch.json'
    epoch=json.loads(manifest.read_text(encoding='utf-8'))
    if a.core_manifest:assert epoch['passed'] and Path(epoch['build']).is_dir()
    def verify():
        if not a.core_manifest:
            for name,digest in epoch['sources'].items():assert sha(ROOT/name)==digest,name
        for group in (('inputs','external','protected','tools','artifacts') if a.core_manifest else ('external','protected')):
            for name,digest in epoch[group].items():assert sha(name)==digest,name
    verify();build=Path(epoch['build']) if a.core_manifest else a.accepted/'build';commands=[]
    source=ROOT/'engine/tests/core_checked_irq_bench.cpp';firmware=ROOT/'engine/benchmarks/firmware/stm32/checked_irq.S'
    objects=sorted((build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'))
    ninja=(build/'build.ninja').read_text(encoding='utf-8');section=ninja.split('build checked_mcu_group_test.exe:')[1].split('\nbuild ')[0]
    expected=re.findall(r'CMakeFiles\\lasecsimul_test_common.dir\\[^ ]+\.obj',section.splitlines()[0])
    assert expected and {str(path.relative_to(build)) for path in objects}==set(expected)
    paths=[*objects,build/'build.ninja',build/'lqemu_checked_host.lib',source,firmware,a.library,a.descriptor,manifest,Path(__file__).resolve()]
    inputs={str(path.resolve()):sha(path) for path in paths};save(a.output/'inputs.json',inputs)
    for path in (source,firmware,Path(__file__).resolve()):shutil.copyfile(path,a.output/(path.name+'.txt'))
    env=vc_environment();env['LASECSIMUL_LQEMU_CLOCK']='rational';exe=a.output/'benchmark.exe'
    def run(cmd,name,allowed=(0,),timeout=180):
        start=time.monotonic();row=dict(name=name,command=[str(v) for v in cmd]);commands.append(row);save(a.output/'commands.json',commands)
        with (a.output/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=timeout)
        row.update(returncode=r.returncode,seconds=time.monotonic()-start);save(a.output/'commands.json',commands)
        assert r.returncode in allowed,(name,r.returncode);return (a.output/(name+'.log')).read_text(encoding='utf-8',errors='replace')
    inc=[ROOT/path for path in ('core/src','core/include','core/build/_deps/eigen-src','core/build/_deps/nlohmann_json-src/include')]
    run([shutil.which('cl',path=env['PATH']),'/nologo','/std:c++20','/EHsc','/O2','/MD','/DNOMINMAX',*['/I'+str(path) for path in inc],str(source),
         '/Fo'+str(a.output)+'/', '/Fe'+str(exe),*map(str,objects),str(build/'lqemu_checked_host.lib'),
         *[lib for lib in section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split() if lib!='lqemu_checked_host.lib']],'build-host')
    arm=Path('C:/SourceCode/tools/msys64/ucrt64/bin/arm-none-eabi-gcc.exe');env['PATH']=str(arm.parent)+';'+env['PATH']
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
                    clock=env['LASECSIMUL_LQEMU_CLOCK'],ownerAffinity=4,profilingInMeasuredRuns=False)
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
         historicalRegressionResolved=False,historicalComparison='different backend/clock/firmware; no causal comparison',
         rates=rates,medianFactors={rate:statistics.median(values) for rate,values in rates.items()},
         rows=rows,diagnostic=diagnostic,binarySha256=sha(exe),providerSha256=sha(a.library),
         firmwareSha256={path.name:sha(path) for path in a.output.glob('*.elf')}))
    print(json.dumps(dict(passed=True,output=str(a.output),rates=rates)))
if __name__=='__main__':main()
