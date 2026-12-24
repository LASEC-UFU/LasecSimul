"""Two retained Xtensa cores: shared RAM/TB, identity and independent firmware life.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,re,shutil,subprocess,time
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('provider-manifest','control-manifest','cold-manifest','toolchain','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.provider_manifest.read_text());control=json.loads(a.control_manifest.read_text());cold=json.loads(a.cold_manifest.read_text())
    assert native['passed'] and native['maxCores']==2 and not native['separateSharedControl'] and control['passed'] and control['separateSharedControl'] and cold['passed']
    for report in (native,control):
        for group in ('inputs','protected','dependencyHashes','generated'):
            for path,digest in report[group].items():assert sha(path)==digest,path
        assert sha(report['provider'])==report['providerSha256']
        for row in report['runtimeDependencies'].values():assert sha(row['path'])==row['sha256']
    for group in ('inputs','artifacts'):
        for path,digest in cold[group].items():assert sha(path)==digest,path
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);commands=[];runs=[];controls=[];artifacts={}
    cpp=['core/test/core/mcu/CheckedXtensaDualTest.cpp','core/src/mcu/lqemu/CheckedCpuSession.cpp','core/src/mcu/lqemu/CheckedCpuService.cpp','core/src/mcu/lqemu/CheckedFirmwareLoader.cpp']
    c=['engine/chips/src/chip.c','engine/chips/src/chip_cpu.c','engine/core/src/memory.c','engine/core/src/chip_memory.c']
    headers=['core/src/mcu/lqemu/CheckedCpuSession.hpp','core/src/mcu/lqemu/CheckedCpuService.hpp','core/src/mcu/CheckedFirmware.hpp','core/src/mcu/CheckedFirmwareLoader.hpp']
    fixture=ROOT/'engine/tests/fixtures/xtensa_shared.S'
    paths=[ROOT/name for name in cpp+c+headers]+[fixture,Path(__file__).resolve(),a.provider_manifest.resolve(),a.control_manifest.resolve(),a.cold_manifest.resolve()]
    inputs={str(path):sha(path) for path in paths}
    includes=[ROOT/name for name in ['core/src','core/include','engine/cpu/include','engine/core/include','engine/chips/include']]
    project=out/'project';project.mkdir()
    text='cmake_minimum_required(VERSION 3.20)\nproject(xtensa_dual C CXX)\nset(CMAKE_C_STANDARD 11)\nset(CMAKE_CXX_STANDARD 20)\nadd_executable(session\n'+''.join(' "'+(ROOT/name).as_posix()+'"\n' for name in cpp+c)+')\ntarget_include_directories(session PRIVATE '+' '.join('"'+path.as_posix()+'"' for path in includes)+')\nif(MINGW)\n target_link_options(session PRIVATE -municode)\nendif()\n'
    (project/'CMakeLists.txt').write_text(text)
    def run(name,command,env,expected=0,timeout=180):
        command=[str(x) for x in command];started=time.monotonic()
        try:r=subprocess.run(command,cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
        except subprocess.TimeoutExpired as error:
            log=out/(name+'.log');log.write_bytes(error.stdout or b'');commands.append(dict(name=name,command=command,returncode=None,expected=expected,timedOut=True,seconds=time.monotonic()-started,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands);raise
        log=out/(name+'.log');log.write_bytes(r.stdout);commands.append(dict(name=name,command=command,returncode=r.returncode,expected=expected,seconds=time.monotonic()-started,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert r.returncode==expected,(name,r.returncode,r.stdout[-3500:].decode(errors='replace'))
        return r.stdout.decode(errors='replace')
    fixtures={};env=dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    for case in cold['nativeCases']:
        if case['model'] in fixtures:continue
        model=case['model'];base=(case['entry']&~4095)+0x2000;patch=base+0x4000
        prefix=a.toolchain.resolve()/('xtensa-'+model+'-elf-');tools={name:Path(str(prefix)+name+'.exe') for name in ('as','ld','objcopy','nm','objdump')}
        for tool in tools.values():inputs[str(tool)]=sha(tool)
        obj=out/(model+'.obj');elf=out/(model+'.elf');ld=out/(model+'.ld')
        ld.write_text('SECTIONS { .shared '+hex(base)+' : { *(.text.shared) }\n .replacement '+hex(base+0x100)+' : { *(.text.replacement) }\n .patch '+hex(patch)+' : { *(.literal.patch) *(.text.patch) } }\n')
        run(model+'-assemble',[tools['as'],'--no-transform','--defsym','SHARED_ALIAS='+str(base+0x2000),'-o',obj,fixture],env)
        run(model+'-link',[tools['ld'],'-T',ld,'-o',elf,obj],env);symbols=run(model+'-symbols',[tools['nm'],'-n',elf],env);run(model+'-disassembly',[tools['objdump'],'-d',elf],env)
        labels={name:int(address,16) for address,name in re.findall(r'^([0-9a-fA-F]+)\s+\w\s+(\w+)\s*$',symbols,re.M)}
        assert labels['shared_entry']==base and labels['identity_entry']==base+16 and labels['patch_entry']==patch+8
        bins={}
        for section in ('shared','replacement','patch'):
            dest=out/(model+'-'+section+'.bin');run(model+'-copy-'+section,[tools['objcopy'],'-O','binary','-j','.'+section,elf,dest],env);bins[section]=dest;artifacts[str(dest)]=sha(dest)
        assert bins['patch'].read_bytes()[4:8]==bins['replacement'].read_bytes()[:4]
        fixtures[model]=dict(shared=str(bins['shared']),patch=str(bins['patch']),base=base,patchBase=patch,identity=labels['identity_entry'])
        artifacts[str(elf)]=sha(elf);artifacts[str(ld)]=sha(ld)
    save(out/'fixtures.json',fixtures)
    for compiler in ('gcc','msvc'):
        env=dict(os.environ) if compiler=='gcc' else vc_environment();env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='legacy'
        cc=shutil.which('gcc' if compiler=='gcc' else 'cl',path=env['PATH']);cxx=shutil.which('g++' if compiler=='gcc' else 'cl',path=env['PATH']);cmake=shutil.which('cmake',path=env['PATH']);build=out/('build-'+compiler)
        run('configure-'+compiler,[cmake,'-S',project,'-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cxx],env)
        run('build-'+compiler,[cmake,'--build',build,'--parallel','2'],env)
        for case in cold['nativeCases']:
            f=fixtures[case['model']]
            for driver in ('main','worker'):
                name=compiler+'-'+case['name']+'-'+driver
                tail=[case['descriptor'],a.cold_manifest.parent/(case['name']+'.elf'),case['signature'],case['zeroWord'],case['afterWaiti'],f['shared'],f['patch'],f['base'],f['patchBase'],f['identity'],driver]
                text=run(name,[build/'session.exe',native['provider'],*tail],env,timeout=60)
                assert 'epochs=4 cores=2 shared=coherent prid=distinct tb=guest-write close=independent rebind=clean' in text
                runs.append(dict(name=name,passed=True,compiler=compiler,model=case['cpuModel'],driver=driver,epochs=4,log=name+'.log',logSha256=sha(out/(name+'.log'))))
                if '-even' in case['name'] and driver=='main':
                    name='separate-block-'+name;text=run(name,[build/'session.exe',control['provider'],*tail],env,expected=1,timeout=60)
                    assert 'SHARED CODE STALE actual=77 expected=88' in text,(name,text)
                    controls.append(dict(name=name,detected=True,log=name+'.log',logSha256=sha(out/(name+'.log'))))
        artifacts[str(build/'session.exe')]=sha(build/'session.exe')
    for path,digest in inputs.items():assert sha(path)==digest,path
    for report in (native,control):
        for group in ('inputs','protected','dependencyHashes','generated'):
            for path,digest in report[group].items():assert sha(path)==digest,path
    save(out/'report.json',dict(passed=True,scope='two retained Xtensa cores with real Core host, shared native RAMBlock views and guest-write TB coherence',inputs=inputs,artifacts=artifacts,commands=commands,runs=runs,controls=controls,
        provider=native['provider'],providerSha256=native['providerSha256'],controlProvider=control['provider'],controlProviderSha256=control['providerSha256'],firmwareEpochPairs=64,simultaneousResidentCores=True,parallelHostExecution=False,espIdfAcceptance=False,physicalCyclesExact=False,circuitAcceptance=False))
    print(json.dumps(dict(passed=True,runs=len(runs),controls=len(controls),output=str(out))))
if __name__=='__main__':main()
