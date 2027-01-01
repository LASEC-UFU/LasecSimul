"""Link one closed CPU/timer-domain client to the verified complete Main graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path


if __name__=='__main__':
    base=Path(__file__).with_name('build_current_irq_benchmark.py');code=base.read_text()
    start=code.index("    bench=compile('benchmark'");end=code.index('    profiled=[]',start)
    code=code[:start]+"    bench=compile('domain',ROOT/'engine/tests/core_checked_owner_domain.cpp')\n"+code[end:]
    old="variants=[('benchmark',[]),('traced',[trace])]";assert code.count(old)==1
    code=code.replace(old,"variants=[('domain',[])]")
    code=code.replace('privateTraceUnits=1,','ownerDomainExperiment=True,privateTraceUnits=0,')
    old='inputs={str(f.resolve()):sha(f) for f in (a.core,Path(__file__),';assert code.count(old)==1
    code=code.replace(old,'inputs={str(f.resolve()):sha(f) for f in (a.core,BASE,Path(__file__),')
    exec(compile(code,str(base),'exec'),dict(__name__='__main__',__file__=__file__,BASE=base))
