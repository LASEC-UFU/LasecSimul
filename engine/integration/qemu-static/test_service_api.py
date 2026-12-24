"""Build the production service capability and real Core host clients.
Diagnostic object reuse is explicit; --full recompiles the native closure.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,os,re,shlex,shutil,subprocess,sys,time
from pathlib import Path
from test_context_retirement import verify
ROOT=Path(__file__).resolve().parents[3]
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def save(p,d):p.write_bytes((json.dumps(d,indent=2)+'\n').encode())
NATIVE=['engine/cpu/tcg/'+n for n in ('arm_core.c','arm_core_chip.c','arm_core_chip.h','arm_instance.c','arm_instance.h','arm_session.h','arm_engine.c','arm_runtime.c','arm_service.h','arm_service.inc','arm_service_cpu.inc','arm_address_space.inc','arm_retire_tcg.inc','clock_restore.inc','clock_idle.inc','clock_idle.h','clock_frequency.inc','clock_frequency.h')]+['engine/cpu/include/lqemu/'+n for n in ('cpu_service.h','cpu_service_time.h','cpu_checked.h','cpu.h','cpu_clock.h','cpu_idle.h')]+['engine/chips/src/chip.c']
HOST=['core/src/mcu/lqemu/'+n for n in ('CheckedCpuSession.cpp','CheckedCpuSession.hpp','CheckedCpuService.cpp','CheckedCpuService.hpp')]+['core/test/core/mcu/CheckedCpuServiceTest.cpp','engine/tests/cpu_service_dll_client.c','engine/tests/cpu_checked_dll_client.c','engine/cpu/include/lqemu/cpu_checked.h','engine/cpu/include/lqemu/cpu.h','engine/cpu/include/lqemu/cpu_clock.h','core/CMakeLists.txt']
def vc_environment():
    path=Path('C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
    result=subprocess.run('cmd /d /s /c "call "'+str(path)+'" >nul && set"',stdout=subprocess.PIPE,stderr=subprocess.PIPE,check=True)
    env={k.upper():v for k,v in os.environ.items()}
    for line in result.stdout.decode(errors='replace').splitlines():
        if '=' in line and not line.startswith('='):key,value=line.split('=',1);env[key.upper()]=value
    return env
def main():
    if not __debug__:raise SystemExit('Service verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('baseline','output','descriptor'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--full',action='store_true');parser.add_argument('--time-matrix',action='store_true');parser.add_argument('--jobs',type=int,default=16)
    parser.add_argument('--abi-only',action='store_true')
    parser.add_argument('--time-control',choices=('none','global-as-own','generation-zero','error-output','idle-charge','epoch-noop','idle-retrograde','dormant-live'),default='none');a=parser.parse_args()
    if a.full and a.time_control!='none':raise ValueError('negative controls are diagnostic only')
    if a.full and a.abi_only:raise ValueError('full acceptance requires all baseline host cases')
    a.output=a.output.resolve();a.baseline=a.baseline.resolve();a.output.mkdir(parents=True,exist_ok=False)
    base=json.loads((a.baseline/'build/report.json').read_text());verify(base)
    sources={str(ROOT/name):sha(ROOT/name) for name in NATIVE+HOST};sources[str(Path(__file__).resolve())]=sha(__file__)
    inputs=a.output/'inputs';inputs.mkdir();snapshots=a.output/'own-sources';snapshots.mkdir()
    for name in NATIVE:
        target=inputs/'project'/name;target.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(ROOT/name,target)
    for path,digest in sources.items():
        name=Path(path).relative_to(ROOT).as_posix();dest=snapshots/(name+'.txt');dest.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(path,dest)
    if a.time_control!='none':
        name,anchor,replacement={
            'global-as-own':('arm_service.inc','sample.bias_ns=native.bias_ns;','sample.own=sample.global;sample.bias_ns=native.bias_ns;'),
            'generation-zero':('arm_service.inc','.generation=s->generations[index]','.generation=0'),
            'error-output':('arm_service.inc','if(!status)*out=sample;return status;','*out=sample;return status;'),
            'idle-charge':('arm_instance.c','instance->io.cycles+=cycles;','instance->io.cycles+=cycles+(service?1:0);'),
            'epoch-noop':('clock_idle.inc','int lq_tcg_clock_begin_completed(CPUState *anchor)\n{','int lq_tcg_clock_begin_completed(CPUState *anchor)\n{\n    return 0; /* deliberate missing epoch alignment */'),
            'idle-retrograde':('clock_idle.inc','global = current.global;','return -ERANGE; /* deliberate missing retained global */'),
            'dormant-live':('arm_instance.c','instance->cpu->halted=true;','instance->cpu->halted=false; /* deliberate dormant timeline blocker */'),
        }[a.time_control]
        target=inputs/'project/engine/cpu/tcg'/name;text=target.read_text()
        assert text.count(anchor)==1;target.write_bytes(text.replace(anchor,replacement).encode());shutil.copyfile(target,snapshots/('control-'+a.time_control+'.txt'))
    save(a.output/'epoch.json',dict(inputs=sources,baselineReport=str(a.baseline/'build/report.json'),baselineReportSha256=sha(a.baseline/'build/report.json'),full=a.full,scope=__doc__))
    include=[ROOT/'core/src',ROOT/'core/include',ROOT/'engine/cpu/include'];host_sources=[ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp',ROOT/'core/src/mcu/lqemu/CheckedCpuService.cpp',ROOT/'core/test/core/mcu/CheckedCpuServiceTest.cpp']
    host_build=[];hosts={};msvc=vc_environment()
    for compiler in ('gcc','msvc'):
        directory=a.output/('host-'+compiler);directory.mkdir();exe=directory/'service.exe'
        if compiler=='gcc':cmd=[str(Path('C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe')),'-std=c++20','-O2','-static','-municode',*['-I'+str(p) for p in include],*[str(p) for p in host_sources],'-o',str(exe)];env=dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        else:cmd=[shutil.which('cl',path=msvc['PATH']),'/nologo','/std:c++20','/EHsc','/O2',*['/I'+str(p) for p in include],*[str(p) for p in host_sources],'/Fe'+str(exe),'/Fo'+str(directory)+'/'];env=msvc
        with (directory/'build.log').open('wb') as log:r=subprocess.run(cmd,env=env,stdout=log,stderr=subprocess.STDOUT)
        host_build.append(dict(compiler=compiler,command=cmd,returncode=r.returncode,log=str(directory/'build.log')));save(a.output/'host-build.json',host_build)
        assert r.returncode==0,('host compile',compiler);hosts[compiler]=exe
        abi=directory/'abi.exe';source=ROOT/'engine/tests/cpu_service_dll_client.c'
        if compiler=='gcc':cmd=[str(Path('C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe')),'-std=c11','-O2','-municode','-I'+str(ROOT/'engine/cpu/include'),str(source),'-o',str(abi)]
        else:cmd=[shutil.which('cl',path=msvc['PATH']),'/nologo','/std:c11','/O2','/D_CRT_SECURE_NO_WARNINGS','/I'+str(ROOT/'engine/cpu/include'),str(source),'/Fe'+str(abi),'/Fo'+str(directory)+'/']
        with (directory/'abi-build.log').open('wb') as log:r=subprocess.run(cmd,env=env,stdout=log,stderr=subprocess.STDOUT)
        host_build.append(dict(compiler=compiler+'-abi',command=cmd,returncode=r.returncode,log=str(directory/'abi-build.log')));save(a.output/'host-build.json',host_build);assert r.returncode==0,('ABI compile',compiler)
        idle=directory/'idle-client.exe';source=ROOT/'engine/tests/cpu_checked_dll_client.c'
        if compiler=='gcc':cmd=[str(Path('C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe')),'-std=c11','-O2','-municode','-I'+str(ROOT/'engine/cpu/include'),str(source),'-o',str(idle)]
        else:cmd=[shutil.which('cl',path=msvc['PATH']),'/nologo','/std:c11','/O2','/I'+str(ROOT/'engine/cpu/include'),str(source),'/Fe'+str(idle),'/Fo'+str(directory)+'/']
        with (directory/'idle-build.log').open('wb') as log:r=subprocess.run(cmd,env=env,stdout=log,stderr=subprocess.STDOUT)
        host_build.append(dict(compiler=compiler+'-idle',command=cmd,returncode=r.returncode,log=str(directory/'idle-build.log')));save(a.output/'host-build.json',host_build);assert r.returncode==0,('idle client compile',compiler)
    if a.full:
        packet=a.output/'packet';shutil.copytree(a.baseline/'packet',packet);recipe=json.loads((packet/'recipe.json').read_text())
        for name in NATIVE:
            key='fs/project/'+name;dest=packet/key;dest.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(ROOT/name,dest)
            recipe['files'][key]=dict(origin=str(ROOT/name),originSha256=sha(ROOT/name),templateSha256=sha(dest))
        recipe['scope']='Opt-in service with one-core rational clock and idle query. Dedicated clock/epoch/circuit campaigns required; two-core clocks, snapshots and full board capability remain unsupported.'
        save(packet/'recipe.json',recipe);(packet/'recipe.sha256').write_text(sha(packet/'recipe.json')+'\n')
        cmd=[sys.executable,str(packet/'replay.py'),'build','--packet',str(packet),'--output',str(a.output/'build'),'--jobs',str(a.jobs)]
        native_env=dict(os.environ);native_env['PATH']=str(Path(base['commands'][0]['command'][0]).parent)+';'+native_env['PATH']
        with (a.output/'build-driver.log').open('wb') as log:r=subprocess.run(cmd,env=native_env,stdout=log,stderr=subprocess.STDOUT)
        assert r.returncode==0,'full native build';native=json.loads((a.output/'build/report.json').read_text());verify(native);provider=Path(native['provider'])
    else:
        native_env=dict(os.environ);native_env['PATH']=str(Path(base['commands'][0]['command'][0]).parent)+';'+native_env['PATH']
        allowed={Path(p).resolve() for group in ('sourceHashes','dependencyHashes','externalHashes') for p in base[group]};allowed.update(p.resolve() for p in inputs.rglob('*') if p.is_file());closure={};replacements={};commands=[]
        for i,row in enumerate(base['commands']):
            source=next((Path(x) for x in row['command'] if x.endswith('.c')),None)
            if source is None:continue
            source=source.resolve() if source.is_absolute() else (Path(row['cwd'])/source).resolve()
            if source.name not in ('arm_core.c','arm_core_chip.c','arm_instance.c','arm_runtime.c','arm_engine.c','physmem-composed.c','tb-composed.c','clock-composed.c','chip.c'):continue
            if source.name.endswith('-composed.c'):
                name={'physmem-composed.c':'arm_address_space.inc','tb-composed.c':'arm_retire_tcg.inc','clock-composed.c':'clock_idle.inc'}[source.name];target=inputs/source.name
                text,n=re.subn(r'#include "[^"]*'+re.escape(name)+r'"',lambda _:'#include "'+(inputs/'project/engine/cpu/tcg'/name).as_posix()+'"',source.read_text());assert n==1;target.write_bytes(text.encode());allowed.add(target.resolve())
            elif source.name=='chip.c':target=inputs/'project/engine/chips/src/chip.c'
            else:target=inputs/'project/engine/cpu/tcg'/source.name
            if source.name=='clock-composed.c':
                text=target.read_text();text,n=re.subn(r'#include "[^"]*clock_restore.inc"',lambda _:'#include "'+(inputs/'project/engine/cpu/tcg/clock_restore.inc').as_posix()+'"',text);assert n==1;target.write_bytes(text.encode())
            c=list(row['command']);c[c.index('-c')+1]=str(target);c[1:1]=['-I'+str(inputs/'project/engine/cpu/include'),'-I'+str(inputs/'project/engine/cpu/tcg')];obj=a.output/('unit-%04d.obj'%i)
            for flag,value in (('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))):c[c.index(flag)+1]=value
            dep=[];skip=False
            for token in c:
                if skip:skip=False;continue
                if token in ('-o','-MF','-MQ','-MT'):skip=True;continue
                if token in ('-c','-MD','-MMD','-MP'):continue
                dep.append(token)
            dep+=['-M','-MT','lqdeps'];r=subprocess.run(dep,cwd=row['cwd'],env=native_env,stdout=subprocess.PIPE,stderr=subprocess.PIPE);(a.output/('deps-%04d.log'%i)).write_bytes(r.stderr)
            assert r.returncode==0,('dependencies',i)
            payload=r.stdout.decode().replace('\r\n','\n').replace('\\\n',' ').split(':',1)[1]
            for name in re.findall(r'(?:\\[ \t#]|[^\s])+',payload):
                path=Path(re.sub(r'\\([ \t#])',r'\1',name).replace('$$','$'));path=path.resolve() if path.is_absolute() else (Path(row['cwd'])/path).resolve();assert path in allowed,path;closure[str(path)]=sha(path)
            with (a.output/('compile-%04d.log'%i)).open('wb') as log:r=subprocess.run(c,cwd=row['cwd'],env=native_env,stdout=log,stderr=subprocess.STDOUT)
            assert r.returncode==0,('native compile',i);commands.append(c);replacements[row['output']]=str(obj)
        assert len(replacements)==9,replacements
        link=list(base['linkCommand']);index=next(i for i,x in enumerate(link) if x.startswith('@'));objects=shlex.split(Path(link[index][1:]).read_text());assert all(objects.count(p)==1 for p in replacements)
        rsp=a.output/'objects.rsp';rsp.write_text('\n'.join(shlex.quote(replacements.get(p,p)) for p in objects)+'\n');link[index]='@'+str(rsp);provider=a.output/'service.dll';link[link.index('-o')+1]=str(provider)
        link=[('-Wl,-Map,'+str(a.output/'provider.map')) if p.startswith('-Wl,-Map,') else p for p in link]
        with (a.output/'link.log').open('wb') as log:r=subprocess.run(link,cwd=base['commands'][0]['cwd'],env=native_env,stdout=log,stderr=subprocess.STDOUT)
        assert r.returncode==0,'native link';commands.append(link)
        save(a.output/'diagnostic.json',dict(nativeObjectReuse=True,sourceDependencies=closure,objectHashes={p:sha(p) for p in replacements.values()},commands=commands))
    runs=[]
    for compiler,exe in hosts.items():
      for clock in (('legacy','rational') if a.time_matrix else ('inherited',)):
        env=dict(os.environ)
        if clock!='inherited':env['LASECSIMUL_LQEMU_CLOCK']=clock
        suffix='' if clock=='inherited' else '-'+clock
        for mode in (() if a.abi_only else ('normal','frontier','throw')):
            command=[str(exe),str(provider),str(a.descriptor.resolve()),mode]
            try:r=subprocess.run(command,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60);raw=r.stdout;code=r.returncode
            except subprocess.TimeoutExpired as error:raw=error.stdout or b'';code=-999
            log=a.output/(compiler+'-'+mode+suffix+'.log');log.write_bytes(raw);runs.append(dict(compiler=compiler,mode=mode,clock=clock,command=command,returncode=code,passed=code==0 and b'CORE_SERVICE sessions=65 cores=2 reusable=1' in raw,log=log.name,logSha256=sha(log)));save(a.output/'runs.json',runs)
        command=[str(exe.parent/'abi.exe'),str(provider),str(a.descriptor.resolve())];r=subprocess.run(command,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=30)
        log=a.output/(compiler+'-abi'+suffix+'.log');log.write_bytes(r.stdout);runs.append(dict(compiler=compiler,mode='abi',clock=clock,command=command,returncode=r.returncode,passed=r.returncode==0 and b'SERVICE_ABI size=64 version=1' in r.stdout,log=log.name,logSha256=sha(log)));save(a.output/'runs.json',runs)
        command=[str(exe.parent/'idle-client.exe'),str(provider),str(a.descriptor.resolve())];r=subprocess.run(command,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=30)
        log=a.output/(compiler+'-idle-query'+suffix+'.log');log.write_bytes(r.stdout);runs.append(dict(compiler=compiler,mode='idle-query',clock=clock,command=command,returncode=r.returncode,passed=r.returncode==0 and b'Idle query client: capability=1 queries=2 readonly=1' in r.stdout,log=log.name,logSha256=sha(log)));save(a.output/'runs.json',runs)
    verify(base)
    for path,digest in sources.items():assert sha(path)==digest,path
    result=dict(passed=all(r['passed'] for r in runs),full=a.full,abiOnly=a.abi_only,timeControl=a.time_control,nativeObjectReuse=not a.full,provider=str(provider),providerSha256=sha(provider),epochSha256=sha(a.output/'epoch.json'),hostExecutables={str(p):sha(p) for p in hosts.values()},runs=runs,scope='Production service build and selected baseline low-level host clients, read-only timeline and idle refusal preflights. Dedicated idle/timer/Scheduler campaign required; no full circuit/hardware or complete R01 acceptance.')
    save(a.output/'report.json',result);print(json.dumps(dict(passed=result['passed'],full=a.full,runs=[(r['compiler'],r['mode'],r['returncode']) for r in runs],output=str(a.output))))
if __name__=='__main__':main()
