"""Exercise reusable Xtensa firmware epochs through the real Core service host.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess,time
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment
def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('provider-manifest','cold-manifest','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--soak-epochs',type=int,default=1000)
    a=p.parse_args();assert 1<=a.soak_epochs<=10000;native=json.loads(a.provider_manifest.read_text());cold=json.loads(a.cold_manifest.read_text())
    assert native['passed'] and native['checkedProvider'] and cold['passed']
    for group in ('inputs','protected','dependencyHashes','generated'):
        for path,digest in native[group].items():assert sha(path)==digest,path
    assert sha(native['provider'])==native['providerSha256']
    for group in ('inputs','artifacts'):
        for path,digest in cold[group].items():assert sha(path)==digest,path
    for item in native['runtimeDependencies'].values():assert sha(item['path'])==item['sha256']
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);commands=[];runs=[];artifacts={}
    cpp=['core/test/core/mcu/CheckedXtensaServiceTest.cpp','core/src/mcu/lqemu/CheckedCpuSession.cpp',
         'core/src/mcu/lqemu/CheckedCpuService.cpp','core/src/mcu/lqemu/CheckedFirmwareLoader.cpp']
    c=['engine/chips/src/chip.c','engine/chips/src/chip_cpu.c','engine/core/src/memory.c','engine/core/src/chip_memory.c']
    headers=['core/src/mcu/lqemu/CheckedCpuSession.hpp','core/src/mcu/lqemu/CheckedCpuService.hpp','core/src/mcu/CheckedFirmware.hpp','core/src/mcu/CheckedFirmwareLoader.hpp']
    inputs={str(ROOT/name):sha(ROOT/name) for name in cpp+c+headers};inputs[str(Path(__file__).resolve())]=sha(__file__)
    inputs[str(a.provider_manifest.resolve())]=sha(a.provider_manifest);inputs[str(a.cold_manifest.resolve())]=sha(a.cold_manifest)
    includes=[ROOT/name for name in ['core/src','core/include','engine/cpu/include','engine/core/include','engine/chips/include']]
    project=out/'project';project.mkdir()
    text='cmake_minimum_required(VERSION 3.20)\nproject(xtensa_core_session C CXX)\nset(CMAKE_C_STANDARD 11)\nset(CMAKE_CXX_STANDARD 20)\nadd_executable(session\n'+''.join(' "'+(ROOT/name).as_posix()+'"\n' for name in cpp+c)+')\ntarget_include_directories(session PRIVATE '+ ' '.join('"'+path.as_posix()+'"' for path in includes)+')\nif(MINGW)\n target_link_options(session PRIVATE -municode)\nendif()\n'
    (project/'CMakeLists.txt').write_text(text)
    def run(name,command,env,timeout=180):
        command=[str(x) for x in command];started=time.monotonic();r=subprocess.run(command,cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
        log=out/(name+'.log');log.write_bytes(r.stdout);commands.append(dict(name=name,command=command,returncode=r.returncode,seconds=time.monotonic()-started,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert not r.returncode,(name,r.returncode,r.stdout[-3500:].decode(errors='replace'))
        return r.stdout.decode(errors='replace')
    for compiler in ('gcc','msvc'):
        env=dict(os.environ) if compiler=='gcc' else vc_environment();env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='legacy'
        cc=shutil.which('gcc' if compiler=='gcc' else 'cl',path=env['PATH']);cxx=shutil.which('g++' if compiler=='gcc' else 'cl',path=env['PATH']);cmake=shutil.which('cmake',path=env['PATH'])
        build=out/('build-'+compiler)
        run('configure-'+compiler,[cmake,'-S',project,'-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cxx],env)
        run('build-'+compiler,[cmake,'--build',build,'--parallel','2'],env)
        for case in cold['nativeCases']:
            for driver in ('main','worker'):
                name=compiler+'-'+case['name']+'-'+driver
                epochs=a.soak_epochs if (compiler,case['name'],driver) in [('gcc','esp32-even','main'),('msvc','esp32s3-even','worker')] else 8
                text=run(name,[build/'session.exe',native['provider'],case['descriptor'],a.cold_manifest.parent/(case['name']+'.elf'),case['signature'],case['zeroWord'],case['afterWaiti'],epochs,driver],env,180)
                assert 'XTENSA CORE SERVICE model='+case['cpuModel'] in text and 'clock=monotonic phase=preserved debug=cleared irq=cleared maps=retired boot=once' in text
                runs.append(dict(name=name,passed=True,compiler=compiler,model=case['cpuModel'],entry=case['entry'],driver=driver,epochs=epochs,log=name+'.log',logSha256=sha(out/(name+'.log'))))
        artifacts[str(build/'session.exe')]=sha(build/'session.exe')
    for path,digest in inputs.items():assert sha(path)==digest,path
    for group in ('inputs','protected','dependencyHashes','generated'):
        for path,digest in native[group].items():assert sha(path)==digest,path
    save(out/'report.json',dict(passed=True,scope='real Core reusable Xtensa service host/loader; circuit/Scheduler acceptance separate',firmwareEpochs=sum(row['epochs'] for row in runs),inputs=inputs,artifacts=artifacts,commands=commands,runs=runs,
        provider=native['provider'],providerSha256=native['providerSha256'],providerManifest=str(a.provider_manifest.resolve()),coldManifest=str(a.cold_manifest.resolve()),
        reusableFirmwareSessions=True,nativeRuntimeRestart=False,moduleUnloadAfterActivation=False,moduleUnloadBeforeActivation=True,circuitAcceptance=False,physicalCyclesExact=False))
    print(json.dumps(dict(passed=True,runs=len(runs),epochs=sum(row['epochs'] for row in runs),output=str(out))))
if __name__=='__main__':main()
