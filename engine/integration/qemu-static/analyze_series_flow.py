"""Verify optional lossless series flow control and its frozen native/IPC evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import hashlib
import json
from pathlib import Path
import re
import zipfile

RESULTS=Path(__file__).with_name('results')
PREFIX='2026-12-21-arm-core-series-flow-'


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def read_log(name):
    raw=(RESULTS/(PREFIX+name)).read_bytes()
    # Windows PowerShell redirection preserves its UTF-16 BOM; keep raw bytes hashed.
    return raw.decode('utf-16' if raw.startswith((b'\xff\xfe',b'\xfe\xff')) else 'utf-8-sig')


def main():
    report=json.loads((RESULTS/(PREFIX+'campaign.json')).read_text(encoding='utf-8'))
    assert report['passed'] and report['sourceUnchanged']
    assert report['buildExit']==report['testExit']==report['extensionExit']==0
    for name,digest in report['artifacts'].items():
        assert sha(RESULTS/(PREFIX+name))==digest,name
    manifest=json.loads((RESULTS/(PREFIX+'source-manifest.json')).read_text(encoding='utf-8'))
    assert len(manifest)==report['sourceCount']
    archive=Path(report['sourceArchive'])
    assert sha(archive)==report['sourceArchiveSha256']
    with zipfile.ZipFile(archive) as z:
        assert set(z.namelist())==set(manifest)
        for name,digest in manifest.items():
            assert hashlib.sha256(z.read(name)).hexdigest()==digest,name
    for name,digest in report['binaries'].items():
        assert sha(Path(name))==digest,name
    for name,digest in report['preservedInputs'].items():
        assert sha(Path(name))==digest,name
    log=read_log('test.log')
    assert re.search(r'100% tests passed(?:, 0 tests failed)? out of 4',log)
    assert 'FALHOU:' not in log and 'PULADO:' not in log
    runs=re.findall(r'LOSSLESS_SERIES rate=([0-9.]+) samples=(\d+) pause=1 multi=1 restart=1',log)
    assert len(runs)==6 and {float(rate) for rate,_ in runs}=={0,1,1.5,2,2.5,3}
    assert all(int(count)==13 for _,count in runs)
    for marker in ('FLOW_SYNCHRONOUS current=30 future=40 target=100 held=1 resumed=1',
                   'trocar fator durante retenção preserva o tempo',
                   'journal cheio rejeita propriedade pelo IPC antes de aplicá-la',
                   'valor permanece intacto após rejeição',
                   'IPC entrega todos os eventos retidos sem sobrescrita',
                   'confirmação via IPC preserva pausa e tempo',
                   'Core encerra limpo após série sem perda'):
        assert marker in log,marker
    extension=read_log('extension.log')
    assert 'Resultado: 13 passaram, 0 falharam' in extension
    assert 'série sem perda exige confirmação explícita por sequência e geração' in extension
    print('PASS: optional lossless rows/events, six rates, synchronous hold, pause/restart and real IPC')


if __name__=='__main__':
    main()
