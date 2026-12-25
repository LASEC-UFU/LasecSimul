# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish verified text evidence for HAL/GPIO editor restarts and instrument timing."""
import argparse
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:
        raise SystemExit('Run without Python -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('report', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args(); report_path = args.report.resolve()
    report = json.loads(report_path.read_text()); directory = report_path.parent
    assert report['passed'] and report['editorEpochs']==28 and report['halEpochs']==report['gpioEpochs']==14
    assert report['digitalRows']==report['analogRowsPerChannel']==8414
    assert report['realApplicationEntrypoint'] and report['vscodeSurfaceMocked']
    assert not report['throughputMeasured'] and not report['clockRegisterReadByIpc'] and not report['fullAuditComplete']
    for group in ('inputs', 'artifacts'):
        for file, digest in report[group].items():
            assert sha(file)==digest, file
    compilation = Path(report['typescriptCompilationReport']); build = json.loads(compilation.read_text())
    assert build['passed'] and not build['returncode'] and sha(build['log'])==build['logSha256']
    for group in ('inputs', 'outputs'):
        for file, digest in build[group].items():
            assert sha(file)==digest, file
    assert len(report['commands'])==8 and report['negativeControls']==1
    assert [row['returncode']==0 for row in report['commands']]==[True]*7+[False]
    digital=set(); analog=set()
    for run in report['histories']:
        assert run['epochs']==4 and len(run['histories'])==2
        assert run['histories'][1]['generation']>run['histories'][0]['generation']
        for row in run['histories']:
            assert row['rows']==row['analogRows']==601
            assert row['transitions']==[dict(ns=ns,value=value) for ns,value in zip((40000,3040000,6040000,8040000),('1','0','1','0'))]
            digital.add(row['sha256']); analog.add(row['analogSha256'])
    assert digital=={report['digitalHistorySha256']} and analog=={report['analogHistorySha256']}
    payload={}

    def add(name, file):
        data=Path(file).read_bytes(); data.decode('utf-8')
        assert b'\0' not in data and name not in payload, name
        payload[name]=data

    add('reports/final.json',report_path); add('reports/typescript.json',compilation)
    add('reports/typescript-config.json',build['command'][-1])
    for row in report['commands']:
        file=directory/row['log']; assert sha(file)==row['logSha256']
        body=file.read_text(encoding='utf-8')
        if row['expectedFailure']:
            assert 'AssertionError' in body and '+ []' in body and 'F411 EDITOR passed=1' not in body
        else:
            assert 'F411 EDITOR passed=1 epochs=4 HAL=2' in body and 'GPIO=8 shutdown=clean' in body
            assert 'shutdown failed' not in body and 'quarantined' not in body
        add('logs/'+file.name,file)
    for file in directory.glob('history-*.json'):
        add('histories/'+file.name,file)
    for file in ('smoke-command.json','smoke.log','smoke-v2-command.json','smoke-v2.log','smoke-v2-history.json',
                 'step-attempt-editor.ts','logic-only-editor.ts','matrix-executed-runner.py','preflight-final-runner.py'):
        add('diagnostics/'+file,directory.parent/file)
    add('diagnostics/matrix-commands.json',directory.parent/'matrix/commands.json')
    for file in ('extension/src/mcu/checkedF411Editor.realCore.test.ts',
                 'engine/integration/qemu-static/test_f411_editor_hal.py',
                 'engine/integration/qemu-static/publish_f411_editor_hal.py',
                 'engine/tests/fixtures/f411_hal/main.c','engine/tests/fixtures/st_f411_editor.S'):
        add('source/'+file,ROOT/file)
    output=args.output.resolve();output.mkdir(parents=True,exist_ok=False);archive=output/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as stream:
        for name,data in sorted(payload.items()):
            stream.writestr(name,data)
    save(output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        scope='Real main/editor HAL-GPIO-HAL-GPIO lifecycle and exact 12 ms instrument prefixes',
        editorEpochs=28,halEpochs=14,gpioEpochs=14,digitalRows=8414,analogRowsPerChannel=8414,
        requestedRates=report['requestedRates'],negativeControls=1,digitalHistorySha256=report['digitalHistorySha256'],
        analogHistorySha256=report['analogHistorySha256'],vscodeSurfaceMocked=True,clockRegisterReadByIpc=False,
        nativeProviderReused=True,cppCompilation=False,binaryPayloads=False,pcLogsPublished=False,
        throughputMeasured=False,hardwareFidelityAccepted=False,fullNativeRestartUnloadAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':
    main()
