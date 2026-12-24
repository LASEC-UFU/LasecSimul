"""Publish original Arduino compilation and verified expected refusal, not boot acceptance.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile
from test_service_api import ROOT, sha, save
from test_sam3x_sdk_startup import SDK_COMMIT


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('report','arduino','core','pio','sdk','smoke','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    report=json.loads(args.report.read_text(encoding='utf-8'));build=json.loads(args.arduino.read_text(encoding='utf-8'))
    smoke=json.loads(args.smoke.read_text(encoding='utf-8'))
    assert smoke['passed'] and smoke['smoke'] and smoke['build']==report['build']
    assert sha(args.smoke)==report['protected'][str(args.smoke.resolve())]
    assert report['passed'] and not report['smoke'] and not report['runtimeAccepted'] and not report['fullAuditComplete']
    assert build['compiled'] and build['usbEnabled'] and build['sdkSourcesUnmodified'] and build['sdkCommit']==SDK_COMMIT
    assert len(build['sources'])==57 and report['arduinoElfSha256']==sha(build['elf'])
    for record,groups in ((report,('inputs','protected','artifacts','tools')),(smoke,('inputs','protected','artifacts','tools')),(build,('inputs','artifacts','generated','upstream','linkedInputs'))):
        for group in groups:
            for name,digest in record[group].items():
                assert sha(name)==digest,name
    assert report['expectedRefusalProcesses']==24 and report['expectedRefusalEpochs']==72
    assert len(report['runs'])==50
    grid={(f,o,i) for f in ('1','1.5','2','2.5','3','0') for o in (0,123456789) for i in ('0','1')}
    assert {(r['factor'],r['origin'],r['idle']) for r in report['runs'] if r['kind']=='expected-refusal'}==grid
    assert {kind:sum(row['kind']==kind for row in report['runs']) for kind in ('pio','sdk','ipc','avr')}==dict(pio=12,sdk=8,ipc=2,avr=4)
    commands={row['name']:row for row in report['commands']}
    for row in report['runs']:
        assert row['passed'];command=commands[row['name']]
        text=(args.report.resolve().parent/command['log']).read_text(encoding='utf-8')
        assert 'shutdown failed' not in text and 'quarantined' not in text
        if row['kind']=='expected-refusal':
            assert text.count('ARDUINO BOUNDARY ')==3 and text.count('state=zero setup=not-reached')==3
            assert 'ARDUINO EXPECTED REFUSAL epochs=3 USB=enabled first=PMC-PCER1-ID40 maps=retired boot=not-accepted' in text
        elif row['kind'] in ('pio','sdk'):
            assert row['traceEqual']
    # Bind regression arguments/data back to their original accepted identities.
    references=[json.loads(path.read_text(encoding='utf-8')) for path in (args.core,args.pio,args.sdk)]
    for row in report['commands']:
        if row['name'].startswith('boundary-') or row['name'] in ('configure','build'):
            continue
        reference=next(old for ref in references for old in ref['commands'] if old['command'][1:]==row['command'][1:])
        assert reference['returncode']==0
        for name in row['command'][1:4]:
            expected={ref[group][name] for ref in references for group in ('inputs','protected','artifacts','generated') if name in ref.get(group,{})}
            assert sha(name) in expected,name
    payload={}

    def add(name,source):
        data=Path(source).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload,name
        payload[name]=data

    add('reports/boundary.json',args.report);add('reports/arduino-build.json',args.arduino)
    add('reports/core-build-smoke.json',args.smoke)
    for name in ('core','pio','sdk'):
        add('reports/'+name+'-reference.json',getattr(args,name))
    for record,folder,prefix in ((report,args.report.resolve().parent,'core'),(build,args.arduino.resolve().parent,'firmware')):
        for row in record['commands']:
            assert row['returncode']==0 and sha(folder/row['log'])==row['logSha256']
            # Disassembly remains external: source/header/library identities and
            # link trace suffice here, without republishing vendor machine code.
            if row['name']!='disassembly':
                add('logs/'+prefix+'/'+row['log'],folder/row['log'])
    for row in smoke['commands']:
        assert row['returncode']==0 and sha(args.smoke.resolve().parent/row['log'])==row['logSha256']
        add('logs/core-build/'+row['log'],args.smoke.resolve().parent/row['log'])
    for name in report['inputs']:
        path=Path(name)
        if path.is_relative_to(ROOT):
            add('source/'+path.relative_to(ROOT).as_posix(),path)
    add('source/'+Path(__file__).resolve().relative_to(ROOT).as_posix(),__file__)
    upstream={}
    for name,digest in build['upstream'].items():
        relative=Path(name).as_posix().split('/sdk/',1)[1]
        upstream[relative]=dict(sha256=digest,url='https://github.com/arduino/ArduinoCore-sam/blob/'+SDK_COMMIT+'/'+relative)
    payload['reports/upstream.json']=(json.dumps(dict(commit=SDK_COMMIT,files=upstream,sourcesBundled=False),indent=2)+'\n').encode()
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as z:
        for name,data in sorted(payload.items()):
            z.writestr(name,data)
    save(out/'manifesto.json',dict(passed=True,scope='Pinned USB-enabled Arduino SAM compilation and expected PMC/ID40 refusal; richer error diagnostics and failure-epoch cleanup, not Arduino boot',
        report=dict(path=str(args.report.resolve()),sha256=sha(args.report)),archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        sdkCommit=SDK_COMMIT,compiledSources=57,usbEnabled=True,expectedRefusalProcesses=24,expectedRefusalEpochs=72,
        regressionProcesses=26,regressionEpochs=54,regressionCounts=dict(pio=12,sdk=8,ipc=2,avr=4),
        nativeProviderSha256=report['providerSha256'],nativeProviderReused=True,commonObjects=report['commonObjects'],unchangedCommonObjects=report['unchangedCommonObjects'],
        sdkSourcesBundled=False,binaryPayloads=False,vendorDisassemblyBundled=False,runtimeAccepted=False,fullArduinoAcceptance=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,output=str(out),entries=len(payload),runtimeAccepted=False)))


if __name__=='__main__':
    main()
