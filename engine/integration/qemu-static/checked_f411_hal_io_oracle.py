"""Independent nominal HAL UART/TIM geometry; no product encoder imports.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re
from fractions import Fraction as F
from checked_f401_hal_oracle import field

def ceil(v):return -(-v.numerator//v.denominator)
def rows(out,label):
    return [tuple(map(int,part.split(':')))+(int(at),) for part,at in (item.split('@') for item in field(out,label).split(','))]

def verify(run):
    out=run['output'];assert 'pending=0' in out and 'leases=retired' in out
    if run['clock']=='legacy':
        assert 'startup=unsupported' in out;return dict(startupRefused=True)
    if run['mode']=='stop':
        assert 'stop=1 callbacks=inert' in out;return dict(stopped=True)
    disconnected=run['mode']=='disconnected'
    ram=list(map(int,field(out,'ioRam').split(',')))
    assert ram[:9]==[0x411ce641,0x01080600,0,0,0,100000000,100000000,50000000,100000000]
    assert ram[9:20]==[0,0,0,0,0,0 if disconnected else 1,0,5,0,0,0x5a]
    words=[0x55,0xaa,0,0xff,0x81,0x7e,0x42,0x24]
    assert ram[20:]==([0]*8 if disconnected else words)
    writes=rows(out,'ioWrites');reads=rows(out,'ioReads');irqs=rows(out,'ioIrqs');edges=rows(out,'ioEdges');clock=rows(out,'ioClock')
    assert len(clock)==1 and clock[0][0]==100000000
    # Derive both bus oscillators from RCC configuration and the accepted HCLK
    # transition. Oscillator phase persists even while a peripheral is gated.
    events={0:{'hz':16000000,'cfgr':0}}
    for hz,at in clock:events.setdefault(at,{})['hz']=hz
    for kind,index,offset,value,size,at in writes:
        if (kind,index,offset)==(6,0,8):events.setdefault(at,{})['cfgr']=value
    def oscillator(multiplier,timer=False):
        segments=[];phase=F(0);hz=16000000;cfgr=0;start=0;rate=F(hz*multiplier)
        for at,event in sorted(events.items()):
            if at>start:
                segments.append((start,at,phase,rate));phase+=F(at-start,10**9)*rate
            hz=event.get('hz',hz);cfgr=event.get('cfgr',cfgr);assert not cfgr&0xf0
            divider=(1,1,1,1,2,4,8,16)[(cfgr>>10)&7]
            rate=F(hz*multiplier*(2 if timer and divider>1 else 1),divider);start=at
        segments.append((start,10**9,phase,rate))
        def ticks(at):
            for start,end,phase,rate in segments:
                if start<=at<end:return phase+F(at-start,10**9)*rate
            raise AssertionError(at)
        def deadline(target):
            for start,end,phase,rate in segments:
                at=F(start)+(target-phase)*10**9/rate
                if start<=at<=end:return ceil(at)
            raise AssertionError(target)
        return ticks,deadline
    tt,td=oscillator(1,True);ut,ud=oscillator(4)
    timer=[(offset,value,at) for kind,index,offset,value,size,at in writes if kind==5 and index==2]
    assert [v for off,v,at in timer if off==44]==[99] and [v for off,v,at in timer if off==40]==[99]
    start=next(at for off,v,at in timer if off==0 and v&1)
    timer_due=[td(int(tt(start))+10000*n) for n in range(1,6)]
    timer_rises=[at for line,high,at in irqs if line==28 and high]
    # The timer deadline belongs to its persistent bus oscillator. IRQ levels
    # are sampled before the next CPU grant, on the completed CPU edge grid.
    # With this single transition to 100 MHz, every CPU edge after the accepted
    # switch is 10 ns apart. Preserve the deadline; derive admission separately.
    change=clock[0][1];assert clock[0][0]==100000000 and all(due>change for due in timer_due)
    def admit(due):return change+ceil(F(due-change,10))*10
    admitted=[admit(due) for due in timer_due]
    assert timer_rises==admitted,(timer_due,admitted,timer_rises)
    timer_clears=[at for off,v,at in timer if off==16 and v==0xfffffffe]
    timer_falls=[at for line,high,at in irqs if line==28 and not high]
    assert len(timer_clears)==len(timer_falls)==5
    assert all(due<=clear<=fall<=clear+64 for due,clear,fall in zip(timer_due,timer_clears,timer_falls))
    stop=next(at for off,v,at in timer if off==0 and not v&1 and at>start)
    assert timer_due[-1]<stop<timer_due[-1]+1000
    uart=[(off,v,at) for kind,index,off,v,size,at in writes if kind==4 and index==2]
    assert [v for off,v,at in uart if off==8]==[50]
    enabled=next(at for off,v,at in uart if off==12 and v&0x2000)
    data=[(v,at) for off,v,at in uart if off==4];assert [v for v,at in data]==words
    # Enabling TE sends an idle frame. TDR and shifter then pipeline eight
    # 8N1 frames. Every frame is 50 PCLK ticks/bit, 4 oscillator units/tick.
    begin=int(ut(enabled))+2000;expected=[(1,enabled)];level=True
    receive=[]
    for number,(value,written) in enumerate(data):
        origin=begin+number*2000;frame_at=ud(origin)
        assert written<=frame_at and (not number or written>=ud(origin-2000))
        bits=[0]+[(value>>bit)&1 for bit in range(8)]+[1]
        for position,bit in enumerate(bits):
            if bool(bit)!=level:expected.append((bit,ud(origin+position*200)));level=bool(bit)
        receive.append(ud(origin+1900)) # stop bit center: 9.5 bit periods
    sampled=[(high,((at+4)//5)*5) for high,at in expected]
    assert edges==sampled,(expected,edges)
    rx_rises=[at for line,high,at in irqs if line==38 and high]
    dr=[(v,at) for kind,index,offset,v,size,at in reads if offset==4]
    if disconnected:assert not rx_rises and not dr
    else:
        assert rx_rises==[admit(due) for due in receive],(receive,rx_rises)
        assert [v for v,at in dr]==words and all(at>=due for (v,at),due in zip(dr,receive))
        falls=[at for line,high,at in irqs if line==38 and not high]
        assert len(falls)==8 and all(at<=fall<=at+64 for (v,at),fall in zip(dr,falls))
    assert len(irqs)==10+(0 if disconnected else 16)
    return dict(ram=ram,edges=edges,irqs=irqs,writes=writes,reads=reads,clock=clock,
                expectedEdges=expected,timerDeadlines=timer_due,receiveDeadlines=receive,
                sampleNs=5,baud=1000000,timerPeriodNs=100000,cyclesExact=False)
