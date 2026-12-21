#!/usr/bin/env python3
"""Compare real SysTick IRQ/DWT firmware through the complete DLL and Core.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import zipfile

ROOT=Path(__file__).resolve().parents[3]

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('reference','candidate','dist','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();dist=args.dist.resolve();dist.mkdir(parents=True,exist_ok=False)
    own=ROOT/'engine/benchmarks/firmware/stm32/ptimer_contract.c'
    board=ROOT/'vnext_prototype/guest_stm32_selftest'
    paths=[own,board/'src/board.c',board/'src/startup.c',board/'src/selftest.h',
           board/'src/stm32f405.h',board/'stm32f405rg.ld',Path(__file__).resolve(),
           ROOT/'engine/benchmarks/lib/stm32-exato.mjs']
    assert all(p.is_file() for p in paths)
    frozen={p:p.read_bytes() for p in paths}
    elf=dist/'ptimer-contract.elf'
    command=['arm-none-eabi-gcc','-mcpu=cortex-m4','-mthumb','-mfloat-abi=hard',
        '-mfpu=fpv4-sp-d16','-O2','-g','-ffunction-sections','-fdata-sections','-std=c11',
        '-I'+str(board/'src'),str(board/'src/startup.c'),str(board/'src/board.c'),str(own),
        '-T',str(board/'stm32f405rg.ld'),'-nostartfiles','-Wl,--gc-sections',
        '-specs=nano.specs','-specs=nosys.specs','-o',str(elf)]
    subprocess.run(command,check=True)
    runs=[];failure=None;identities={}
    for name in ('reference','candidate'):
        exe=getattr(args,name).resolve()
        identities[name]={'exe':sha(exe),'dll':sha(exe.with_name('lqemu-arm.dll'))}
    try:
        for clock in ('legacy','rational'):
            expected=None
            for label in ('reference','candidate'):
                exe=getattr(args,label).resolve()
                env=dict(os.environ,LASECSIMUL_QEMU_INPROC='fiber',LASECSIMUL_LQEMU_TRACE='1',
                    LASECSIMUL_UART_MONITOR_TRACE='1',LASECSIMUL_LQEMU_CLOCK=clock)
                cmd=['node','engine/benchmarks/lib/stm32-exato.mjs','--stm32-image',str(elf),
                    '--qemu-arm',str(exe),'--linhas','8','--rate','0','--usage','0']
                run=subprocess.run(cmd,cwd=ROOT,env=env,capture_output=True,text=True,timeout=90)
                match=re.search(r'^EXATO (.+)$',run.stdout,re.M)
                result=json.loads(match[1]) if match else {}
                runs.append(dict(clock=clock,producer=label,command=cmd,returncode=run.returncode,
                    stdout=run.stdout,stderr=run.stderr,result=result))
                assert run.returncode==0 and not result.get('error'),run.stdout+run.stderr
                assert result['fiberConfirmed'] and result['uartMonitor']['dropped']==0
                if clock=='rational':assert result['rationalClockConfirmed']
                lines=result['lines'];assert len(lines)==8
                for index,line in enumerate(lines):
                    values=re.fullmatch(r'\[V\] round=(\d+) id=(\d+) period=(\d+) ticks=(\d+) cycles=(\d+)',line)
                    assert values,line
                    round_,id_,period,ticks,cycles=map(int,values.groups())
                    assert (round_,id_)==divmod(index,4) and ticks==32
                    target=32*period*(8 if id_==1 else 1)
                    assert abs(cycles-target)<=128,(line,target)
                if expected is None:expected=lines
                else:assert lines==expected,(clock,lines,expected)
                print(clock,label,'eight SysTick cases passed',flush=True)
    except (AssertionError,subprocess.TimeoutExpired) as error:
        failure=str(error)
    assert all(p.read_bytes()==data for p,data in frozen.items())
    for name in identities:
        exe=getattr(args,name).resolve()
        assert identities[name]=={'exe':sha(exe),'dll':sha(exe.with_name('lqemu-arm.dll'))}
    archive=dist/'sources.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for i,(p,data) in enumerate(frozen.items()):z.writestr(str(i)+'/'+p.name,data)
    result=dict(passed=failure is None,failure=failure,runs=runs,producers=identities,
        sourceBindings={str(p):hashlib.sha256(data).hexdigest() for p,data in frozen.items()},
        sourceSnapshot=str(archive),sourceSnapshotSha256=sha(archive),firmwareSha256=sha(elf),
        compileCommand=command,compilerSha256=sha(Path(shutil.which(command[0]))),scope='Real SysTick IRQ/DWT periods, reload/current writes and CPU/ref clock selection through full DLL/Core in two clock modes. Not complete API, migration, speed or license acceptance.')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    print('Producer timer test:',result['passed'],failure or '',flush=True)
    return int(failure is not None)

if __name__=='__main__':
    raise SystemExit(main())
