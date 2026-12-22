"""Freeze real HAL DMA and two explicit register-flag compatibility fixes.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,os,shutil,subprocess,time,zipfile
from pathlib import Path
from build_checked_f401_hal_dma import inputs,command as guest_command
ROOT=Path(__file__).resolve().parents[3]
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('library','baseline','preserved','build','dist','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--smoke',action='store_true');a=p.parse_args()
    base=json.loads(a.baseline.read_text());assert base['passed']
    lib=json.loads(a.library.read_text());dll=Path(lib['dll']);assert lib['passed'] and sha(dll)==lib['dllSha256']
    for path,digest in lib['sourceBindings'].items():assert sha(path)==digest,path
    protected={r['path']:r['sha256'] for r in json.loads(a.preserved.read_text())}
    for path,digest in protected.items():assert sha(path)==digest,path
    prior=ROOT/'engine/integration/qemu-static/results/2026-12-22-arm-core-f401-hal-io-campaign.json'
    reference=json.loads(prior.read_text());assert reference['passed'] and reference['acceptedCases']==2003
    production_changes={path:dict(previous=digest,current=sha(ROOT/path)) for path,digest in reference['productionBindings'].items() if sha(ROOT/path)!=digest}
    assert set(production_changes)=={'engine/ip/src/st_dma.c','engine/ip/src/st_usart.c'}
    archive=ROOT/'engine/integration/qemu-static/results/2026-12-22-arm-core-f401-hal-io-evidence.zip';assert sha(archive)==reference['evidence']['sha256']
    # Only the two reviewed flag changes and their tests may differ from
    # the baseline. A fresh complete regression is required for publication.
    changed={path for path,digest in base['sourceBindings'].items() if sha(path)!=digest}
    assert changed<={str((ROOT/name).resolve()) for name in ('core/CMakeLists.txt','engine/ip/src/st_dma.c','engine/ip/src/st_usart.c','engine/tests/st_dma_test.c','engine/tests/st_usart_test.c')},changed
    dist=a.dist.resolve();dist.mkdir(parents=True,exist_ok=False)
    compiler=Path(shutil.which('arm-none-eabi-gcc'))
    paths=[Path(p) for p in base['sourceBindings']]+inputs()+[Path(__file__),a.baseline,a.library,a.preserved,prior,archive,compiler,
        ROOT/'engine/chips/stm32f401re-hal-dma.xml',ROOT/'core/test/core/mcu/CheckedStm32HalDmaTest.cpp',Path(__file__).with_name('checked_f401_hal_dma_oracle.py'),Path(__file__).with_name('analyze_checked_f401_hal_dma.py')]
    data={p.resolve():p.read_bytes() for p in paths};bindings={str(p):hashlib.sha256(b).hexdigest() for p,b in data.items()}
    members={str(p):str(i) for i,p in enumerate(data)}
    (dist/'prebuild-sources.json').write_text(json.dumps(bindings,indent=2));(dist/'prebuild-source-members.json').write_text(json.dumps(members,indent=2))
    with zipfile.ZipFile(dist/'prebuild-sources.zip','x',zipfile.ZIP_DEFLATED) as z:
        for i,b in enumerate(data.values()):z.writestr(str(i),b)
    target='checked_stm32_hal_dma_test';roots=[a.build/(t+'.dir')/'Release' for t in ('lasecsimul_test_common','lqemu_checked_host',target)]
    objects_before={str(p.resolve()):sha(p) for folder in roots for p in folder.rglob('*.obj')}
    (dist/'prebuild-objects.json').write_text(json.dumps(objects_before,indent=2))
    descriptor=dist/'f401-hal-dma.lqchip';firmware={mode:dist/(mode+'.elf') for mode in ('normal','fifo','wrong')}
    commands=[guest_command(compiler,elf,mode) for mode,elf in firmware.items()]+[
        [os.sys.executable,str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f401re-hal-dma.xml'),'--format','3','--output',str(descriptor)],
        ['cmake','-S',str(ROOT/'core'),'-B',str(a.build),'-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+target],
        ['cmake','--build',str(a.build),'--config','Release','--parallel','2','--target','checked_mcu_campaign']]
    durations=[]
    for i,cmd in enumerate(commands):
        started=time.monotonic_ns()
        with (dist/f'build-{i}.log').open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT)
        durations.append(time.monotonic_ns()-started);assert r.returncode==0,('build',i)
    exe=dist/(target+'.exe');shutil.copy2(a.build/'Release'/exe.name,exe)
    modes=('normal','fifo','wrong','disconnected','stop');rates=('0',) if a.smoke else ('1','1.5','2','2.5','3','0');origins=(0,) if a.smoke else (0,1234)
    cases=[('rational',rate,origin,mode) for origin in origins for rate in rates for mode in modes]+[('legacy','0',origin,'normal') for origin in (0,1234)]
    runs=[]
    for clock,rate,origin,mode in cases:
        cmd=[str(exe),str(dll),str(descriptor),str(firmware.get(mode,firmware['normal'])),rate,str(origin),mode]
        env=os.environ.copy();env['LASECSIMUL_LQEMU_CLOCK']=clock
        try:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60);code=r.returncode;out=r.stdout;timed_out=False
        except subprocess.TimeoutExpired as e:code=None;out=e.stdout or b'';timed_out=True
        log=dist/f'case-{len(runs)}.log';log.write_bytes(out);ok=code==0 and b'pending=0' in out and b'leases=retired' in out
        runs.append(dict(clock=clock,rate=rate,origin=origin,mode=mode,command=cmd,passed=ok,returncode=code,timedOut=timed_out,output=out.decode(errors='replace'),logSha256=sha(log)))
        print(clock,rate,origin,mode,'passed' if ok else 'FAILED',flush=True)
    assert all(p.read_bytes()==b for p,b in data.items())
    for path,digest in protected.items():assert sha(path)==digest,path
    objects={str(p.resolve()):sha(p) for folder in roots for p in folder.rglob('*.obj')}
    result=dict(passed=all(r['passed'] for r in runs),smoke=a.smoke,runs=runs,sourceBindings=bindings,sourceZipSha256=sha(dist/'prebuild-sources.zip'),objects=objects,
        unchangedObjects={p:d for p,d in objects_before.items() if objects.get(p)==d},preserved=protected,dll=str(dll),dllSha256=sha(dll),buildCommands=commands,buildDurationsNs=durations,
        executable=dict(path=str(exe),sha256=sha(exe)),artifacts={name:dict(path=str(path),sha256=sha(path)) for name,path in [('descriptor',descriptor),*firmware.items()]},
        retainedBaseline=dict(path=str(prior),sha256=sha(prior),evidenceSha256=sha(archive),unchangedProductionInputs=len(reference['productionBindings'])-len(production_changes),productionChanges=production_changes,cases=2003,rerun=False,currentRegressionRequired=True),
        scope='New F401 HAL DMA paths only; two explicit SR/IFCR fixes; prior baseline retained, current regression required, no throughput or full-chip acceptance')
    a.output.write_text(json.dumps(result,indent=2)+'\n');return 0 if result['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
