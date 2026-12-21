"""Independent fixture oracle: integrate kernel cycles and observe PWM voltages.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re
from fractions import Fraction


def normalized(run):
    origin, output = run['origin'], run['output']
    def rows(label, pattern):
        match = re.search('^'+label+'=(.*)$', output, re.M)
        assert match, label
        return [tuple(map(int, row)) for row in re.findall(pattern, match[1])]
    writes = rows('pwmWrites',r'(\d+):(\d+):(\d+):(\d+)@(\d+),')
    clocks = rows('pwmClocks',r'(\d+):(\d+):(\d+)@(\d+),')
    edges = rows('pwmEdges',r'(\d+)@(\d+),')
    irqs = rows('pwmIrqs',r'(\d+):(\d+)@(\d+),')
    return {'writes':[(*r[:-1],r[-1]-origin) for r in writes],
            'clocks':[(*r[:-1],r[-1]-origin) for r in clocks],
            'edges':[(level,at-origin) for level,at in edges],
            'irqs':[(line,level,at-origin) for line,level,at in irqs]}


def verify(trace, compare_irq):
    """Fixture PSC/ARR stay constant. CCR1 changes once through its preload.
    The oracle integrates clocks at integer ns and derives total counter ticks
    directly; it does not implement the IP's event/batching algorithm.
    """
    clocks, writes = trace['clocks'], trace['writes']
    assert clocks[0] == (16000000,0,0,0)
    assert clocks[-1][:3] == (168000000,0x980a,3)
    assert clocks[-2][0] == clocks[-1][0]
    def rate(row):
        hz, cfgr = row[:2]
        sysclk = (16000000,8000000,168000000)[(cfgr>>2)&3]
        ahb = (1,1,1,1,1,1,1,1,2,4,8,16,64,128,256,512)[(cfgr>>4)&15]
        assert Fraction(sysclk,ahb) == hz
        apb = (1,1,1,1,2,4,8,16)[(cfgr>>10)&7]
        return Fraction(hz*(1 if apb==1 else 2),apb)
    # Clocks change after materializing old-rate input cycles through their
    # accepted boundary. The fraction of an input cycle survives each switch.
    phase, clock_index = Fraction(0), 0
    inputs = [0]
    for ns in range(1,25001):
        while clock_index+1<len(clocks) and clocks[clock_index+1][-1]<=ns-1:
            clock_index += 1
        phase += rate(clocks[clock_index])/10**9
        inputs.append(phase.numerator//phase.denominator)
    timers = {}
    for timer in (2,3):
        own = [(reg,value,at) for kind,index,reg,value,at in writes if kind==1 and index==timer]
        def values(reg):
            return [(value,at) for r,value,at in own if r==reg]
        assert len(values(40))==len(values(44))==1
        controls = values(0)
        assert [v for v,_ in controls]==[1,0]
        start,stop = controls[0][1],controls[1][1]
        psc,arr = values(40)[0][0],values(44)[0][0]
        assert (psc,arr)==((15,9) if timer==2 else (31,4))
        enables = values(32)
        assert len(enables)==1 and enables[0][0]==(17 if timer==2 else 1)
        assert enables[0][1]<start
        period=(psc+1)*(arr+1)
        def uev_at(number):
            target=inputs[start]+number*period
            return next(ns for ns in range(start,25001) if inputs[ns]>=target)
        channels = {}
        for channel in (0,1) if timer==2 else (0,):
            ccr=values(52+4*channel)
            assert ccr and ccr[0][1]<values(20)[0][1]<start
            assert len(ccr)==(2 if timer==2 and channel==0 else 1)
            changes=[]
            for value,at in ccr[1:]:
                assert value==7 and start<at<stop
                completed=(inputs[at]-inputs[start])//period
                changes.append((completed+1,value))
            channels[channel]={'initial':ccr[0][0],'changes':changes}
        timers[timer]={'start':start,'stop':stop,'psc':psc,'arr':arr,'enable':enables[0][1],
                       'channels':channels,'updates':[uev_at(n) for n in (1,2,3)]}
    gpio=[(reg,value,at) for kind,index,reg,value,at in writes if kind==0 and index==0]
    assert [(reg,value) for reg,value,_ in gpio]==[(32,0x02000011),(0,0x200a),(20,0)]
    routes=((2,0,0,1),(2,1,1,1),(3,0,6,2))
    expected=[]
    mask=0
    for ns in range(25001):
        gp={reg:value for reg,value,at in gpio if at<=ns}
        level=0
        for output,(timer,channel,pin,af) in enumerate(routes):
            config=timers[timer]
            if ns<config['enable'] or ((gp.get(0,0)>>(2*pin))&3)!=2 or ((gp.get(32,0)>>(4*pin))&15)!=af:
                continue
            ticks=0
            if ns>=config['start']:
                ticks=(inputs[min(ns,config['stop'])]-inputs[config['start']])//(config['psc']+1)
            cnt=ticks%(config['arr']+1)
            updates=ticks//(config['arr']+1)
            cc=config['channels'][channel]
            ccr=cc['initial']
            for load,value in cc['changes']:
                if updates>=load:
                    ccr=value
            high=cnt<ccr
            if timer==2 and channel==1:
                high=not high
            if high:
                level|=1<<output
        if level!=mask:
            expected.append((level,ns));mask=level
    actual=trace['edges']
    assert len(actual)==len(expected),(len(actual),len(expected))
    for (level,at),(want,when) in zip(actual,expected):
        assert level==want and when<=at<=when+1,((level,at),(want,when))
    # IRQ sampling occurs before the next CPU cycle; the electrical sampler
    # may observe software-driven changes one ns later, without missing edges.
    irqs=trace['irqs']
    assert [line for line,_,_ in irqs]==[28]*6
    assert [value for _,value,_ in irqs]==[1,0,1,0,1,0]
    if compare_irq:
        previous=0;interrupts=[]
        for level,at in expected:
            if (previous&1) and not (level&1):
                interrupts.append(at)
            previous=level
        assert len(interrupts)==3
    else:
        interrupts=timers[2]['updates']
    for index,when in enumerate(interrupts):
        rise,fall=irqs[index*2][2],irqs[index*2+1][2]
        hz=next(row[0] for row in reversed(clocks) if row[-1]<=rise)
        bound=-(-10**9//hz)
        assert when<=rise<=when+bound and rise<fall<rise+1000
    return {'expectedEdges':expected,'interruptDeadlines':interrupts,
            'firstPulseBeforeCen':[(config['enable'],config['start']) for config in timers.values()],
            'granularityNs':1}
