"""Freeze and exercise the checked backend through the complete Core session.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,os,shutil,subprocess,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('library','descriptor','fractional','build','dist','output','preserved'):p.add_argument('--'+key,type=Path,required=True)
    p.add_argument('--smoke',action='store_true');a=p.parse_args()
    lib=json.loads(a.library.read_text());dll=Path(lib['dll']);assert lib['passed'] and sha(dll)==lib['dllSha256']
    for name,digest in lib['sourceBindings'].items():assert sha(name)==digest,name
    protected={r['path']:r['sha256'] for r in json.loads(a.preserved.read_text())}
    for name,digest in protected.items():assert sha(name)==digest,name
    dist=a.dist.resolve();dist.mkdir(parents=True,exist_ok=False)
    paths=[ROOT/'core/CMakeLists.txt',Path(__file__),a.library,a.descriptor,a.fractional,a.preserved,
           ROOT/'test/core/simulation/SchedulerTest.cpp',ROOT/'engine/core/src/time.c',
           ROOT/'engine/chips/src/chip.c',ROOT/'engine/chips/src/chip_cpu.c',a.build/'generated/BlockLibrarySpecData.cpp']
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
    if a.smoke:targets=targets[:1]
    object_roots=[a.build/(target+'.dir')/'Release' for target in ['lasecsimul_test_common','lqemu_checked_host','checked_scheduler_runtime',*targets]]
    before={str(p.resolve()):sha(p) for folder in object_roots for p in folder.rglob('*.obj')}
    (dist/'prebuild-objects.json').write_text(json.dumps(before,indent=2))
    commands=[['cmake','-S',str(ROOT/'core'),'-B',str(a.build)],['cmake','--build',str(a.build),'--config','Release','--parallel','2','--target',*targets]]
    for i,command in enumerate(commands):
        with (dist/f'build-{i}.log').open('wb') as log:r=subprocess.run(command,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT)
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
    if a.smoke:cases=cases[:1]
    names=dict(mcu='checked_mcu_session_test',continuous='checked_cpu_continuous_test',driver='checked_cpu_driver_test',session='checked_cpu_scheduler_test',scheduler='scheduler_test',**{'legacy-mcu':'mcu_component_test'})
    runs=[]
    for kind,clock,rate,mode,descriptor,hz,origin in cases:
        command=[executables[names[kind]]['path']]
        if kind not in ('scheduler','legacy-mcu'):command+=[str(dll),str(descriptor),rate]
        if kind=='mcu':command+=[str(hz),str(origin)]+(['bad-width'] if mode=='bad-width' else [])
        elif kind=='driver' or mode=='throw':command+=[mode]
        env=os.environ.copy();env['LASECSIMUL_LQEMU_CLOCK']=clock
        try:
            r=subprocess.run(command,cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60)
            output=r.stdout;code=r.returncode;timed_out=False
        except subprocess.TimeoutExpired as e:output=e.stdout or b'';code=None;timed_out=True
        log=dist/f'case-{len(runs)}.log';log.write_bytes(output)
        ok=code==0 and (kind in ('scheduler','legacy-mcu') or b'RCU callbacks drained and thread joined; pending=0' in output)
        runs.append(dict(kind=kind,clock=clock,rate=rate,mode=mode,hz=hz,origin=origin,command=command,passed=ok,
                         returncode=code,timedOut=timed_out,output=output.decode(errors='replace'),logSha256=sha(log)))
        print(kind,clock,rate,mode,'passed' if ok else 'FAILED',flush=True)
    after={str(p.resolve()):sha(p) for folder in object_roots for p in folder.rglob('*.obj')}
    assert all(p.read_bytes()==b for p,b in data.items())
    for name,digest in protected.items():assert sha(name)==digest,name
    assert sha(dll)==lib['dllSha256']
    result=dict(passed=all(r['passed'] for r in runs),runs=runs,sourceBindings=manifest,executables=executables,
                buildCommands=commands,sourceZipSha256=sha(dist/'prebuild-sources.zip'),preserved=protected,
                dll=str(dll),dllSha256=sha(dll),smoke=a.smoke,objects=after,
                unchangedObjects={p:d for p,d in before.items() if after.get(p)==d},
                scope='Explicit owned-image API through actual SimulationSession/McuComponent/modules/pins; fixed-frequency M4F, 32-bit module access; no automatic IRQ-register translation, ELF loader, frontend selection or throughput acceptance')
    a.output.write_text(json.dumps(result,indent=2)+'\n');return 0 if result['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
