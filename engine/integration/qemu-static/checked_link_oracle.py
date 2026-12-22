"""Independent simultaneous-kernel reference for nominal TRGO/ITR wiring.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re
from fractions import Fraction as F

def normalized(run):
    result={};origin=run['origin']
    for label in ('Writes','Clocks','Reads','Edges','Irqs'):
        line=re.search('^link'+label+'=(.*)$',run['output'],re.M).group(1).strip()
        result[label]=[tuple(map(int,value.split(':')))+(int(at)-origin,) for value,at in (r.split('@') for r in line.split(',') if r)]
    result['Ram']=[int(v) for v in re.search('^linkRam=(.*)$',run['output'],re.M).group(1).strip().strip(',').split(',')]
    return result

def verify(trace,mode):
    class Timer:
        def __init__(self,bits):
            self.cr=0;self.cr2=0;self.smcr=0;self.psc=0;self.aps=0;self.arr=(1<<bits)-1;self.aar=self.arr
            self.cc=[0]*4;self.acc=[0]*4;self.cm=[0,0];self.ce=0;self.sr=0;self.dier=0;self.cnt=0;self.sub=0
            self.itr=False;self.seq=0;self.high=False;self.pending=False;self.turns=[];self.capture_div=[0]*4;self.captures=[]
        def mms(self):return (self.cr2>>4)&7
        def strobe(self):self.seq+=1;self.high=True
        def update(self,ns):
            self.aps=self.psc;self.aar=self.arr;self.acc=self.cc.copy();self.sr|=1
            if self.mms()==2:self.strobe()
            self.turns.append(ns)
        def reset(self,ns,triggered):
            self.update(ns);self.cnt=0;self.sub=0
            if self.cr&96:self.cr&=~16
            if self.mms()==0:
                if triggered:self.pending=True
                else:self.strobe()
        def pulse(self,ns):
            if not(self.cr&1) or not self.aar:return
            self.sub+=1
            if self.sub<=self.aps:return
            self.sub=0;down=bool(self.cr&16);center=bool(self.cr&96)
            turn=(self.cnt==1 if down else self.cnt==self.aar-1) if center else (self.cnt==0 if down else self.cnt==self.aar)
            if turn:
                if center:self.cnt+=-1 if down else 1;self.cr^=16
                else:self.cnt=self.aar if down else 0
                self.update(ns)
            else:self.cnt+=-1 if down else 1
            cms=(self.cr>>5)&3;direction=not cms or cms==3 or (cms==1)==bool(self.cr&16)
            for c,cc in enumerate(self.acc):
                if (self.cm[c//2]>>(8*(c%2)))&3:continue
                if self.cnt==cc and direction:
                    self.sr|=2<<c
                    if c==0 and self.mms()==3:self.strobe()
        def tick(self,ns):
            self.high=False
            if self.pending:self.pending=False;self.strobe()
            sms=self.smcr&7
            if sms!=7 and (sms!=5 or self.itr):self.pulse(ns)
        def input(self,level,event,ns):
            old=self.itr;self.itr=level;sms=self.smcr&7
            rising=event or (level and not old)
            def captures():
                for c in range(4):
                    cfg=(self.cm[c//2]>>(8*(c%2)))&255
                    if cfg&3!=3 or not(self.ce&(1<<(4*c))):continue
                    self.capture_div[c]+=1
                    if self.capture_div[c]<(1<<((cfg>>2)&3)):continue
                    self.capture_div[c]=0
                    if self.sr&(2<<c):self.sr|=512<<c
                    self.sr|=2<<c;self.cc[c]=self.acc[c]=self.cnt;self.captures.append((c,self.cnt,ns))
                    if c==0 and self.mms()==3:self.strobe()
            if rising and sms!=7:captures()
            if sms==5:
                if old!=level and self.cr&1:self.sr|=64
            elif sms>=4 and rising:
                self.sr|=64
                if sms==4:self.reset(ns,True)
                elif sms==6:self.cr|=1
                elif sms==7:self.pulse(ns)
            if rising and sms==7:captures()
        def write(self,reg,value,ns):
            if reg==0:
                if self.cr&96:value=(value&~16)|(self.cr&16)
                self.cr=value
            elif reg==4:self.cr2=value
            elif reg==8:self.smcr=value
            elif reg==40:self.psc=value
            elif reg==44:self.arr=value;self.aar=value
            elif reg in (24,28):
                bank=(reg-24)//4
                for c in (bank*2,bank*2+1):
                    if (self.cm[bank]>>(8*(c%2)))&255 != (value>>(8*(c%2)))&255:self.capture_div[c]=0
                self.cm[bank]=value
            elif reg in (52,56,60,64):
                c=(reg-52)//4;self.cc[c]=value
                if not self.cm[c//2]&(8<<(8*(c%2))):self.acc[c]=value
            elif reg==20:assert value==1;self.reset(ns,False)
            elif reg==16:self.sr&=value
            elif reg==12:self.dier=value
            elif reg==32:
                for c in range(4):
                    if not(value&(1<<(4*c))) or (self.ce^value)&(1<<(4*c)):self.capture_div[c]=0
                self.ce=value
            else:raise AssertionError((reg,value))
        def read(self,reg):
            if reg in (0,16,36):return {0:self.cr,16:self.sr,36:self.cnt}[reg]
            assert reg in (52,56,60,64),reg
            c=(reg-52)//4
            if (self.cm[c//2]>>(8*(c%2)))&3:self.sr&=~(2<<c)
            return self.cc[c]
        def ref(self,c):
            if (self.cm[c//2]>>(8*(c%2)))&3:return False
            m=(self.cm[c//2]>>(4+8*(c%2)))&7
            if m not in (6,7):return False
            high=self.cnt<=self.acc[c] if self.cr&16 else self.cnt<self.acc[c]
            return high if m==6 else not high
        def signal(self):
            m=self.mms()
            if m in (0,2,3):return self.high
            if m==1:return bool(self.cr&1)
            return self.ref(m-4)
    clocks=trace['Clocks'];assert clocks[0]==(16000000,0,0,0) and clocks[-1][:3]==(16000000,0x1000,3),clocks
    def rate(row):
        hz,cfgr=row[:2];assert hz==16000000 and not(cfgr&15)
        apb=(1,1,1,1,2,4,8,16)[(cfgr>>10)&7];return F(hz*(2 if apb>1 else 1),apb)
    timers=[Timer(32),Timer(16)];stamps=[(False,0),(False,0)];triggers=[]
    def settle(ns):
        for _ in range(32):
            signals=[(t.signal(),t.seq) for t in timers]
            changed=signals!=stamps
            old=stamps.copy();stamps[:]=signals
            for target,source in ((0,1),(1,0)):
                level,seq=signals[source];event=seq>old[source][1]
                if target==1 and (event or level!=old[source][0]):triggers.append((ns,int(level),int(event)))
                timers[target].input(level,event,ns)
            if not changed:return
        raise AssertionError('nonconvergent reference')
    writes={};reads={};gpio={}
    for w in trace['Writes']:writes.setdefault(w[-1],[]).append(w[:-1])
    for r in trace['Reads']:reads.setdefault(r[-1],[]).append(r[:-1])
    phase=F(0);whole=0;clockIndex=0;expected=[];mask=0;rises=[];irq=False
    for ns in range(80001):
        if ns:
            phase+=rate(clocks[clockIndex])/10**9;cycles=int(phase)-whole;whole=int(phase)
            for _ in range(cycles):
                for i,t in enumerate(timers):
                    if clocks[clockIndex][2]&(1<<i):t.tick(ns)
                settle(ns)
        while clockIndex+1<len(clocks) and clocks[clockIndex+1][-1]<=ns:clockIndex+=1
        for kind,index,reg,value in writes.get(ns,[]):
            if kind==0:assert index==0;gpio[reg]=value
            else:timers[index-2].write(reg,value,ns);settle(ns)
        for index,reg,value in reads.get(ns,[]):
            t=timers[index-2];wanted=t.read(reg);assert value==wanted,(mode,ns,index,reg,value,wanted)
        active=bool(timers[1].sr&timers[1].dier)
        if active and not irq:rises.append(ns)
        irq=active
        if ns<=75000:
            level=0
            for i,pin,af in ((0,0,1),(1,6,2)):
                if timers[i].ce&1 and (gpio.get(0,0)>>(2*pin))&3==2 and (gpio.get(32,0)>>(4*pin))&15==af and timers[i].ref(0):level|=1<<i
            if level!=mask:expected.append((level,ns));mask=level
    assert len(expected)==len(trace['Edges']),(mode,expected,trace['Edges'])
    for (want,when),(actual,at) in zip(expected,trace['Edges']):assert actual==want and when<=at<=when+1,(mode,(want,when),(actual,at))
    actual=[at for line,high,at in trace['Irqs'] if high];assert len(actual)==len(rises)==trace['Ram'][0],(mode,rises,actual,trace['Ram'][0])
    assert all(0<=at-when<=63 for when,at in zip(rises,actual)),(mode,rises,actual)
    count=trace['Ram'][0];trc=mode.startswith('trc-');stride=5 if trc else 4;read_count=4 if trc else 3
    assert len(trace['Reads'])==count*read_count+3
    for i in range(count):
        assert trace['Ram'][8+stride*i:11+stride*i]==[r[2] for r in trace['Reads'][read_count*i:read_count*i+3]]
        assert trace['Ram'][11+stride*i]==45
        if trc:assert trace['Ram'][12+stride*i]==trace['Reads'][read_count*i+3][2]
    assert trace['Ram'][5]==timers[1].cnt
    if trc:assert timers[1].captures
    return dict(expectedEdges=expected,interruptDeadlines=rises,trgo=triggers,captures=timers[1].captures,masterCounter=timers[0].cnt,slaveCounter=timers[1].cnt,readChecks=len(trace['Reads']),granularityNs=1,resetRelay='nominal one kernel cycle')
