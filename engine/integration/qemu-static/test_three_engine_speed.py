#!/usr/bin/env python3
"""Run real MCU/FPGA/PLC circuits, using a fresh native process per MCU launch.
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
    for name in ('qemu','dist','output'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--core-build',type=Path,help='Existing Core build; leaves the installed build untouched')
    parser.add_argument('--only-one',action='store_true',help='Development baseline only, not full matrix')
    parser.add_argument('--consumer-fence',action='store_true',help='Hold Core/MCU/FPGA/PLC at two consumer deadlines')
    parser.add_argument('--native-capture',choices=('none','baseline','retained'),default='none',
                        help='Record full real instrument histories, with optional delayed retention ACKs')
    args=parser.parse_args()
    if args.consumer_fence and args.native_capture!='none':parser.error('consumer-fence and native-capture are separate experiments')
    dist=args.dist.resolve();dist.mkdir(parents=True,exist_ok=False)
    source_paths=[p for folder in ('core/src','core/include','core/test','test/core')
                  for p in (ROOT/folder).rglob('*') if p.is_file() and p.suffix in ('.cpp','.hpp','.h')]
    board=ROOT/'vnext_prototype/guest_stm32_selftest'
    source_paths += [ROOT/'core/CMakeLists.txt',ROOT/'engine/benchmarks/firmware/stm32/mixed_gpio_echo.c',
        ROOT/'engine/benchmarks/firmware/stm32/Makefile',board/'stm32f405rg.ld',
        *[board/'src'/n for n in ('board.c','startup.c','selftest.h','stm32f405.h')],Path(__file__).resolve()]
    frozen={p:p.read_bytes() for p in source_paths}
    core_build=args.core_build.resolve() if args.core_build else ROOT/'core/build'
    binary_dir=core_build if args.core_build else core_build/'Release'
    qemu=args.qemu.resolve();test=binary_dir/'fpga_component_real_ghdl_test.exe'
    adapter=ROOT/'mcu-adapters/st-stm32f405/build/win-x64/adapter.dll'
    vpi=ROOT/'fpga/ghdl-vpi/build/win-x64/lasecsimul_vpi.dll'
    gcc=Path(shutil.which('arm-none-eabi-gcc'));ghdl=Path(shutil.which('ghdl'))
    fixed={p:sha(p) for p in (qemu,qemu.with_name('lqemu-arm.dll'),adapter,vpi,gcc,ghdl)}
    commands=[];runs=[];failure=None
    elf=dist/'firmware.elf'
    compile_guest=[str(gcc),'-mcpu=cortex-m4','-mthumb','-mfloat-abi=hard','-mfpu=fpv4-sp-d16',
        '-O2','-g','-ffunction-sections','-fdata-sections','-std=c11','-I'+str(board/'src'),
        str(board/'src/startup.c'),str(board/'src/board.c'),
        str(ROOT/'engine/benchmarks/firmware/stm32/mixed_gpio_echo.c'),'-T',str(board/'stm32f405rg.ld'),
        '-nostartfiles','-Wl,--gc-sections','-specs=nano.specs','-specs=nosys.specs','-o',str(elf)]
    try:
        for name,command in (('guest',compile_guest),('core',['cmake','--build',str(core_build),'--config',
            'Release','--target','fpga_component_real_ghdl_test','-j8'])):
            commands.append(command)
            with (dist/(name+'-build.log')).open('wb') as out:
                subprocess.run(command,cwd=ROOT,stdout=out,stderr=subprocess.STDOUT,check=True)
            print(name+' build passed',flush=True)
        fixed[test]=sha(test)
        worker=binary_dir/'plc_worker_driver_hello.exe'
        fixed[worker]=sha(worker)
        choices=[(1,False)] if args.only_one else [(f,False) for f in (1,1.5,2,2.5,3,0)]+[(1,True)]
        for clock in (('rational',) if args.only_one else ('legacy','rational')):
            for factor,dynamic in choices:
                capture_dir=dist/'captures'/f'{clock}-{factor:g}-{int(dynamic)}'
                environment=dict(os.environ,LASECSIMUL_QEMU_INPROC='fiber',LASECSIMUL_ESP32_TIMING='exact',
                    LASECSIMUL_MCU_TRANSPORT='VNEXT_B',LASECSIMUL_NETWORK_MODE='disabled',
                    LASECSIMUL_LQEMU_CLOCK=clock,LASECSIMUL_LQEMU_TRACE='1',
                    LASECSIMUL_TEST_MIXED_MCU_RATE=str(factor),LASECSIMUL_TEST_MIXED_MCU_DYNAMIC=str(int(dynamic)),
                    LASECSIMUL_TEST_CONSUMER_FENCE=str(int(args.consumer_fence)),
                    LASECSIMUL_TEST_NATIVE_CAPTURE=args.native_capture,LASECSIMUL_TEST_NATIVE_CAPTURE_DIR=str(capture_dir),
                    LASECSIMUL_TEST_MIXED_MCU_ADAPTER=str(adapter),LASECSIMUL_TEST_MIXED_MCU_QEMU=str(qemu),
                    LASECSIMUL_TEST_MIXED_MCU_FIRMWARE=str(elf))
                run=subprocess.run([str(test)],cwd=ROOT,env=environment,capture_output=True,text=True,timeout=90)
                text=run.stdout+run.stderr
                rows=re.findall(r'MCU_MIXED_SAMPLE rate=([0-9.]+) dynamic=(\d) mixed=1 t=(\d+) count=(\d+) comb=(\d) scan=(\d+) plc=(\d) ack=(\d) mcu=(\d)',text)
                samples=[dict(t=int(t),count=int(count),comb=int(comb),scan=int(scan),plc=int(plc),ack=int(ack),mcu=int(mcu))
                         for _,_,t,count,comb,scan,plc,ack,mcu in rows]
                fiber=(text.count('fibra criada')==text.count('fibra finalizada')==text.count('main thread joined')==1)
                clock_receipt=f'MCU_MIXED_CLOCK requested={clock} rational={int(clock=="rational")}' in text
                labels=all(float(rate)==factor and int(change)==int(dynamic) for rate,change,*_ in rows)
                fences=[dict(zip(('limit','core','guest','grant','commands'),map(int,row))) for row in re.findall(
                    r'MCU_CONSUMER_FENCE limit=(\d+) core=(\d+) guest=(\d+) grant=(\d+) commands=(\d+) paused=1',text)]
                fence_ok=(len(fences)==2 and [row['limit'] for row in fences]==[50_000_000,250_000_000] and
                    all(row['core']==row['limit'] and row['guest']<=row['limit'] and row['grant']<=row['limit'] and
                        row['commands']==1 for row in fences)) if args.consumer_fence else not fences
                stops=[dict(t=int(t),now=int(now)) for t,now in re.findall(r'MCU_CONSUMER_STOP t=(\d+) now=(\d+) stopped=1',text)]
                stop_ok=(stops==[dict(t=805_000_001,now=805_000_001)]) if args.consumer_fence else not stops
                native_holds=[dict(zip(('t','guest','grant','fast','slow'),map(int,row))) for row in re.findall(
                    r'MCU_NATIVE_HOLD t=(\d+) guest=(\d+) grant=(\d+) fast=(\d+) slow=(\d+) commands=1 paused=1',text)]
                traces={kind:dict(rows=int(count),first=int(first),last=int(last),sha256=digest) for kind,count,first,last,digest in re.findall(
                    r'MCU_NATIVE_TRACE kind=(\w+) rows=(\d+) first=(\d+) last=(\d+) sha=([0-9a-f]{64})',text)}
                capture_files={str(p):sha(p) for p in capture_dir.glob('*') if p.is_file()}
                native_ok=not native_holds and not traces
                if args.native_capture!='none':
                    native_ok=(set(traces)=={'analog','logic'} and all(row['rows']>7000 and row['first']==0 for row in traces.values()) and
                        all(sha(capture_dir/(kind+'.bin'))==row['sha256'] for kind,row in traces.items()) and
                        f'MCU_NATIVE_DONE mode={args.native_capture}' in text)
                    if args.native_capture=='retained':
                        native_ok=native_ok and len(native_holds)>=7 and all(h['guest']<=h['t'] and h['grant']<=h['t'] and h['fast']==h['slow'] for h in native_holds) and sha(capture_dir/'logic-slow.bin')==traces.get('logic',{}).get('sha256')
                    else:native_ok=native_ok and not native_holds
                passed=(run.returncode==0 and 'MCU_MIXED_DONE' in text and len(samples)==8 and
                        'PULADO:' not in text and fiber and clock_receipt and labels and fence_ok and stop_ok and native_ok)
                runs.append(dict(clock=clock,factor=factor,dynamic=dynamic,passed=passed,returncode=run.returncode,
                    fiberLifecycleConfirmed=fiber,clockConfirmed=clock_receipt,consumerFences=fences,consumerStops=stops,
                    samples=samples,nativeCaptureMode=args.native_capture,nativeHolds=native_holds,nativeTraces=traces,
                    captureFiles=capture_files,stdout=run.stdout,stderr=run.stderr))
                print(clock,factor,'dynamic='+str(dynamic),'passed='+str(passed),flush=True)
                assert passed,text[-6000:]
    except (AssertionError,subprocess.CalledProcessError,subprocess.TimeoutExpired) as error:
        failure=str(error) or type(error).__name__
    assert all(p.read_bytes()==data for p,data in frozen.items()),'source changed during campaign'
    assert all(sha(p)==digest for p,digest in fixed.items()),'binary changed during campaign'
    archived={};(dist/'binaries').mkdir()
    for path,digest in fixed.items():
        copy=dist/'binaries'/path.name;shutil.copyfile(path,copy);assert sha(copy)==digest
        archived[str(copy)]=digest
    with zipfile.ZipFile(dist/'sources.zip','w',zipfile.ZIP_DEFLATED) as z:
        for p,data in frozen.items():z.writestr(p.relative_to(ROOT).as_posix(),data)
    result=dict(passed=failure is None,failure=failure,onlyOne=args.only_one,consumerFence=args.consumer_fence,nativeCaptureMode=args.native_capture,runs=runs,commands=commands,
        sourceBindings={p.relative_to(ROOT).as_posix():hashlib.sha256(data).hexdigest() for p,data in frozen.items()},
        sourceArchive=str(dist/'sources.zip'),sourceArchiveSha256=sha(dist/'sources.zip'),
        binaries=archived,binaryOrigins={str(p):digest for p,digest in fixed.items()},firmware=str(elf),firmwareSha256=sha(elf),
        scope='Real MCU/DLL fiber, GHDL/FPGA and native PLC worker in a coupled circuit. Separate process per MCU launch. No full graphical transport, achieved-rate, audio/DMA, public TCG engine or license acceptance.')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    return int(failure is not None)

if __name__=='__main__':
    raise SystemExit(main())
