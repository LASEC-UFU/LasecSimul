"""Private IRQ experiment: distinguish a larger cap from temporal batching.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import sys
BASE=Path(__file__).with_name('build_current_irq_benchmark.py')
COARSE='--coarse' in sys.argv
if COARSE:sys.argv.remove('--coarse')
DIAGNOSE='--diagnose' in sys.argv
if DIAGNOSE:sys.argv.remove('--diagnose')

def quantum(body):
    old='m_continuous?std::min<uint64_t>(1,lq_clock_budget';assert body.count(old)==2
    body=body.replace(old,'m_continuous?std::min<uint64_t>(16,lq_clock_budget')
    if COARSE:
        old='if(m_continuous){arm(std::min(horizon,edgeNs(1)));return;}'
        assert body.count(old)==1
        body=body.replace(old,'if(m_continuous){arm(std::min(horizon,edgeNs(16)));return;}')
    return body

if __name__=='__main__':
    code=BASE.read_text(encoding='utf-8')
    if DIAGNOSE:
        old="template=original if body is not None else ROOT/'core/src/main.cpp'"
        assert code.count(old)==1
        code=code.replace(old,"template=original if body is not None and original!=ROOT/'engine/tests/core_checked_irq_bench.cpp' else ROOT/'core/src/main.cpp'")
        old="bench=compile('benchmark',ROOT/'engine/tests/core_checked_irq_bench.cpp')"
        assert code.count(old)==1
        code=code.replace(old,"""benchmarkSource=ROOT/'engine/tests/core_checked_irq_bench.cpp'
    benchmarkBody=benchmarkSource.read_text(encoding='utf-8')
    check='CHECK(scheduler.nowNs()==end && session.mcuComponentForTesting(chip)->firmwareRunning() && word(1)==44);'
    assert benchmarkBody.count(check)==1
    diagnostic='std::cerr << "irqDiagnostic now=" << scheduler.nowNs() << " expected=" << end << " running=" << session.mcuComponentForTesting(chip)->firmwareRunning() << " marker=" << word(1) << "\\\\n" << session.mcuComponentForTesting(chip)->qemuLogs() << "\\\\n";'
    benchmarkBody=benchmarkBody.replace(check,diagnostic+check)
    bench=compile('benchmark',benchmarkSource,benchmarkBody)""")
    old="variants=[('benchmark',[]),('traced',[trace])]";assert code.count(old)==1
    code=code.replace(old,"experiment=compile('quantum',ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp',quantum((ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp').read_text(encoding='utf-8')))\n    variants=[('benchmark',[experiment]),('traced',[trace,experiment])]")
    old='env=vc_environment();commands=[];artifacts={}';assert code.count(old)==1
    code=code.replace(old,'inputs[str(BASE.resolve())]=sha(BASE);env=vc_environment();commands=[];artifacts={}')
    old='currentCoreObjectGraph=True,productObjectsRebuilt=0';assert code.count(old)==1
    code=code.replace(old,'currentCoreObjectGraph=True,experimentalQuantum=16,coarseScheduling=COARSE,diagnostics=DIAGNOSE,productionPromotion=False,productObjectsRebuilt=0')
    exec(compile(code,str(BASE),'exec'),dict(__name__='__main__',__file__=__file__,BASE=BASE,COARSE=COARSE,DIAGNOSE=DIAGNOSE,quantum=quantum))
