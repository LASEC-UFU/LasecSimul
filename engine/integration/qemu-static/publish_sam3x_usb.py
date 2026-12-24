"""Verify USB control/clock/mux evidence; publish no vendor bodies or binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED,ZipFile
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('report','smoke','previous','arduino','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    report,smoke,previous,arduino=[json.loads(getattr(args,n).read_text(encoding='utf-8')) for n in ('report','smoke','previous','arduino')]
    assert report['passed'] and not report['smoke'] and smoke['passed'] and smoke['smoke']
    assert report['build']==smoke['build'] and report['providerSha256']==previous['providerSha256']
    assert not report['runtimeArduinoAccepted'] and not report['usbHostEndpointAccepted'] and not report['fullAuditComplete']
    assert report['arduinoElfSha256']==sha(arduino['elf']) and arduino['usbEnabled']
    for record in (report,smoke):
        for group in ('inputs','protected','artifacts','tools','generated'):
            for name,digest in record[group].items():assert sha(name)==digest,name
    assert report['portable']['gcc']==report['portable']['msvc'] and len(report['portable']['gcc'])==4
    kinds={kind:[row for row in report['runs'] if row['kind']==kind] for kind in ('usb','arduino-expected-refusal','regression','factory')}
    assert {k:len(v) for k,v in kinds.items()}=={'usb':52,'arduino-expected-refusal':24,'regression':27,'factory':14}
    expected={(f,o,m,i,'normal') for f in ('1','1.5','2','2.5','3','0') for o in (0,123456789) for m in ('exclusive','service') for i in ('0','1')}
    expected|={('0',0,m,i,'skip-reset') for m in ('exclusive','service') for i in ('0','1')}
    assert {(r['factor'],r['origin'],r['mode'],r['idle'],r['control']) for r in kinds['usb']}==expected
    assert {(r['factor'],r['origin'],r['idle']) for r in kinds['arduino-expected-refusal']}=={(f,o,i) for f in ('1','1.5','2','2.5','3','0') for o in (0,123456789) for i in ('0','1')}
    assert {r['name'] for r in kinds['factory']}=={'new-profile-ipc-'+f+'-idle'+i for f in ('1','1.5','2','2.5','3','0','switch') for i in ('0','1')}
    commands={row['name']:row for row in report['commands']};traces={}
    required={(0x400e0700,0x100),(0x400e061c,0x310000),(0x400e0638,0x901),(0x400ac800,0x02009000),
        (0x400ac018,8),(0x400ac00c,8),(0x400ac008,8),(0x400e0664,0x40)}
    for row in report['runs']:
        assert row['passed'];text=(args.report.resolve().parent/commands[row['name']]['log']).read_text(encoding='utf-8')
        assert 'shutdown failed' not in text and 'quarantined' not in text
        if row['kind']=='usb':
            trace='\n'.join(line for line in text.splitlines() if line.startswith(('SDK TRACE ','SDK STATE ')))
            key=(row['mode'],row['control'])
            if key in traces:assert traces[key]==trace
            traces[key]=trace
            if row['control']=='normal':
                for epoch in range(row['epochs']):
                    writes=set()
                    for line in text.splitlines():
                        if not line.startswith('SDK TRACE '):continue
                        fields=list(map(int,line.split()[2:]))
                        if fields[0]==epoch and fields[-1]:writes.add((fields[3],fields[4]))
                    assert required<=writes,(row['name'],epoch,required-writes)
        elif row['kind']=='arduino-expected-refusal':
            assert text.count('state=constructor setup=not-reached')==3 and 'first=PMC-PCER1-ID37' in text
        elif row['kind']=='factory':assert text.count('SAM IPC EPOCH ')==3 and 'feedback=electrical' in text
        else:assert row['traceEqual']
    assert 'profile-contract' in commands
    payload={}

    def add(name,source):
        data=Path(source).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload,name;payload[name]=data

    for name in ('report','smoke','previous','arduino'):add('reports/'+name+'.json',getattr(args,name))
    for record,path,prefix in ((report,args.report,'full'),(smoke,args.smoke,'build-smoke')):
        for row in record['commands']:
            file=path.resolve().parent/row['log'];assert not row['returncode'] and sha(file)==row['logSha256']
            add('logs/'+prefix+'/'+row['log'],file)
    for name in report['inputs']:
        p=Path(name)
        if p.is_relative_to(ROOT):add('source/'+p.relative_to(ROOT).as_posix(),p)
    add('source/'+Path(__file__).resolve().relative_to(ROOT).as_posix(),__file__)
    for name in smoke['generated']:
        p=Path(name)
        if p.name=='sam3x_test_handlers.h':add('generated/'+p.name,p)
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as z:
        for name,data in sorted(payload.items()):z.writestr(name,data)
    save(out/'manifesto.json',dict(passed=True,scope='Timed UPLL/USB clock, disconnected UOTGHS device control/IRQs and inactive mux ownership; original Arduino advances to ADC refusal',
        report=dict(path=str(args.report.resolve()),sha256=sha(args.report)),archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        portableToolchains=['gcc','msvc'],portableTests=8,usbProcesses=52,usbEpochs=104,arduinoExpectedRefusalProcesses=24,arduinoExpectedRefusalEpochs=72,
        regressionProcesses=27,regressionEpochs=57,factoryProcesses=14,factoryEpochs=42,profileContractProcesses=1,
        nativeProviderSha256=report['providerSha256'],nativeProviderReused=True,arduinoElfReused=True,usbEnabled=True,
        commonObjects=report['commonObjects'],unchangedCommonObjects=report['unchangedCommonObjects'],
        sdkSourcesBundled=False,binaryPayloads=False,runtimeArduinoAccepted=False,usbHostEndpointAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),output=str(out))))


if __name__=='__main__':main()
