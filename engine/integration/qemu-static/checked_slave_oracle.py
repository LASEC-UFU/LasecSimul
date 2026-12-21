"""Independent nominal TI decoder: per-kernel samples, quadrature position table.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re
from fractions import Fraction as F

def normalized(run):
    result={};origin=run['origin']
    for label in ('Writes','Clocks','Reads','Edges','Irqs'):
        line=re.search('^slave'+label+'=(.*)$',run['output'],re.M).group(1).strip()
        result[label]=[tuple(map(int,value.split(':')))+(int(at)-origin,) for value,at in (r.split('@') for r in line.split(',') if r)]
    result['Ram']=[int(v) for v in re.search('^slaveRam=(.*)$',run['output'],re.M).group(1).strip().strip(',').split(',')]
    return result

def verify(trace,mode):
    class Timer:
        def __init__(self):
            self.cr=0;self.sms=0;self.smcr=0;self.psc=0;self.aps=0;self.arr=0xffffffff;self.aar=self.arr
            self.cc=[0]*4;self.acc=[0]*4;self.cm=[0,0];self.ce=0;self.sr=0;self.dier=0;self.cnt=0;self.sub=0
            self.raw=0;self.filtered=[False,False];self.qual=[0,0];self.encoderEvents=[];self.triggerEvents=[]
        def inverted(self,c):return bool(self.ce&(2<<(4*c))) and not(self.ce&(8<<(4*c)))
        def update(self):
            self.aps=self.psc;self.aar=self.arr;self.acc=self.cc.copy();self.sr|=1
            if self.cr&8:self.cr&=~1
        def pulse(self):
            if not(self.cr&1) or not self.aar:return
            self.sub+=1
            if self.sub<=self.aps:return
            self.sub=0
            down=bool(self.cr&16)
            if (down and self.cnt==0) or (not down and self.cnt==self.aar):
                self.update();self.cnt=self.aar if down else 0
            else:self.cnt+=-1 if down else 1
            for c in (2,3):
                if self.cnt==self.acc[c] or (self.acc[c]>self.aar and self.cnt in (0,self.aar)):self.sr|=2<<c
        def internal(self):
            if self.sms in (1,2,3,7):return False
            if self.sms==5:return self.filtered[0]^self.inverted(0)
            return True
        def tick(self,ns):
            if self.internal():self.pulse()
            old=self.filtered.copy();changed=0
            for c in (0,1):
                level=bool(self.raw&(1<<c))
                if level==self.filtered[c]:self.qual[c]=0;continue
                self.qual[c]+=1
                length=8 if ((self.cm[0]>>(4+8*c))&15)==3 else 1
                if self.qual[c]==length:self.filtered[c]=level;self.qual[c]=0;changed|=1<<c
            if not changed:return
            if self.sms in (1,2,3):
                assert changed!=3,'fixture must have unambiguous quadrature'
                phase=lambda levels:sum(int(levels[c]^self.inverted(c))<<c for c in (0,1))
                positions={0:0,1:1,3:2,2:3};delta=(positions[phase(self.filtered)]-positions[phase(old)])%4
                assert delta in (1,3)
                self.cr=(self.cr&~16)|(16 if delta==3 else 0)
                selected=self.sms==3 or (self.sms==1 and changed==1) or (self.sms==2 and changed==2)
                if selected:self.pulse()
                self.encoderEvents.append((ns,changed,self.cnt,int(bool(self.cr&16))))
            elif self.sms>=4 and changed&1:
                level=self.filtered[0]^self.inverted(0)
                if self.sms==5:
                    if self.cr&1:self.sr|=64
                    self.triggerEvents.append((ns,int(level),self.cnt));return
                if not level:return
                self.sr|=64
                if self.sms==4:self.update();self.cnt=0;self.sub=0
                elif self.sms==6:self.cr|=1
                elif self.sms==7:self.pulse()
                self.triggerEvents.append((ns,1,self.cnt))
        def write(self,reg,value):
            if reg==0:
                if self.sms in (1,2,3):value=(value&~16)|(self.cr&16)
                self.cr=value
            elif reg==8:self.smcr=value;self.sms=value&7
            elif reg==40:self.psc=value
            elif reg==44:self.arr=value;self.aar=value
            elif reg in (24,28):self.cm[(reg-24)//4]=value
            elif reg in (52,56,60,64):
                c=(reg-52)//4;self.cc[c]=value
                if not(self.cm[c//2]&(8<<(8*(c%2)))):self.acc[c]=value
            elif reg==20:assert value==1;self.update();self.cnt=0;self.sub=0
            elif reg==16:self.sr&=value
            elif reg==12:self.dier=value
            elif reg==32:self.ce=value
            else:raise AssertionError((reg,value))
        def level(self):return self.cnt<=self.acc[2] if self.cr&16 else self.cnt<self.acc[2]
    clocks=trace['Clocks'];assert clocks[0]==(16000000,0,0,0) and clocks[-1][:3]==(16000000,0x1000,3)
    def rate(row):
        hz,cfgr=row[:2];assert hz==16000000 and not(cfgr&15)
        apb=(1,1,1,1,2,4,8,16)[(cfgr>>10)&7]
        return F(hz*(2 if apb>1 else 1),apb)
    t=Timer();writes={};reads={};gpio={}
    for w in trace['Writes']:writes.setdefault(w[-1],[]).append(w[:-1])
    for r in trace['Reads']:reads.setdefault(r[-1],[]).append(r[:-1])
    stimuli=[(6003,1),(6013,0),(8003,1),(10003,3),(12003,2),(14003,0),(16003,1),(18003,3),(20003,2),(22003,0),(24003,2),(26003,3),(28003,1),(30003,0)]
    source=dict(stimuli);phase=F(0);whole=0;clockIndex=0;expected=[];mask=0;rises=[];irq=False
    for ns in range(40001):
        if ns:
            phase+=rate(clocks[clockIndex])/10**9;cycles=int(phase)-whole;whole=int(phase)
            for _ in range(cycles):
                if clocks[clockIndex][2]&1:t.tick(ns)
        while clockIndex+1<len(clocks) and clocks[clockIndex+1][-1]<=ns:clockIndex+=1
        for kind,index,reg,value in writes.get(ns,[]):
            if kind==0:assert index==0;gpio[reg]=value
            else:assert index==2;t.write(reg,value)
        if ns in source:
            value=source[ns]
            for c in (0,1):
                if (t.raw^value)&(1<<c):t.qual[c]=0
            t.raw=value
        for index,reg,value in reads.get(ns,[]):
            assert index==2;wanted={0:t.cr,16:t.sr,36:t.cnt}[reg]
            assert value==wanted,(mode,ns,reg,value,wanted)
        active=bool(t.sr&t.dier)
        if active and not irq:rises.append(ns)
        irq=active
        if ns<=35000:
            level=int(bool(t.ce&0x100) and (gpio.get(0,0)>>4)&3==2 and (gpio.get(32,0)>>8)&15==1 and t.level())
            if level!=mask:expected.append((level,ns));mask=level
    assert len(expected)==len(trace['Edges']),(mode,len(expected),len(trace['Edges']),expected,trace['Edges'])
    for (want,when),(actual,at) in zip(expected,trace['Edges']):assert actual==want and when<=at<=when+1,(mode,(want,when),(actual,at))
    actual=[at for line,high,at in trace['Irqs'] if high];assert len(actual)==len(rises)==trace['Ram'][0],(mode,rises,actual,trace['Ram'][0])
    assert all(0<=at-when<=63 for when,at in zip(rises,actual)),(mode,rises,actual)
    irqCount=trace['Ram'][0];assert len(trace['Reads'])==irqCount*3+2
    for i in range(irqCount):
        assert [r[1] for r in trace['Reads'][3*i:3*i+3]]==[16,36,0]
        assert trace['Ram'][8+4*i:11+4*i]==[r[2] for r in trace['Reads'][3*i:3*i+3]]
        assert trace['Ram'][11+4*i]==44
    assert trace['Ram'][5]==t.cnt
    return dict(expectedEdges=expected,interruptDeadlines=rises,encoderEvents=t.encoderEvents,triggerEvents=t.triggerEvents,finalCounter=t.cnt,readChecks=len(trace['Reads']),granularityNs=1)
