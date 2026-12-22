"""Independent nominal single-stream burst oracle; no silicon latency claim.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re
from checked_dma_oracle import line, ticks_at, tick_deadline

CONFIGS={
    'b4-byte':(0,0,1,1,64,3,0),
    'b8-byte':(0,0,2,2,64,3,0),
    'b16-byte':(0,0,3,3,64,3,0),
    'b4-half':(1,1,1,1,64,3,0),
    'b8-half':(1,1,2,2,64,3,0),
    'b4-word':(2,2,1,1,64,3,0),
    'b-pack':(0,2,3,1,64,3,0),
    'burst-tail':(2,2,1,1,60,3,0),
    'burst-fe':(2,2,1,1,64,0,1),
}

def verify(run):
    output,mode=run['output'],run['mode']
    p,m,pb,mb,size,fth,fe=CONFIGS[mode]
    ram=list(map(int,line(output,'dmaRam').split(',')))
    data=list(map(int,line(output,'dmaData').split(',')))
    assert ram==[1,1,1 if fe else 7,1 if fe else 7,0x5a]
    assert data==([0]*16 if fe else [0x11223300+i if i<size//4 else 0 for i in range(16)])
    programs=[tuple(map(int,r.split(':'))) for r in line(output,'dmaPrograms').split(',')]
    events=[tuple(map(int,re.fullmatch(r'(\d+):(\d+)@(\d+)',r).groups())) for r in line(output,'dmaIrqs').split(',')]
    assert len(programs)==2 and len(events)==4
    assert [(irq,level) for irq,level,at in events]==[(56,1),(56,0)]*2
    assert not line(output,'dmaClocks')
    for i,(start,cr,count,source,destination,fcr) in enumerate(programs):
        expected=0x695|(p<<11)|(m<<13)|(pb<<21)|(mb<<23)
        assert cr==expected  # Recorded CPU write, not the post-refusal EN readback.
        assert count==size//(1<<p)
        assert fcr==(0xa4 if fe else 0x24|fth)
        assert destination==(0x20002100 if i else 0x20001000)
        assert source==0x20002000 if i else 0x08000000<=source<0x08100000
        phase=ticks_at(start,[(0,16000000)])
        # Immediate FE level is published at the next retired CPU instruction.
        cycles=1 if fe else count+size//(1<<m)
        due=tick_deadline(phase.numerator//phase.denominator+cycles,[(0,16000000)])
        assert events[2*i][2]==due,(mode,i,events[2*i][2],due)
        assert events[2*i+1][2]>due
    return dict(programs=programs,events=events,bytes=size,fifoError=bool(fe),nominal=True)
