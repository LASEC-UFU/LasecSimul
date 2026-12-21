#!/usr/bin/env python3
"""Bind real MCU/FPGA/PLC pacing runs to immutable source and binary evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import hashlib
import json
from pathlib import Path
import re
import zipfile

RESULTS=Path(__file__).with_name('results')
PREFIX='2026-12-21-arm-core-three-engine-'

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    report=RESULTS/(PREFIX+'final.json');data=json.loads(report.read_text())
    assert data['passed'] and not data['onlyOne'] and data['failure'] is None
    assert len(data['runs'])==14
    archive=Path(data['sourceArchive']);assert sha(archive)==data['sourceArchiveSha256']
    with zipfile.ZipFile(archive) as z:
        assert set(z.namelist())==set(data['sourceBindings'])
        for name,digest in data['sourceBindings'].items():
            assert hashlib.sha256(z.read(name)).hexdigest()==digest,name
    for path,digest in data['binaries'].items():assert sha(Path(path))==digest
    assert sha(Path(data['firmware']))==data['firmwareSha256']
    producer_path=RESULTS/'2026-12-21-arm-core-ptimer-producer-sixth.json'
    producer=json.loads(producer_path.read_text());assert producer['passed']
    binary_by_name={Path(p).name:h for p,h in data['binaries'].items()}
    assert binary_by_name['qemu-system-arm.exe']==producer['exeSha256']
    assert binary_by_name['lqemu-arm.dll']==producer['dllSha256']
    expected=[(f,False) for f in (1,1.5,2,2.5,3,0)]+[(1,True)]
    reference=data['runs'][0]['samples']
    for clock in ('legacy','rational'):
        rows=[r for r in data['runs'] if r['clock']==clock]
        assert [(r['factor'],r['dynamic']) for r in rows]==expected
        for run in rows:
            assert run['passed'] and run['returncode']==0
            assert run['fiberLifecycleConfirmed'] and run['clockConfirmed']
            assert run['samples']==reference and len(reference)==8
            text=run['stdout']+run['stderr']
            assert 'MCU_MIXED_DONE' in text and 'PULADO:' not in text and 'FALHOU:' not in text
            assert text.count('fibra criada')==text.count('fibra finalizada')==text.count('main thread joined')==1
            assert f'MCU_MIXED_CLOCK requested={clock} rational={int(clock=="rational")}' in text
            raw=re.findall(r'MCU_MIXED_SAMPLE rate=([0-9.]+) dynamic=(\d) mixed=1 t=(\d+) count=(\d+) comb=(\d) scan=(\d+) plc=(\d) ack=(\d) mcu=(\d)',text)
            assert len(raw)==8
            for i,(rate,dynamic,t,count,comb,scan,plc,ack,mcu) in enumerate(raw):
                assert float(rate)==run['factor'] and bool(int(dynamic))==run['dynamic']
                parsed=dict(t=int(t),count=int(count),comb=int(comb),scan=int(scan),plc=int(plc),ack=int(ack),mcu=int(mcu))
                assert parsed==run['samples'][i]
                assert parsed==dict(t=(i+1)*100_000_000+5_000_001,count=i+1,comb=1,
                    scan=(i+1)*100_000_000,plc=int(i>=5),ack=int(i>=5),mcu=int(i>=5))
    regression_path=RESULTS/(PREFIX+'regression.json')
    regression=json.loads(regression_path.read_text())
    assert regression['passed'] and regression['returncode']==0 and regression['sourceUnchanged']
    assert regression['sourceBindingReportSha256']==sha(report)
    regression_log=RESULTS/(PREFIX+'regression.log')
    assert sha(regression_log)==regression['logSha256']
    text=regression_log.read_text(errors='replace')
    assert re.search(r'100% tests passed(?:, 0 tests failed)? out of 2',text)
    assert 'PULADO:' not in text and 'FALHOU:' not in text
    result=dict(passed=True,engines=['MCU real DLL fiber','GHDL FPGA','native PLC worker'],
        clockModes=2,runs=14,identicalSamples=112,pauseResume=True,
        factors=[1,1.5,2,2.5,3,0],dynamicFactors=[1,1.5,2,2.5,3,0,1.5,1],
        rawReportSha256=sha(report),regressionSha256=sha(regression_path),
        producerBuildSha256=sha(producer_path),analyzerSha256=sha(Path(__file__)),
        scope='One coupled FPGA -> PLC -> STM32 firmware -> FPGA circuit: exact sampled values/timestamps, fixed/Livre/dynamic host pacing, pause and actual fiber lifecycle in two MCU clock modes. No achieved-rate benchmark, exact propagation-edge timing, UI/graph transport, audio/DMA, public TCG engine or global product acceptance.')
    (RESULTS/(PREFIX+'campaign.json')).write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: 14 real three-engine runs, 112 exact samples, two clocks and regressions')

if __name__=='__main__':
    main()
