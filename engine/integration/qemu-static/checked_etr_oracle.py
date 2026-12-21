"""Nominal ETR reference: asynchronous divider, kernel samples, counter ticks.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re
from fractions import Fraction as F

def normalized(run):
    result={};origin=run['origin']
    for label in ('Writes','Clocks','Reads','Edges','Irqs'):
        line=re.search('^etr'+label+'=(.*)$',run['output'],re.M).group(1).strip()
        result[label]=[tuple(map(int,value.split(':')))+(int(at)-origin,) for value,at in (r.split('@') for r in line.split(',') if r)]
    result['Ram']=[int(v) for v in re.search('^etrRam=(.*)$',run['output'],re.M).group(1).strip().strip(',').split(',')]
    return result

def verify(trace,mode):
    class Timer:
        def __init__(self):
            self.cr=0;self.smcr=0;self.psc=0;self.aps=0;self.arr=0xffffffff;self.aar=self.arr
            self.cc=0;self.acc=0;self.cm=0;self.ce=0;self.sr=0;self.dier=0;self.cnt=0;self.sub=0;self.cleared=False
            self.raw=0;self.ti=False;self.etr=False;self.qti=0;self.qetr=0;self.prescale=0;self.divided=False;self.events=[]
        def update(self):
            self.aps=self.psc;self.aar=self.arr;self.acc=self.cc;self.sr|=1;self.cleared=False
        def pulse(self):
            if not(self.cr&1) or not self.aar:return
            self.sub+=1
            if self.sub<=self.aps:return
            self.sub=0;down=bool(self.cr&16);center=bool(self.cr&96)
            turn=(self.cnt==1 if down else self.cnt==self.aar-1) if center else (self.cnt==0 if down else self.cnt==self.aar)
            if turn:
                if center:self.cnt+=-1 if down else 1;self.cr^=16
                else:self.cnt=self.aar if down else 0
                self.update()
            else:self.cnt+=-1 if down else 1
            for cc,flag in ((self.acc,8),(0,16),(0,2)):
                cms=(self.cr>>5)&3;direction=not cms or cms==3 or (cms==1)==bool(self.cr&16)
                if self.cnt==cc and direction:self.sr|=flag
        def clear(self):
            if self.cm&128 and self.etr:self.cleared=True
        def snapshot(self,bit,high):
            old=self.raw;self.raw=(old|(1<<bit)) if high else (old&~(1<<bit))
            if self.raw==old:return
            if bit==1:self.qti=0;return
            etps=(self.smcr>>12)&3;active=high^bool(self.smcr&0x8000);before=self.divided
            if not etps:self.divided=active
            elif active:
                self.prescale=(self.prescale+1)%(1<<etps);self.divided=self.prescale>=1<<(etps-1)
            if self.divided!=before:self.qetr=0
        def tick(self,ns):
            sms=self.smcr&7;ts=(self.smcr>>4)&7;ece=bool(self.smcr&0x4000);gate=self.etr if ts==7 else self.ti
            if not ece and sms!=7 and (sms!=5 or gate):self.pulse()
            oldti,oldetr=self.ti,self.etr
            if bool(self.raw&2)==self.ti:self.qti=0
            else:self.qti+=1;self.ti=bool(self.raw&2);self.qti=0
            if self.divided==self.etr:self.qetr=0
            else:
                self.qetr+=1;n=8 if (self.smcr>>8)&15==3 else 1
                if self.qetr==n:self.etr=self.divided;self.qetr=0
            changed=(self.etr!=oldetr) if ts==7 else (self.ti!=oldti)
            rising=self.etr if ts==7 else self.ti
            if sms>=4 and changed:
                if sms==5:
                    if self.cr&1:self.sr|=64
                elif rising:
                    self.sr|=64
                    if sms==4:self.update();self.cnt=0;self.sub=0
                    elif sms==6:self.cr|=1
                    elif sms==7 and not ece:self.pulse()
            gate=self.etr if ts==7 else self.ti
            if ece and self.etr!=oldetr and self.etr and (sms!=5 or gate):self.pulse()
            self.clear()
            if self.etr!=oldetr:self.events.append((ns,int(self.etr),self.cnt))
        def write(self,reg,value):
            if reg==0:
                if self.cr&96:value=(value&~16)|(self.cr&16)
                self.cr=value
            elif reg==8:
                self.smcr=value;self.prescale=0;self.divided=False if value&0x3000 else bool(self.raw&1)^bool(value&0x8000)
                self.etr=self.divided;self.qetr=0
            elif reg==40:self.psc=value
            elif reg==44:self.arr=value;self.aar=value
            elif reg==24:assert value==0x100
            elif reg==28:self.cm=value
            elif reg==60:
                self.cc=value
                if not self.cm&8:self.acc=value
            elif reg==20:self.update();self.cnt=0;self.sub=0;self.cr&=~16
            elif reg==16:self.sr&=value
            elif reg==12:self.dier=value
            elif reg==32:self.ce=value
            else:raise AssertionError((reg,value))
            self.clear()
        def level(self):
            if self.cleared:return False
            return self.cnt<=self.acc if self.cr&16 else self.cnt<self.acc
    clocks=trace['Clocks'];assert clocks[0]==(16000000,0,0,0) and clocks[-1][:3]==(16000000,0x1000,3),clocks
    def rate(row):
        hz,cfgr=row[:2];assert hz==16000000 and not(cfgr&15)
        apb=(1,1,1,1,2,4,8,16)[(cfgr>>10)&7];return F(hz*(2 if apb>1 else 1),apb)
    t=Timer();writes={};reads={};gpio={}
    for w in trace['Writes']:writes.setdefault(w[-1],[]).append(w[:-1])
    for r in trace['Reads']:reads.setdefault(r[-1],[]).append(r[:-1])
    source={6003:(0,True),6013:(0,False)}
    for i in range(16):source[8003+i*3000]=(0,True);source[9253+i*3000]=(0,False)
    for i in range(3):source[11017+i*18000]=(1,True);source[20017+i*18000]=(1,False)
    phase=F(0);whole=0;clockIndex=0;expected=[];mask=0;rises=[];irq=False
    for ns in range(80001):
        if ns:
            phase+=rate(clocks[clockIndex])/10**9;cycles=int(phase)-whole;whole=int(phase)
            for _ in range(cycles):
                if clocks[clockIndex][2]&1:t.tick(ns)
        while clockIndex+1<len(clocks) and clocks[clockIndex+1][-1]<=ns:clockIndex+=1
        for kind,index,reg,value in writes.get(ns,[]):
            if kind==0:assert index==0;gpio[reg]=value
            else:assert index==2;t.write(reg,value)
        if ns in source:t.snapshot(*source[ns])
        for index,reg,value in reads.get(ns,[]):
            assert index==2;wanted={0:t.cr,16:t.sr,36:t.cnt}[reg];assert value==wanted,(mode,ns,reg,value,wanted)
        active=bool(t.sr&t.dier)
        if active and not irq:rises.append(ns)
        irq=active
        if ns<=75000:
            level=int(bool(t.ce&0x100) and (gpio.get(0,0)>>4)&3==2 and (gpio.get(32,0)>>8)&15==1 and t.level())
            if level!=mask:expected.append((level,ns));mask=level
    assert len(expected)==len(trace['Edges']),(mode,expected,trace['Edges'])
    for (want,when),(actual,at) in zip(expected,trace['Edges']):assert actual==want and when<=at<=when+1,(mode,(want,when),(actual,at))
    actual=[at for line,high,at in trace['Irqs'] if high];assert len(actual)==len(rises)==trace['Ram'][0],(mode,rises,actual,trace['Ram'][0])
    assert all(0<=at-when<=63 for when,at in zip(rises,actual)),(mode,rises,actual)
    irqCount=trace['Ram'][0];assert len(trace['Reads'])==irqCount*3+2
    for i in range(irqCount):
        assert trace['Ram'][8+4*i:11+4*i]==[r[2] for r in trace['Reads'][3*i:3*i+3]]
        assert trace['Ram'][11+4*i]==44
    assert trace['Ram'][5]==t.cnt
    return dict(expectedEdges=expected,interruptDeadlines=rises,etrEvents=t.events,finalCounter=t.cnt,readChecks=len(trace['Reads']),granularityNs=1,dividerPhase='nominal MSB, zero phase at binding')
