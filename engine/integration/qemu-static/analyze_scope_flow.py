"""Verify Scope's processed acknowledgements, restart correction and mixed-engine regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import hashlib
import json
from pathlib import Path
import re
import zipfile

RESULTS=Path(__file__).with_name('results')
PREFIX='2026-12-21-arm-core-scope-flow-'


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def log(name):
    raw=(RESULTS/(PREFIX+name)).read_bytes()
    return raw.decode('utf-16' if raw.startswith((b'\xff\xfe',b'\xfe\xff')) else 'utf-8-sig')


def archive(path,digest,manifest):
    assert sha(path)==digest,path
    with zipfile.ZipFile(path) as z:
        assert set(z.namelist())==set(manifest)
        for name,expected in manifest.items():
            assert hashlib.sha256(z.read(name)).hexdigest()==expected,name


def main():
    report=json.loads((RESULTS/(PREFIX+'campaign.json')).read_text(encoding='utf-8'))
    assert report['passed'] and report['sourceUnchanged']
    assert report['nativeBuildExit']==report['extensionBuildExit']==report['nativeTestExit']==report['realCoreExit']==0
    assert report['negativeExit']==1
    for name,digest in report['artifacts'].items():
        assert sha(RESULTS/(PREFIX+name))==digest,name
    manifest=json.loads((RESULTS/(PREFIX+'source-manifest.json')).read_text(encoding='utf-8'))
    assert len(manifest)==report['sourceCount']
    archive(report['sourceArchive'],report['sourceArchiveSha256'],manifest)
    for name,digest in report['binaries'].items():assert sha(name)==digest,name
    for name,digest in report['preservedInputs'].items():assert sha(name)==digest,name
    negative=json.loads((RESULTS/(PREFIX+'negative-server.json')).read_text(encoding='utf-8'))
    assert sha(negative['binary'])==negative['sha256']
    before=json.loads((RESULTS/(PREFIX+'initial-source-manifest.json')).read_text(encoding='utf-8'))
    archive(negative['sourceArchive'],negative['sourceArchiveSha256'],before)
    assert 'time advanced past hold: 24000 > 4000' in log('negative-test.log')
    unit_index=json.loads((RESULTS/(PREFIX+'unit-index.json')).read_text(encoding='utf-8'))
    assert len(unit_index)==8 and all(run['exitCode']==0 for run in unit_index)
    units=log('unit.log')
    for marker in ('SeriesDrainRegistry: PASS','ScopeSeriesFlow: PASS','ScopeSeriesBuffer: PASS',
                   'Scope window: PASS','Scope panels: PASS','Resultado: 13 passaram, 0 falharam'):
        assert marker in units,marker
    native=log('native-test.log')
    assert re.search(r'100% tests passed(?:, 0 tests failed)? out of 5',native)
    assert 'SERIES_RESTART first=1000 priorGrid=2000000 retained=1' in native
    assert 'reinício grava t=0 sem herdar a grade' in native
    assert 'FALHOU:' not in native and 'PULADO:' not in native
    real=log('real-core.log')
    rows=re.findall(r'SCOPE_FLOW rate=([0-9.]+) samples=15 held=1 pause=1 retry=1 restart=1 events=1',real)
    assert len(rows)==6 and {float(rate) for rate in rows}=={0,1,1.5,2,2.5,3}
    assert 'Scope real Core: PASS' in real
    mixed=json.loads((RESULTS/(PREFIX+'mixed-regression.json')).read_text(encoding='utf-8'))
    assert mixed['passed'] and not mixed['onlyOne'] and mixed['failure'] is None and len(mixed['runs'])==14
    archive(mixed['sourceArchive'],mixed['sourceArchiveSha256'],mixed['sourceBindings'])
    for name,digest in mixed['binaries'].items():assert sha(name)==digest,name
    assert sha(mixed['firmware'])==mixed['firmwareSha256']
    for name,digest in mixed['sourceBindings'].items():
        if name in manifest:assert manifest[name]==digest,name
    expected=[dict(t=(i+1)*100_000_000+5_000_001,count=i+1,comb=1,scan=(i+1)*100_000_000,
                   plc=int(i>=5),ack=int(i>=5),mcu=int(i>=5)) for i in range(8)]
    for clock in ('legacy','rational'):
        runs=[run for run in mixed['runs'] if run['clock']==clock]
        assert [(run['factor'],run['dynamic']) for run in runs]==[(rate,False) for rate in (1,1.5,2,2.5,3,0)]+[(1,True)]
        for run in runs:
            assert run['passed'] and run['returncode']==0 and run['fiberLifecycleConfirmed'] and run['clockConfirmed']
            assert run['samples']==expected
            text=run['stdout']+run['stderr']
            assert text.count('fibra criada')==text.count('fibra finalizada')==text.count('main thread joined')==1
            assert 'MCU_MIXED_DONE' in text and 'PULADO:' not in text and 'FALHOU:' not in text
    producer=json.loads((RESULTS/'2026-12-21-arm-core-ptimer-producer-sixth.json').read_text(encoding='utf-8'))
    binaries={Path(name).name:digest for name,digest in mixed['binaries'].items()}
    assert binaries['qemu-system-arm.exe']==producer['exeSha256'] and binaries['lqemu-arm.dll']==producer['dllSha256']
    print('PASS: Scope processed-only delivery, six rates, reproduced/fixed restart and 14 mixed-engine regressions')


if __name__=='__main__':
    main()
