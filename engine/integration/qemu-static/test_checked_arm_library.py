"""Build a public-header-only MSVC client and run it against the checked DLL.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import zipfile

ROOT=Path(__file__).resolve().parents[3]


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('library','build','descriptor','fractional','dist','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    library=json.loads(args.library.read_text());dll=Path(library['dll'])
    assert library['passed'] and sha(dll)==library['dllSha256']
    for name,digest in library['sourceBindings'].items():assert sha(name)==digest,name
    dist=args.dist.resolve();dist.mkdir(parents=True,exist_ok=False)
    bad=dist/'bad.lqchip';bad.write_bytes(b'bad-descriptor')
    files=[ROOT/'engine/CMakeLists.txt',ROOT/'engine/tests/cpu_checked_dll_client.c',
           ROOT/'engine/cpu/include/lqemu/cpu.h',ROOT/'engine/cpu/include/lqemu/cpu_checked.h',
           Path(__file__).resolve(),args.library,args.descriptor,args.fractional,bad]
    inputs={p.resolve():p.read_bytes() for p in files}
    manifest={str(p):hashlib.sha256(b).hexdigest() for p,b in inputs.items()}
    (dist/'prebuild-sources.json').write_text(json.dumps(manifest,indent=2))
    (dist/'prebuild-source-members.json').write_text(json.dumps({str(p):str(n) for n,p in enumerate(inputs)},indent=2))
    with zipfile.ZipFile(dist/'prebuild-sources.zip','w',zipfile.ZIP_DEFLATED) as archive:
        for n,data in enumerate(inputs.values()):archive.writestr(str(n),data)
    build=['cmake','--build',str(args.build),'--config','Release','--target','cpu_checked_dll_client']
    with (dist/'build.log').open('wb') as log:r=subprocess.run(build,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT)
    assert not r.returncode,'MSVC client build failed'
    exe=dist/'cpu_checked_dll_client.exe';shutil.copy2(args.build/'Release/cpu_checked_dll_client.exe',exe)
    on=['DRAIN_THROUGH_IO','IO_CLEANUP','RCU_STOP','TCG_RELEASE','CPU_TCG_RELEASE','TCG_CONTEXT_RELEASE']
    off=['CPU_AS_RELEASE','CPU_UNREALIZE','ARM_MPU_RELEASE','RCU_SELFTEST','TCG_CONTEXT_SELFTEST']
    cases=[(clock,hostile,args.descriptor,'normal') for clock in ('legacy','rational') for hostile in (False,True)]
    cases += [('rational',hostile,args.fractional,'fractional') for hostile in (False,True)]
    cases += [(clock,False,bad,'reject') for clock in ('legacy','rational')]
    cases += [('rational',False,args.descriptor,'missing-library')]
    runs=[]
    for index,(clock,hostile,image,mode) in enumerate(cases):
        env={k:v for k,v in os.environ.items() if not k.startswith('LASECSIMUL_LQEMU_')}
        env['LASECSIMUL_LQEMU_CLOCK']=clock
        if hostile:
            env.update({'LASECSIMUL_LQEMU_'+key:'0' for key in on})
            env.update({'LASECSIMUL_LQEMU_'+key:'1' for key in off})
        target=dll if mode!='missing-library' else dist/'missing.dll'
        command=[str(exe),str(target),str(image)] + (['reject'] if mode=='reject' else [])
        log_path=dist/f'case-{index}.log';timed_out=False
        with log_path.open('wb') as log:
            try:r=subprocess.run(command,cwd=dist,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=30)
            except subprocess.TimeoutExpired:
                timed_out=True;r=subprocess.CompletedProcess(command,-1)
        output=log_path.read_bytes().decode(errors='replace')
        marker='DLL load failed:' if mode=='missing-library' else 'Checked DLL rejected descriptor:' if mode=='reject' else 'Checked DLL client complete:'
        expected=2 if mode=='missing-library' else 0
        passed=not timed_out and r.returncode==expected and marker in output
        runs.append(dict(clock=clock,hostileEnvironment=hostile,mode=mode,command=command,returncode=r.returncode,
                         timedOut=timed_out,passed=passed,output=output,logSha256=sha(log_path)))
        print(clock,hostile,mode,'passed' if passed else 'FAILED',flush=True)
    assert all(p.read_bytes()==b for p,b in inputs.items())
    assert sha(dll)==library['dllSha256']
    result=dict(passed=all(r['passed'] for r in runs),runs=runs,sourceBindings=manifest,
                buildCommand=build,executable=str(exe),executableSha256=sha(exe),dll=str(dll),dllSha256=sha(dll),
                libraryReportSha256=sha(args.library),scope='MSVC public ABI client against fixed-profile GNU DLL; no private QEMU includes/objects in client and no library unload/production promotion')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    return 0 if result['passed'] else 1


if __name__=='__main__':raise SystemExit(main())
