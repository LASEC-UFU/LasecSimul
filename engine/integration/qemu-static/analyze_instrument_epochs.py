#!/usr/bin/env python3
"""Verify the analyzer rewind regression and its immutable native evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import hashlib
import json
from pathlib import Path
import re
import zipfile

RESULTS=Path(__file__).with_name('results')
PREFIX='2026-12-21-arm-core-instrument-epoch-'

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    path=RESULTS/(PREFIX+'campaign.json');report=json.loads(path.read_text())
    assert report['passed'] and report['sourceUnchanged']
    assert report['negativeBuildExit']==report['buildExit']==report['testExit']==0
    assert report['negativeTestExit']==8
    for name,digest in report['artifacts'].items():assert sha(RESULTS/(PREFIX+name))==digest
    manifest=json.loads((RESULTS/(PREFIX+'source-manifest.json')).read_text())
    assert len(manifest)==report['sourceCount']
    archive=Path(report['sourceArchive']);assert sha(archive)==report['sourceArchiveSha256']
    with zipfile.ZipFile(archive) as z:
        assert set(z.namelist())==set(manifest)
        for name,digest in manifest.items():assert hashlib.sha256(z.read(name)).hexdigest()==digest
    for name,digest in report['binaries'].items():assert sha(Path(name))==digest
    negative=(RESULTS/(PREFIX+'negative-test.log')).read_text(encoding='utf-8',errors='replace')
    positive=(RESULTS/(PREFIX+'test.log')).read_text(encoding='utf-8',errors='replace')
    assert 'FALHOU: LogicAnalyzer:' in negative and re.search(r'(?m)^0% tests passed',negative)
    assert re.search(r'100% tests passed(?:, 0 tests failed)? out of 2',positive)
    assert 'PULADO:' not in positive and 'FALHOU:' not in positive
    for marker in ('sobrescritas do buffer','lote de fio antigo','retorno real do Core',
                   'worker publica','snapshot assíncrono','Analyzer vector: OK'):
        assert marker in positive,marker
    print('PASS: reproduced rewind failure; reset/wrap/restore/wires and worker telemetry fixed')

if __name__=='__main__':
    main()
