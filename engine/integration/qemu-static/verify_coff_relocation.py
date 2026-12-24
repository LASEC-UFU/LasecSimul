"""Compare copied MSVC objects after removing only non-runtime COFF metadata.
Original objects are never edited; normalized copies must never be linked.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
from test_service_api import sha,save


def layout(data):
    if data[:4]==b'\0\0\xff\xff':
        assert len(data)>=56 and struct.unpack_from('<H',data,4)[0]==2 and struct.unpack_from('<H',data,6)[0]==0x8664
        start=56;count=struct.unpack_from('<I',data,44)[0];stamp=8
    else:
        assert len(data)>=20 and struct.unpack_from('<H',data,0)[0]==0x8664 and struct.unpack_from('<H',data,16)[0]==0
        start=20;count=struct.unpack_from('<H',data,2)[0];stamp=4
    assert count and start+count*40<=len(data)
    checksum=[]
    for i in range(count):
        row=struct.unpack_from('<8sIIIIIIHHI',data,start+40*i)
        if row[0].rstrip(b'\0')==b'.chks64':
            flags=row[-1]
            assert flags&0x800 and flags&0x200 and not flags&0xe00000e0
            checksum.append(dict(section=i,flags=flags,size=row[3]))
    return stamp,checksum


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('before','after','output'):p.add_argument('--'+key,type=Path,required=True)
    a=p.parse_args()
    for key in ('before','after','output'):setattr(a,key,getattr(a,key).resolve())
    out=a.output;out.mkdir(parents=True,exist_ok=False);objcopy=Path('C:/SourceCode/tools/msys64/ucrt64/bin/objcopy.exe');assert objcopy.is_file()
    env=dict(os.environ);env['PATH']=str(objcopy.parent)+';'+env['PATH'];rows=[];commands=[]
    for group in ('lasecsimul_test_common','lqemu_checked_host'):
        files=sorted((a.before/('CMakeFiles/'+group+'.dir')).rglob('*.obj'));assert len(files)==(80 if group=='lasecsimul_test_common' else 37)
        for original in files:
            relative=original.relative_to(a.before);current=a.after/relative;assert current.is_file();digests={};raw_hashes={};metadata={}
            for label,path in (('before',original),('after',current)):
                raw=path.read_bytes();_,checks=layout(raw);raw_hashes[label]=sha(path);metadata[label]=checks
                target=out/(str(len(rows))+'-'+label+'.obj')
                cmd=[str(objcopy),'--strip-debug','--remove-section=.chks64',str(path),str(target)]
                r=subprocess.run(cmd,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=30)
                log=out/(str(len(rows))+'-'+label+'.log');log.write_bytes(r.stdout)
                commands.append(dict(command=cmd,returncode=r.returncode,log=log.name,logSha256=sha(log)));assert not r.returncode,(relative,r.stdout)
                normalized=bytearray(target.read_bytes());stamp,checks=layout(normalized);assert not checks
                normalized[stamp:stamp+4]=b'\0'*4;target.write_bytes(normalized);digests[label]=sha(target)
                assert sha(path)==raw_hashes[label],path
            rows.append(dict(group=group,path=str(relative),raw=raw_hashes,normalized=digests,rawEqual=raw_hashes['before']==raw_hashes['after'],
                normalizedEqual=digests['before']==digests['after'],checksumSections=metadata))
    common=[r for r in rows if r['group']=='lasecsimul_test_common'];bridge=[r for r in rows if r['group']=='lqemu_checked_host']
    assert all(r['normalizedEqual'] for r in common),[r['path'] for r in common if not r['normalizedEqual']]
    changed=[r['path'] for r in bridge if not r['normalizedEqual']];assert len(changed)==1 and changed[0].endswith('time.c.obj'),changed
    save(out/'report.json',dict(passed=True,before=str(a.before),after=str(a.after),rows=rows,commands=commands,tool=str(objcopy),toolSha256=sha(objcopy),
        commonRawEqual=sum(r['rawEqual'] for r in common),commonNormalizedEqual=80,bridgeRawEqual=sum(r['rawEqual'] for r in bridge),
        bridgeNormalizedChanged=changed,normalization='objcopy --strip-debug; remove .chks64 only with LNK_INFO|LNK_REMOVE and no runtime flags; zero COFF timestamp',
        originalsModified=False,normalizedObjectsLinked=False))
    print(json.dumps(dict(passed=True,commonRawEqual=sum(r['rawEqual'] for r in common),commonNormalizedEqual=80,bridgeNormalizedChanged=changed)))


if __name__=='__main__':main()
