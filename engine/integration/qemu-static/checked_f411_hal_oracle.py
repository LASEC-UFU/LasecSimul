"""Real HAL return/clock data and GPIO trace geometry, with 1us wire sampling.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re
def field(out,name):return re.search('^'+name+'=(.*)$',out,re.M).group(1).strip().strip(',')
def verify(run):
    out,mode=run['output'],run['mode'];assert 'pending=0' in out
    if run['clock']=='legacy':
        assert 'startup=unsupported leases=retired' in out;return dict(startupRefused=True)
    if mode in ('bad-flash','bad-vos','bad-flash-byte'):
        assert 'guard=refused leases=retired' in out;return dict(guardRefused=True)
    if mode=='stop':
        assert 'stop=1 callbacks=inert leases=retired' in out;return dict(stopped=True)
    ram=list(map(int,field(out,'halRam').split(',')))
    assert ram[:10]==[0x411ce641,0x01080600,0,0,0,100000000,100000000,50000000,100000000,1]
    assert ram[11]>=ram[10]+8 and ram[12]==0x5a
    writes=[tuple(map(int,re.fullmatch(r'(\d+):(\d+):(\d+):(\d+):(\d+)@(\d+)',s).groups())) for s in field(out,'halWrites').split(',')]
    if mode=='bad-gpio-byte':assert any(kind==0 and index==2 and offset==24 and value==1 and size==1 for kind,index,offset,value,size,at in writes)
    gpio=[(value,at) for kind,index,offset,value,size,at in writes if kind==0 and index==2 and offset==24 and size==4]
    assert [v for v,at in gpio]==[8192,536870912,8192,536870912]
    intervals=[gpio[i+1][1]-gpio[i][1] for i in range(3)]
    assert 2000000<=intervals[0]<=3002000
    assert abs(intervals[1]-3000000)<=2000 and abs(intervals[2]-2000000)<=2000
    edges=[tuple(map(int,s.split('@'))) for s in field(out,'halEdges').split(',')]
    assert edges==[(1 if v==8192 else 0,((at+999)//1000)*1000) for v,at in gpio]
    clock=[tuple(map(int,s.split('@'))) for s in field(out,'halClock').split(',')]
    assert len(clock)==1 and clock[0][0]==100000000
    assert any(kind==10 and offset==0 and value&7==3 and size==1 and at<clock[0][1] for kind,index,offset,value,size,at in writes)
    assert any(kind==11 and offset==0 and value==0xc000 and at<clock[0][1] for kind,index,offset,value,size,at in writes)
    assert any(kind==6 and index==1 and offset==96 and value==1 for kind,index,offset,value,size,at in writes)
    assert list(map(int,field(out,'halControl').split(',')))==[0x703,0xc000,0x100a]
    return dict(ram=ram,gpio=gpio,edges=edges,clock=clock,samplingNs=1000,realHalVersion='1.8.6')
