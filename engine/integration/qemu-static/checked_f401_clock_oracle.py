"""Independent nominal F401 fixture clock/ready deadlines, in exact fractions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from fractions import Fraction
import re

def ceil(n):return (n.numerator+n.denominator-1)//n.denominator
def elapsed(cycle):
    total=Fraction(0)
    for low,high,hz in ((0,61,16000000),(61,85,84000000),(85,91,42000000),(91,97,8000000),(97,cycle,16000000)):
        if cycle>low:total+=Fraction((min(high,cycle)-low)*1000000000,hz)
    return ceil(total)

def verify(run):
    mode,out=run['mode'],run['output']
    assert 'pending=0' in out
    if run['clock']=='legacy':
        assert 'startup=unsupported leases=retired' in out
        return dict(refusedStartup=True)
    if mode in ('bad-pll','overclock'):
        assert 'invalidPll=refused registers=unpublished health=faulted leases=retired' in out
        return dict(refused=True)
    if mode=='stop':
        assert 'stopBeforeReady=1 deadlines=cancelled staleCallbacks=inert leases=retired' in out
        return dict(stoppedBeforeReady=True)
    match=re.search(r'clockTrace=(.*?) readyTrace=(.*?)\r?\n',out)
    assert match
    changes=[(int(hz),int(at)-run['origin']) for hz,at in re.findall(r'(\d+)@(\d+)',match[1])]
    ready=[(int(level),int(at)-run['origin']) for level,at in re.findall(r'(\d+)@(\d+)',match[2])]
    if mode=='irq':
        assert changes==[(84000000,4250)]
        assert ready==[(1,2250),(0,ceil(Fraction(2250)+Fraction(11*1000000000,16000000))),(1,4250),(0,ceil(Fraction(4250)+Fraction(11*1000000000,84000000)))]
        assert 'irq=1 systick=1' in out
    else:
        assert mode=='normal'
        assert changes==[(hz,elapsed(c)) for hz,c in zip((84000000,42000000,8000000,16000000),(61,85,91,97))]
        assert not ready and 'pins=4 irq=0 systick=0' in out
    return dict(changes=changes,ready=ready,nominal=True)
