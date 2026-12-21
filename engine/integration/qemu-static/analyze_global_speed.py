#!/usr/bin/env python3
"""Verify real PLC/FPGA sample traces under global host pacing.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import hashlib
import json
from pathlib import Path
import re
import zipfile

RESULTS=Path(__file__).with_name('results')
PREFIX='2026-12-21-arm-core-global-speed-mixed-'

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def groups(text,pattern,fields):
    result={}
    for values in re.findall(pattern,text):
        rate,dynamic,*rest=values
        result.setdefault((float(rate),int(dynamic)),[]).append(dict(zip(fields,map(int,rest))))
    return result

def main():
    raw=RESULTS/(PREFIX+'run.json');run=json.loads(raw.read_text())
    assert run['buildReturncode']==run['testReturncode']==0
    manifest=RESULTS/(PREFIX+'source-manifest.json')
    assert sha(manifest)==run['sourceManifestSha256'] and run['sourceUnchanged']
    sources=json.loads(manifest.read_text())
    archive=Path(run['sourceArchive']);assert sha(archive)==run['sourceArchiveSha256']
    with zipfile.ZipFile(archive) as z:
        assert set(z.namelist())==set(sources)
        for name,digest in sources.items():assert hashlib.sha256(z.read(name)).hexdigest()==digest
    for filename,digest in run['binaries'].items():assert sha(Path(filename))==digest
    for name,key in (('test.log','testLogSha256'),('build.log','buildLogSha256')):
        assert sha(RESULTS/(PREFIX+name))==run[key]
    text=(RESULTS/(PREFIX+'test.log')).read_text(errors='replace')
    assert re.search(r'100% tests passed(?:, 0 tests failed)? out of 2',text)
    assert 'PULADO:' not in text and 'FALHOU:' not in text
    expected=[(1,0),(1.5,0),(2,0),(2.5,0),(3,0),(0,0),(1,1)]
    plc=groups(text,r'PLC_SAMPLE rate=([0-9.]+) dynamic=(\d) t=(\d+) scan=(\d+) value=(\d)',
               ('t','scan','value'))
    assert list(plc)==expected
    for samples in plc.values():
        assert len(samples)==8 and samples==plc[(1,0)]
        for i,row in enumerate(samples):
            assert row==dict(t=(i+1)*100_000_000+1,scan=(i+1)*100_000_000,value=int(i>=5))
    domains={'plc':plc}
    for mixed in (0,1):
        pattern=(r'FPGA_SAMPLE rate=([0-9.]+) dynamic=(\d) mixed='+str(mixed)+
                 r' t=(\d+) count=(\d+) comb=(\d) scan=(-?\d+) plc=(\d) ack=(\d)')
        fpga=groups(text,pattern,('t','count','comb','scan','plc','ack'))
        assert list(fpga)==expected
        for samples in fpga.values():
            assert len(samples)==8 and samples==fpga[(1,0)]
            for i,row in enumerate(samples):
                assert row['t']==((i+1)*100_000_000 if mixed else i*10_000_000)+1_000_001
                assert row['comb']==1
                if i:assert row['count']==(samples[i-1]['count']+1)%16
                if mixed:
                    assert row['scan']==(i+1)*100_000_000
                    assert row['plc']==row['ack']==int(i>=5)
                else:assert row['scan']==-1 and row['plc']==row['ack']==0
        domains['fpga-plc' if mixed else 'fpga']=fpga
    for label in ('PLC_PACING','FPGA_PACING','FPGA_PLC_PACING'):
        rows=re.findall(r'(?<![A-Z_])'+label+r' rate=([0-9.]+) dynamic=(\d) samples=(\d+) pause=(\d)',text)
        assert [(float(a),int(b)) for a,b,_,_ in rows]==expected
        assert all(c=='8' and d=='1' for _,_,c,d in rows)
    result=dict(passed=True,domains=list(domains),runsPerDomain=7,samplesPerRun=8,
        equalSamples=168,fixedRates=[1,1.5,2,2.5,3],unlimitedRate=0,
        dynamicRates=[1,1.5,2,2.5,3,0,1.5,1],pauseResumeEachRun=True,
        runSha256=sha(raw),sourceManifestSha256=sha(manifest),analyzerSha256=sha(Path(__file__)),
        scope='Real PLC worker and real GHDL, separately and in a bidirectional FPGA/PLC circuit under one Scheduler. Exact recorded virtual timestamps, values, TON, counter, dynamic speed and pause/resume. No MCU in mixed session, achieved-rate benchmark, full graphical transport, audio/DMA or global product acceptance.')
    (RESULTS/(PREFIX+'campaign.json')).write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: PLC, FPGA and mixed FPGA/PLC; seven runs/domain, 168 exact samples')

if __name__=='__main__':
    main()
