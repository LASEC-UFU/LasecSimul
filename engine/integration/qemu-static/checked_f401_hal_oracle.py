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
    assert ram[:10]==[0x48414c34,0x01080600,0,0,0,84000000,84000000,42000000,84000000,1]
    assert ram[11]>=ram[10]+8 and ram[12]==0x5a
    writes=[tuple(map(int,re.fullmatch(r'(\d+):(\d+):(\d+):(\d+):(\d+)@(\d+)',s).groups())) for s in field(out,'halWrites').split(',')]
    if mode=='bad-gpio-byte':assert any(kind==0 and index==0 and offset==24 and value==1 and size==1 for kind,index,offset,value,size,at in writes)
    gpio=[(value,at) for kind,index,offset,value,size,at in writes if kind==0 and offset==24 and size==4]
    assert [v for v,at in gpio]==[1,65536,1,65536]
    intervals=[gpio[i+1][1]-gpio[i][1] for i in range(3)]
    assert 2000000<=intervals[0]<=3002000
    assert abs(intervals[1]-3000000)<=2000 and abs(intervals[2]-2000000)<=2000
    edges=[tuple(map(int,s.split('@'))) for s in field(out,'halEdges').split(',')]
    edgeWrites=[(value,at) for kind,index,offset,value,size,at in writes if kind==0 and index==0 and offset==24 and (size==4 or mode=='bad-gpio-byte' and size==1)]
    expected=[]
    for value,at in edgeWrites:
        level=1 if value==1 else 0
        if not expected or expected[-1][0]!=level:expected.append((level,((at+999)//1000)*1000))
    assert edges==expected
    clock=[tuple(map(int,s.split('@'))) for s in field(out,'halClock').split(',')]
    assert len(clock)==1 and clock[0][0]==84000000
    assert any(kind==10 and offset==0 and value&7==2 and size==1 and at<clock[0][1] for kind,index,offset,value,size,at in writes)
    assert any(kind==11 and offset==0 and value==0x8000 and at<clock[0][1] for kind,index,offset,value,size,at in writes)
    assert any(kind==6 and index==1 and offset==96 and value==1 for kind,index,offset,value,size,at in writes)
    assert list(map(int,field(out,'halControl').split(',')))==[0x702,0x8000,0x100a]
    return dict(ram=ram,gpio=gpio,edges=edges,clock=clock,samplingNs=1000,realHalVersion='1.8.6')
