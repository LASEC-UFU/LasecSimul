"""Independent nominal HAL DMA geometry, clock grants and physical UART frames.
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
    disconnected=run['mode']=='disconnected';wrong=run['mode']=='wrong';fifo=run['mode']=='fifo';negative=disconnected or wrong
    ram=list(map(int,field(out,'ioRam').split(',')))
    assert ram[:9]==[0x411ce641,0x01080600,0,0,0,100000000,100000000,50000000,100000000]
    assert ram[9:20]==[0,0,0,0,0,0 if negative else 1,0,5,0,0,0x5a]
    words=[0x55,0xaa,0,0xff,0x81,0x7e,0x42,0x24]
    assert ram[20:28]==([0]*8 if negative else words)
    assert ram[28:]==[0,0,0 if wrong else 1,0 if negative else 1,0 if wrong else 1,0,8 if negative else 0,8 if wrong else 0]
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
    # IRQ observation occurs when the native owner publishes its rounded
    # position, within one nominal 100MHz instruction of the module deadline.
    assert len(timer_rises)==5 and all(0<=actual-due<=10 for actual,due in zip(timer_rises,timer_due)),(timer_due,timer_rises)
    assert all(timer_rises[i+1]-timer_rises[i]==100000 for i in range(4))
    timer_clears=[at for off,v,at in timer if off==16 and v==0xfffffffe]
    timer_falls=[at for line,high,at in irqs if line==28 and not high]
    assert len(timer_clears)==len(timer_falls)==5
    assert all(due<=clear<=fall<=clear+64 for due,clear,fall in zip(timer_due,timer_clears,timer_falls))
    stop=next(at for off,v,at in timer if off==0 and not v&1 and at>start)
    assert timer_due[-1]<stop<timer_due[-1]+1000
    uart=[(off,v,at) for kind,index,off,v,size,at in writes if kind==4 and index==2]
    assert [v for off,v,at in uart if off==8]==[50]
    enabled=next(at for off,v,at in uart if off==12 and v&0x2000)
    assert not any(off==4 for off,v,at in uart)
    dma=[(off,v,at) for kind,index,off,v,size,at in writes if kind==9 and index==1]
    programs={}
    for base,direction,channel in ((0x88,0,4),(0xa0,1,3 if wrong else 4)):
        cr,started=next((v,at) for off,v,at in dma if off==base and v&1)
        assert (cr>>25)&7==channel and (cr>>6)&3==direction
        assert (cr>>13)&3==(2 if fifo else 0) and not cr&((3<<11)|(1<<8)|(1<<18)|(1<<5))
        assert [v for off,v,at in dma if off==base+4]==[8]
        assert [v for off,v,at in dma if off==base+8]==[0x40004404]
        memory=next(v for off,v,at in dma if off==base+12)
        assert not memory%4
        assert (0x08000000<=memory<0x08080000) if direction else (0x20000000<=memory<0x20020000)
        programs[direction]=(cr,started,memory)
    assert any(off==0 and v==0xffffffbf for off,v,at in uart)
    assert any(off==12 and v==0xfc0 for off,v,at in dma) and any(off==12 and v==0x3f0000 for off,v,at in dma)
    assert [v for off,v,at in dma if off in (0x9c,0xb4)]==[39 if fifo else 32]*2
    # Enabling TE sends an idle frame. TDR and shifter then pipeline eight
    # 8N1 frames. Every frame is 50 PCLK ticks/bit, 4 oscillator units/tick.
    begin=int(ut(enabled))+2000;expected=[(1,enabled)];level=True
    receive=[]
    for number,value in enumerate([] if wrong else words):
        origin=begin+number*2000;frame_at=ud(origin)

        bits=[0]+[(value>>bit)&1 for bit in range(8)]+[1]
        for position,bit in enumerate(bits):
            if bool(bit)!=level:expected.append((bit,ud(origin+position*200)));level=bool(bit)
        receive.append(ud(origin+1900)) # stop bit center: 9.5 bit periods
    sampled=[(high,((at+4)//5)*5) for high,at in expected]
    assert edges==sampled,(expected,edges)
    rx_rises=[at for line,high,at in irqs if line==38 and high]
    dr=[(v,at) for kind,index,offset,v,size,at in reads if offset==4]
    assert len(dr)==1 and dr[0][0]==0 and dr[0][1]<ud(begin)
    change=clock[0][1]
    def h_ticks(at):return F(min(at,change)*16000000+max(0,at-change)*100000000,10**9)
    def h_deadline(target):return ceil(F(change)+(F(target)-F(change*16000000,10**9))*10**9/100000000)
    def next_hclk(at,n=1):return h_deadline(int(h_ticks(at))+n)
    tx_expected=[] if wrong else [next_hclk(ud(begin+number*2000)) for number in (2,6)]
    assert [at for irq,high,at in irqs if irq==17 and high]==tx_expected,(tx_expected,irqs)
    rx_expected=[] if negative else ([next_hclk(receive[-1],2)] if fifo else [next_hclk(receive[n],2) for n in (3,7)])
    assert [at for irq,high,at in irqs if irq==16 and high]==rx_expected,(rx_expected,irqs)
    end=ud(begin+8*2000)
    assert (not rx_rises if wrong else len(rx_rises)==1 and 0<=rx_rises[0]-end<=10),(rx_rises,end)
    assert wrong or tx_expected[-1]<end
    ranges=[tuple(map(int,item.split(':'))) for item in field(out,'ioInvalidations').split(',') if item]
    rx_base=programs[0][2]
    assert ranges==([] if negative else [(rx_base+i,4 if fifo else 1) for i in range(0,8,4 if fifo else 1)])
    levels={}
    for line,high,at in irqs:
        assert high!=levels.get(line,0);levels[line]=high
    assert not any(levels.values()) and len(irqs)==10+2*len(tx_expected)+2*len(rx_expected)+(0 if wrong else 2)
    return dict(ram=ram,edges=edges,irqs=irqs,writes=writes,reads=reads,clock=clock,
                expectedEdges=expected,timerDeadlines=timer_due,receiveDeadlines=receive,
                invalidations=ranges,programs=programs,txDmaDeadlines=tx_expected,rxDmaDeadlines=rx_expected,irqPublicationToleranceNs=10,sampleNs=5,baud=1000000,timerPeriodNs=100000,cyclesExact=False)
