"""Independent per-kernel-tick center PWM reference, with exact RCC phase.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re
from fractions import Fraction as F

def normalized(run):
    result={};origin=run['origin']
    for label in ('Writes','Clocks','Reads','Edges','Irqs'):
        line=re.search('^center'+label+'=(.*)$',run['output'],re.M).group(1).strip()
        result[label]=[tuple(map(int,value.split(':')))+(int(at)-origin,) for value,at in (r.split('@') for r in line.split(',') if r)]
    return result

def verify(trace,mode):
    def rate(clock):
        hz,cfgr=clock[:2];sysclk=(16000000,8000000,168000000)[(cfgr>>2)&3]
        ahb=(1,1,1,1,1,1,1,1,2,4,8,16,64,128,256,512)[(cfgr>>4)&15]
        assert F(sysclk,ahb)==hz
        apb=(1,1,1,1,2,4,8,16)[(cfgr>>10)&7]
        return F(hz*(2 if apb>1 else 1),apb)
    class Timer:
        def __init__(self,bits):
            self.cr=0;self.psc=0;self.arr=(1<<bits)-1;self.aps=0;self.aar=self.arr;self.sub=0;self.cnt=0;self.sr=0;self.dier=0
            self.cc=[0]*4;self.acc=[0]*4;self.cm=[0,0];self.ce=0;self.loads=[];self.turns=[]
        def update(self,ns):
            self.aps=self.psc;self.aar=self.arr;self.acc=self.cc.copy();self.sr|=1;self.loads.append((ns,self.acc[0]))
        def tick(self,ns):
            if not(self.cr&1) or not self.aar:return
            self.sub+=1
            if self.sub<=self.aps:return
            self.sub=0;down=bool(self.cr&16)
            self.cnt+=-1 if down else 1
            if self.cnt in (0,self.aar):
                self.cr^=16;self.turns.append((ns,self.cnt));self.update(ns)
            down=bool(self.cr&16);cms=(self.cr>>5)&3
            for c in range(4):
                if self.cnt==self.acc[c] and (cms==3 or (cms==1)==down):self.sr|=2<<c
                elif self.cnt==self.aar and self.acc[c]>self.aar:self.sr|=2<<c
        def write(self,reg,value,ns):
            if reg==0:
                if self.cr&96:value=(value&~16)|(self.cr&16)
                self.cr=value
            elif reg==40:self.psc=value
            elif reg==44:self.arr=value;self.aar=value
            elif reg==24:self.cm[0]=value
            elif reg==28:self.cm[1]=value
            elif reg in (52,56,60,64):
                c=(reg-52)//4;self.cc[c]=value
                if not(self.cm[c//2]&(8<<(8*(c%2)))):self.acc[c]=value
            elif reg==20:
                assert value==1;self.update(ns);self.cnt=0;self.sub=0;self.cr&=~16
            elif reg==16:self.sr&=value
            elif reg==12:self.dier=value
            elif reg==32:self.ce=value
            else:raise AssertionError((reg,value))
        def level(self,c):
            active=self.cnt<=self.acc[c] if self.cr&16 else self.cnt<self.acc[c]
            pwm=(self.cm[c//2]>>(4+8*(c%2)))&7;assert pwm in (6,7)
            return active if pwm==6 else not active
    clocks=trace['Clocks'];assert clocks[0]==(16000000,0,0,0)
    assert clocks[-1][:3]==(168000000,0x980a,3)
    timers={2:Timer(32),3:Timer(16)};writes={};reads={}
    for w in trace['Writes']:writes.setdefault(w[-1],[]).append(w[:-1])
    for r in trace['Reads']:reads.setdefault(r[-1],[]).append(r[:-1])
    gpio={};phase=F(0);whole=0;clockIndex=0;expected=[];mask=0;rises=[];irq=False
    for ns in range(30001):
        if ns:
            phase+=rate(clocks[clockIndex])/10**9;cycles=int(phase)-whole;whole=int(phase)
            for _ in range(cycles):
                for index,t in timers.items():
                    if clocks[clockIndex][2]&(1<<(index-2)):t.tick(ns)
        while clockIndex+1<len(clocks) and clocks[clockIndex+1][-1]<=ns:clockIndex+=1
        for kind,index,reg,value in writes.get(ns,[]):
            if kind==0:assert index==0;gpio[reg]=value
            else:timers[index].write(reg,value,ns)
        for index,reg,value in reads.get(ns,[]):
            t=timers[index];wanted={0:t.cr,16:t.sr,36:t.cnt}[reg]
            assert value==wanted,(mode,ns,index,reg,value,wanted)
        active=bool(timers[2].sr&timers[2].dier)
        if active and not irq:rises.append(ns)
        irq=active
        if ns<=25000:
            level=0
            for out,(index,ch,pin,af) in enumerate(((2,0,0,1),(2,1,1,1),(3,0,6,2))):
                t=timers[index]
                if not(t.ce&(1<<(4*ch))) or ((gpio.get(0,0)>>(2*pin))&3)!=2 or ((gpio.get(32,0)>>(4*pin))&15)!=af:continue
                if t.level(ch):level|=1<<out
            if level!=mask:expected.append((level,ns));mask=level
    assert len(expected)==len(trace['Edges']),(mode,len(expected),len(trace['Edges']))
    for (want,when),(actual,at) in zip(expected,trace['Edges']):assert actual==want and when<=at<=when+1,(mode,(want,when),(actual,at))
    actual=[at for line,high,at in trace['Irqs'] if high];assert len(actual)==len(rises)==3,(mode,rises,actual)
    for when,at in zip(rises,actual):
        hz=next(r[0] for r in reversed(clocks) if r[-1]<=at)
        assert 0<=at-when<=-(-10**9//hz),(mode,when,at)
    cms=int(mode[-1]);assert all((w[3]&96)==cms<<5 for w in trace['Writes'] if w[:3]==(1,2,0) and w[3])
    loads=timers[2].loads;firstNew=next(ns for ns,cc in loads if cc==7)
    return dict(expectedEdges=expected,interruptDeadlines=rises,ccr7LoadedAt=firstNew,turns=timers[2].turns,readChecks=len(trace['Reads']),granularityNs=1)
