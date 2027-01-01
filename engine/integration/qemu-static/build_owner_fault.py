"""Build a real BusFault client and own ARM fixture on the current Main graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('build_current_irq_benchmark.py');code=base.read_text()
    start=code.index("    bench=compile('benchmark'");end=code.index('    profiled=[]',start)
    code=code[:start]+'''    arm=Path('C:/SourceCode/tools/msys64/ucrt64/bin/arm-none-eabi-gcc.exe')
    objcopy=arm.with_name('arm-none-eabi-objcopy.exe');firmware=ROOT/'engine/benchmarks/firmware/stm32/owner_domain_fault.S'
    env['PATH']=str(arm.parent)+';'+env['PATH']
    for file in (arm,objcopy,firmware):inputs[str(file.resolve())]=sha(file)
    elf=out/'fault.elf';binary=out/'fault.bin'
    run('fault-firmware',[arm,'-mcpu=cortex-m4','-mthumb','-nostdlib','-Wl,--entry=reset','-Wl,--section-start=.text=0',firmware,'-o',elf])
    run('fault-binary',[objcopy,'-O','binary',elf,binary])
    for file in (elf,binary):artifacts[str(file)]=sha(file)
    bench=compile('fault',ROOT/'engine/tests/core_checked_owner_fault.cpp')
'''+code[end:]
    old="variants=[('benchmark',[]),('traced',[trace])]";assert code.count(old)==1
    code=code.replace(old,"variants=[('fault',[])]").replace('privateTraceUnits=1,','ownerFaultExperiment=True,firmware=str(binary),privateTraceUnits=0,')
    old='inputs={str(f.resolve()):sha(f) for f in (a.core,Path(__file__),';assert code.count(old)==1
    code=code.replace(old,'inputs={str(f.resolve()):sha(f) for f in (a.core,BASE,Path(__file__),')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
