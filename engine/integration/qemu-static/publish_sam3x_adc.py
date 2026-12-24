"""Verify and publish SAM ADC / original Arduino evidence, text payloads only.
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
    for key in ('report','smoke','usb','arduino','output'):parser.add_argument('--'+key,type=Path,required=True)
    parser.add_argument('--diagnostic',type=Path)
    args=parser.parse_args()
    report,smoke,usb,arduino=[json.loads(getattr(args,k).read_text(encoding='utf-8')) for k in ('report','smoke','usb','arduino')]
    assert report['passed'] and not report['smoke'] and smoke['passed'] and smoke['smoke'] and usb['passed']
    assert report['build']==smoke['build'] and report['providerSha256']==usb['providerSha256']
    assert report['runtimeArduinoSketchAccepted'] and not report['fullArduinoCorpusAccepted'] and not report['fullAdcAccepted'] and not report['fullAuditComplete']
    assert arduino['usbEnabled'] and report['arduinoElfSha256']==sha(arduino['elf'])
    old_boundary=next(c for c in usb['commands'] if Path(c['command'][0]).name=='checked_sam3x_arduino_boundary_test.exe')
    old_arduino=json.loads((Path(old_boundary['command'][3]).parent/'report.json').read_text(encoding='utf-8'))
    assert sha(old_arduino['elf'])==usb['arduinoElfSha256']
    def sdk_files(record):
        folder=Path(str(record['sources'][0]).split('\\sdk\\',1)[0])/'sdk'
        return {Path(p).relative_to(folder).as_posix():digest for p,digest in record['upstream'].items()}
    assert sdk_files(arduino)==sdk_files(old_arduino)
    assert len(arduino['sources'])==57 and len(old_arduino['sources'])==57
    for record in (report,smoke):
        for group in ('inputs','protected','artifacts','tools'):
            for name,digest in record[group].items():
                if sha(name)!=digest:
                    assert record is smoke and group=='inputs' and Path(name)==ROOT/'engine/integration/qemu-static/test_sam3x_adc.py',name
                    assert report['resume'] and sha(report['resume']['runnerSource'])==digest
                    assert report['sourceDelta'][name]['previous']==digest and report['sourceDelta'][name]['current']==sha(name)
                else:assert sha(name)==digest,name
    assert report['portable']['gcc']==report['portable']['msvc'] and len(report['portable']['gcc'])==5
    arduino_runs=[r for r in report['runs'] if r['kind']=='arduino'];regressions=[r for r in report['runs'] if r['kind']=='regression']
    assert len(arduino_runs)==48 and sum(r['epochs'] for r in arduino_runs)==96
    assert {(r['factor'],r['origin'],r['mode'],r['idle']) for r in arduino_runs}=={
        (f,o,m,i) for f in ('1','1.5','2','2.5','3','0') for o in (0,123456789) for m in ('exclusive','service') for i in ('0','1')}
    assert {r['name'] for r in regressions}=={'previous-'+c['name'] for c in usb['commands']
        if Path(c['command'][0]).name.startswith('checked_') and Path(c['command'][0]).suffix.lower()=='.exe'}
    commands={c['name']:c for c in report['commands']};traces={}
    for row in arduino_runs:
        assert row['passed'];log=args.report.parent/commands[row['name']]['log'];text=log.read_text(encoding='utf-8')
        assert sha(log)==commands[row['name']]['logSha256'] and 'quarantined' not in text and 'shutdown failed' not in text
        for epoch in range(row['epochs']):
            rows=[line.split()[3:] for line in text.splitlines() if line.startswith(f'ARDUINO TRACE {epoch} ')]
            states=[line.split()[3:19] for line in text.splitlines() if line.startswith(f'ARDUINO STATE {epoch} ')]
            assert len(states)==1;state=list(map(int,states[0]));assert len(state)==16
            assert state[0]==0x43544f52 and state[1]==0x41524455 and state[5:10]==[2,1,28,1,512] and not state[15]
            values=[list(map(int,r)) for r in rows];writes={(r[2],r[3]) for r in values if r[4]}
            assert (0x400e0700,0x20) in writes and (0x400c0000,2) in writes
            assert any(r[2]==0x400c0020 and r[3]==2048 and r[4]==0 for r in values)
            start=next(r for r in values if r[2]==0x400c0000 and r[3]==2 and r[4])
            mr=[r[3] for r in values if r[2]==0x400c0004 and r[4] and r[0]<start[0]][-1]
            startup=(0,8,16,24,64,80,96,112,512,576,640,704,768,832,896,960)[(mr>>16)&15]
            periods=max(startup,((mr>>24)&15)+1)+2*((mr>>28)&3)+3+20
            numerator=periods*2*(((mr>>8)&255)+1)*1000000000
            deadline=start[0]+(numerator+start[1]-1)//start[1]
            ready=next(r for r in values if r[2]==0x400c0030 and r[3]&(1<<24) and not r[4])
            assert deadline<=ready[0]<deadline+1000
            assert any(r[2]==0x400c0030 and not r[3] and not r[4] and start[0]<r[0]<deadline for r in values)
            key=(row['origin'],row['mode'],epoch);payload=(rows,states)
            if key in traces:assert traces[key]==payload
            else:traces[key]=payload
    payload={}

    def add(name,path):
        data=Path(path).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload,name;payload[name]=data

    for key in ('report','smoke','usb','arduino'):add('reports/'+key+'.json',getattr(args,key))
    for record,path,label in ((report,args.report,'full'),(smoke,args.smoke,'build-smoke')):
        for c in record['commands']:
            source=path.parent/c['log'];assert c['returncode']==0 and sha(source)==c['logSha256'];add('logs/'+label+'/'+c['log'],source)
    for name in report['inputs']:
        path=Path(name)
        if path.is_relative_to(ROOT):add('source/'+path.relative_to(ROOT).as_posix(),path)
    add('source/'+Path(__file__).resolve().relative_to(ROOT).as_posix(),__file__)
    if report.get('resume'):
        assert report['resume']['reusedCommands']==len(json.loads(Path(report['resume']['commands']).read_text(encoding='utf-8')))
        add('source-history/runner-before-resume.py',report['resume']['runnerSource'])
        add('reports/resumed-commands.json',report['resume']['commands'])
    if args.diagnostic:
        text=args.diagnostic.read_text(encoding='utf-8')
        assert 'high=1 low=0 state=' in text and 'Arduino boot timeout' in text
        add('diagnostic/original-owned-sketch-timeout.log',args.diagnostic)
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as z:
        for name,data in sorted(payload.items()):z.writestr(name,data)
    save(out/'manifesto.json',dict(passed=True,scope='Nominal software ADC and original USB-enabled Arduino sketch: setup, GPIO IRQ, analogRead and delay in real Core',
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),reportSha256=sha(args.report),
        portableTests=10,arduinoProcesses=48,arduinoEpochs=96,regressionProcesses=len(regressions),regressionEpochs=sum(r['epochs'] for r in regressions),
        profileContractProcesses=1,coreProcesses=len(report['commands']),coreEpochs=sum(r['epochs'] for r in report['runs']),
        resumedCommands=report['resume']['reusedCommands'] if report.get('resume') else 0,
        nativeProviderSha256=report['providerSha256'],nativeProviderReused=True,arduinoElfReusedWithinCampaign=True,usbEnabled=True,
        arduinoElfSha256=report['arduinoElfSha256'],previousArduinoElfSha256=usb['arduinoElfSha256'],
        ownedFixtureChanged=True,sdkFilesByteIdenticalToPrevious=True,sdkSourcesCompiled=56,ownedSketchSourcesCompiled=1,
        commonObjects=report['commonObjects'],unchangedCommonObjects=report['unchangedCommonObjects'],
        sdkSourcesBundled=False,binaryPayloads=False,runtimeArduinoSketchAccepted=True,fullArduinoCorpusAccepted=False,fullAdcAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),output=str(out))))


if __name__=='__main__':main()
