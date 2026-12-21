"""Independent nominal clock sampling oracle for STM32 input capture.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from fractions import Fraction as F
import re

def normalized(run):
    out=run['output'];origin=run['origin'];result={}
    for name in ('Writes','Clocks','Irqs'):
        line=re.search('^capture'+name+'=(.*)$',out,re.M).group(1).strip()
        result[name]=[tuple(map(int,v.split(':')))+(int(at)-origin,) for v,at in (item.split('@') for item in line.split(',') if item)]
    result['Ram']=list(map(int,re.search('^captureRam=(.*)$',out,re.M).group(1).strip().strip(',').split(',')))
    return result

def verify(trace,mode):
    clocks=trace['Clocks'];writes=trace['Writes'];ram=trace['Ram']
    # Integrate continuous kernel phase; APB's x2 factor comes from RCC CFGR.
    def rate(cfgr):
        code=(cfgr>>10)&7;div=1 if code<4 else 1<<(code-3)
        return F(16000000*(2 if div>1 else 1),div)
    segments=[];phase=F(0);last=0;hz=F(16000000)
    for _,cfgr,_,at in clocks:
        phase+=F(at-last)*hz/10**9;segments.append((at,phase,rate(cfgr)));last=at;hz=rate(cfgr)
    def cycles(at):
        start,base,hz=next(s for s in reversed(segments) if s[0]<=at)
        return base+F(at-start)*hz/10**9
    cen=next(w[-1] for w in writes if w[:4]==(1,2,0,1))
    start=int(cycles(cen));events=[]
    for index in range(start+1,int(cycles(29000))+1):
        for n,(at,base,hz) in enumerate(segments):
            end=segments[n+1][0] if n+1<len(segments) else 30000
            instant=F(at)+(index-base)*10**9/hz
            if at<instant<=end:
                rounded=-(-instant.numerator//instant.denominator);events.append((rounded,index-start));break
    stimuli=[(7003,True),(7013,False),(10003,True),(10130 if mode=='over' else 12017,False)]
    if mode!='over':stimuli += [(16003,True),(18017,False),(22003,True),(24017,False)]
    # Evaluate each physical sampling instant rather than timer event deadlines.
    length=8 if mode=='filter' else 1;prescale=2 if mode=='prescale' else 1
    raw=False;filtered=False;count=0;selected=[0,0];captures=[];edge=0
    for at,cnt in events:
        while edge<len(stimuli) and stimuli[edge][0]<at:
            new=stimuli[edge][1]
            if new!=raw:count=0
            raw=new;edge+=1
        if raw==filtered:count=0;continue
        count+=1
        if count<length:continue
        count=0;filtered=raw;channel=0 if raw or mode=='over' else 1;selected[channel]+=1
        if selected[channel]%prescale==0:captures.append((at,channel,cnt))
    if mode=='over':
        assert len(captures)==2,captures
        assert ram[8]&0x202==0x202 and ram[9]==captures[-1][2],(ram,captures)
    else:
        assert len(captures)==ram[0],(captures,ram)
        for i,(at,ch,cnt) in enumerate(captures):
            assert ram[8+4*i]&(2<<ch) and ram[9+4*i+ch]==cnt,(mode,i,at,ch,cnt,ram)
    rises=[at for line,level,at in trace['Irqs'] if level]
    if mode=='over':expected=[captures[0][0]]
    else:expected=[c[0] for c in captures]
    assert len(rises)==len(expected),(rises,expected)
    assert all(0<=actual-wanted<=63 for actual,wanted in zip(rises,expected)),(rises,expected)
    return dict(captures=captures,irqPublication=rises,cen=cen,phase='exact Fraction',sampling='kernel cycle enumeration')
