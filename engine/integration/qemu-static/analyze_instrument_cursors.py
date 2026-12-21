"""Bind native instrument cursors and accepted-step acquisition to frozen evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
from analyze_scope_flow import archive, sha

RESULTS=Path(__file__).with_name('results')
PREFIX='2026-12-21-arm-core-instrument-cursor-final-'


def log(name):
    raw=(RESULTS/(PREFIX+name)).read_bytes()
    return raw.decode('utf-16' if raw.startswith((b'\xff\xfe',b'\xfe\xff')) else 'utf-8-sig')


def main():
    global PREFIX
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prefix',default=PREFIX)
    PREFIX=parser.parse_args().prefix
    report=json.loads((RESULTS/(PREFIX+'campaign.json')).read_text(encoding='utf-8'))
    assert report['passed'] and report['sourceUnchanged']
    assert report['nativeBuildExit']==report['extensionBuildExit']==report['nativeTestExit']==0
    for name,digest in report['artifacts'].items():assert sha(RESULTS/(PREFIX+name))==digest,name
    manifest=json.loads((RESULTS/(PREFIX+'source-manifest.json')).read_text(encoding='utf-8'))
    assert len(manifest)==report['sourceCount']
    archive(report['sourceArchive'],report['sourceArchiveSha256'],manifest)
    for name,digest in report['binaries'].items():assert sha(name)==digest,name
    for name,digest in report['preservedInputs'].items():assert sha(name)==digest,name
    for case in report['negativeCases']:
        assert case['exitCode']==1 and sha(case['binary'])==case['binarySha256']
        before=json.loads((RESULTS/(PREFIX+case['manifest'])).read_text(encoding='utf-8'))
        archive(case['sourceArchive'],case['sourceArchiveSha256'],before)
        assert case['expectedMarker'] in log(case['log'])
    native=log('native-test.log')
    assert re.search(r'100% tests passed(?:, 0 tests failed)? out of 10',native)
    for marker in ('INSTRUMENT_SLICE analog=1 zero=1 packed64=1 rejected=4',
                   'INSTRUMENT_SEALED mutableTail=1 sealedStable=1 packed64=1 emptyReset=1',
                   'INSTRUMENT_OSCOPE initial=0 interval=50000 visualTickBypassed=1 wireLead=1 rewind=1'):
        assert marker in native,marker
    assert 'FALHOU:' not in native and 'PULADO:' not in native
    if report.get('descriptorEpochGuard'):
        assert 'schemaReset=1' in native
    units=json.loads((RESULTS/(PREFIX+'unit-index.json')).read_text(encoding='utf-8'))
    assert len(units)==8 and all(run['exitCode']==0 for run in units)
    assert 'Resultado: 14 passaram, 0 falharam' in log('unit.log')
    profiles=json.loads((RESULTS/(PREFIX+'profile-index.json')).read_text(encoding='utf-8'))
    assert [run['profile'] for run in profiles]==['desktop','shared-host'] and all(run['exitCode']==0 for run in profiles)
    for profile in ('desktop','shared-host'):
        text=log(profile+'.log')
        assert 'INSTRUMENT_INITIAL analogRows=6 digitalSealedRows=5 liveTail=1 values=1' in text
        gaps=re.findall(r'INSTRUMENT_CURSOR kind=(\w+) zero=1 sealed=1 caughtUpReset=1 lost=(\d+) accounted=1',text)
        assert {kind for kind,_ in gaps}=={'channelHistory','vectorHistory'} and all(int(lost)>0 for _,lost in gaps)
        budget=re.search(r'INSTRUMENT_BUDGET profile=([a-z-]+) bytes=(\d+) paged=(\d) ownerSnapshot=1',text)
        assert budget and budget[1]==profile and int(budget[2])<=(1 if profile=='shared-host' else 8)*1024*1024
        assert int(budget[3])==int(profile=='shared-host')
        assert 'INSTRUMENT_ASYNC frames=40 coherent=1 paused=1' in text
        rates=re.findall(r'INSTRUMENT_LIVE profile='+profile+r' rate=([0-9.]+) coherent=1 grid=1000 pause=1',text)
        assert len(rates)==6 and {float(rate) for rate in rates}=={0,1,1.5,2,2.5,3}
        assert 'Instrument history real Core: PASS profile='+profile in text
    scope=log('scope-regression.log')
    assert scope.count('SCOPE_FLOW rate=')==6 and 'Scope real Core: PASS' in scope
    mixed=json.loads((RESULTS/(PREFIX+'mixed-regression.json')).read_text(encoding='utf-8'))
    assert mixed['passed'] and not mixed['onlyOne'] and mixed['failure'] is None and len(mixed['runs'])==14
    archive(mixed['sourceArchive'],mixed['sourceArchiveSha256'],mixed['sourceBindings'])
    for name,digest in mixed['binaries'].items():assert sha(name)==digest,name
    for name,digest in mixed['sourceBindings'].items():
        if name in manifest:assert manifest[name]==digest,name
    expected=[dict(t=(i+1)*100_000_000+5_000_001,count=i+1,comb=1,scan=(i+1)*100_000_000,
                   plc=int(i>=5),ack=int(i>=5),mcu=int(i>=5)) for i in range(8)]
    for run in mixed['runs']:
        assert run['passed'] and run['returncode']==0 and run['fiberLifecycleConfirmed'] and run['clockConfirmed']
        assert run['samples']==expected
    print('PASS: native sealed cursors, Oscope accepted-step sampling, budgets, twelve live modes and regressions')


if __name__=='__main__':
    main()
