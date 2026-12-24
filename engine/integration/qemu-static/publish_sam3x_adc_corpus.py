"""Publish original Arduino ADC/IRQ/editor corpus and corrected idle evidence.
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
    for key in ('report','smoke','adc','firmware','editor','output'):parser.add_argument('--'+key,type=Path,required=True)
    args=parser.parse_args()
    report,smoke,adc,firmware,editor=[json.loads(getattr(args,k).read_text(encoding='utf-8')) for k in ('report','smoke','adc','firmware','editor')]
    assert report['passed'] and not report['smoke'] and smoke['passed'] and smoke['smoke']
    assert report['build']==smoke['build'] and report['ts']==smoke['ts'] and report['providerSha256']==adc['providerSha256']
    assert report['nativeIrq37Accepted'] and report['editorCorpusAccepted'] and not report['fullAdcAccepted'] and not report['fullAuditComplete']
    for record in (report,smoke):
        for group in ('inputs','protected','artifacts','tools'):
            for name,digest in record[group].items():assert sha(name)==digest,name
    assert firmware['compiled'] and firmware['usbEnabled'] and len(firmware['sources'])==57 and sha(firmware['elf'])==report['firmwareSha256']
    old_command=next(c for c in adc['commands'] if c['name'].startswith('arduino-'))
    prior=json.loads((Path(old_command['command'][3]).parent/'report.json').read_text(encoding='utf-8'))
    def sdk_files(record):
        folder=Path(str(record['sources'][0]).split('\\sdk\\',1)[0])/'sdk'
        return {Path(p).relative_to(folder).as_posix():digest for p,digest in record['upstream'].items()}
    assert sdk_files(firmware)==sdk_files(prior)
    assert firmware['symbols']['ADC_Handler']!=firmware['symbols']['HardFault_Handler']
    groups={k:[r for r in report['runs'] if r['kind']==k] for k in ('native','editor','idle-repair','negative','regression')}
    assert {k:len(v) for k,v in groups.items()}==dict(native=48,editor=14,**{'idle-repair':24},negative=2,regression=3)
    factors=('1','1.5','2','2.5','3','0')
    assert {(r['factor'],r['origin'],r['mode'],r['idle']) for r in groups['native']}=={
        (f,o,m,i) for f in factors for o in (0,123456789) for m in ('exclusive','service') for i in ('0','1')}
    assert {(r['factor'],r['origin'],r['mode'],r['idle']) for r in groups['idle-repair']}=={
        (f,o,m,'0') for f in factors for o in (0,123456789) for m in ('exclusive','service')}
    assert {(r['factor'],r['idle']) for r in groups['editor']}=={(f,i) for f in (*factors,'switch') for i in ('0','1')}
    assert len(report['commands'])==92 and sum(r['epochs'] for r in report['runs'])==182
    commands={c['name']:c for c in report['commands']};traces={};payload={}
    expected=lambda ch:4095 if ch%5==4 else (ch%5)*1024
    channels=(7,6,5,4,3,2,1,0,10,11,12,13)
    for row in report['runs']:
        assert row['passed'];command=commands[row['name']];log=args.report.parent/command['log'];assert sha(log)==command['logSha256'] and not command['returncode']
        text=log.read_text(encoding='utf-8');assert 'shutdown failed' not in text and 'quarantined' not in text
        if row['kind'] in ('native','editor','idle-repair'):
            assert command['environment']['LASECSIMUL_LQEMU_IDLE_HORIZON']==row['idle']
            assert 'LASECSIMUL_LQEMU_IDLE_FAST_FORWARD' not in command['environment']
        if row['kind']=='native':
            for epoch in range(row['epochs']):
                lines=[l for l in text.splitlines() if l.startswith(f'ARDUINO STATE {epoch} ')]
                assert len(lines)==1;state=list(map(int,lines[0].split()[3:99]));assert len(state)==96
                assert state[:2]==[0x43544f52,0x41524455] and state[4:10]==[0,2,1,28,1,512]
                assert state[12:16]==[1,53,2048,0] and not state[26]
                assert state[16]&0x03007fff==0x03007fff and state[17:19]==[0,0xefff] and not state[19]&0x03007fff
                assert state[20]&0x03007fff==0x03004081 and state[21:24]==[0,2048,4095] and not state[24]&0x03007fff
                assert state[25]&(1<<31)
                assert state[32:44]==[expected(ch)>>2 for ch in channels] and state[44:56]==[expected(ch) for ch in channels]
                assert state[64:79]==[expected(ch) for ch in range(15)]
                assert not any(state[i] for i in (*range(27,32),*range(56,64),*range(79,96)))
                trace=[l.split()[3:] for l in text.splitlines() if l.startswith(f'ARDUINO TRACE {epoch} ')]
                key=(row['origin'],row['mode'],epoch);current=(trace,state)
                if key in traces:assert traces[key]==current
                else:traces[key]=current
                events=[list(map(int,fields)) for fields in trace]
                starts=[r for r in events if r[2]==0x400c0000 and r[3]==2 and r[4]]
                assert len(starts)==27
                assert any(r[2]==0x400c0024 and r[3]==1<<24 and r[4] for r in events)
                assert any(r[2]==0x400c0028 and r[3]==1<<24 and r[4] for r in events)
                assert any(r[2]==0x400c0008 and r[3]==0xe0000007 and r[4] for r in events)
        elif row['kind']=='editor':
            assert 'SAM EDITOR ADC CORPUS analog=12x10,12 external=15 IRQ37=53 sequences=numeric15,permuted3 firmware=verified-by-guest descriptor-changes=refused' in text
            assert 'moved=1 restart=fresh cache=per-execution changes=refused shutdown=clean' in text
        elif row['kind']=='negative':
            assert text.count('wrong-voltage=detected guest-error=20 success=absent')==row['epochs']
        elif row['kind']=='idle-repair':
            old=next(c for c in adc['commands'] if c['name']==row['name'][len('repair-idle-'):])
            prior_text=(args.adc.parent/old['log']).read_text(encoding='utf-8')
            extract=lambda body:[l for l in body.splitlines() if l.startswith(('ARDUINO TRACE ','ARDUINO STATE '))]
            assert extract(text)==extract(prior_text)
    assert 'adc-contract' in commands
    assert sha(Path(report['build'])/'lqemu_checked_host.lib')==sha(Path(adc['build'])/'lqemu_checked_host.lib')

    def add(name,source):
        data=Path(source).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload,name;payload[name]=data

    for key in ('report','smoke','adc','firmware','editor'):add('reports/'+key+'.json',getattr(args,key))
    for record,path,label in ((report,args.report,'full'),(smoke,args.smoke,'build-smoke')):
        for c in record['commands']:
            source=path.parent/c['log'];assert c['returncode']==0 and sha(source)==c['logSha256'];add('logs/'+label+'/'+c['log'],source)
    escaped=[]
    for name in report['inputs']:
        p=Path(name)
        if not p.is_relative_to(ROOT):continue
        relative=p.relative_to(ROOT).as_posix();data=p.read_bytes()
        if b'\0' in data:
            assert relative=='extension/src/catalog/deviceUniqueness.ts'
            entry='source-escaped/'+relative+'.json'
            payload[entry]=(json.dumps(dict(path=relative,sha256=sha(p),encoding='utf-8',text=data.decode('utf-8')),ensure_ascii=True,indent=2)+'\n').encode()
            escaped.append(dict(path=relative,entry=entry,sha256=sha(p)))
        else:add('source/'+relative,p)
    collector=ROOT/'engine/integration/qemu-static/test_sam3x_adc.py'
    assert sha(collector)==report['sourceDelta'][str(collector)]['current']
    add('source/'+collector.relative_to(ROOT).as_posix(),collector)
    add('source/'+Path(__file__).resolve().relative_to(ROOT).as_posix(),__file__)
    if report.get('sourcePhase'):
        phase=report['sourcePhase'];old_smoke=json.loads(Path(phase['smoke']).read_text(encoding='utf-8'))
        assert old_smoke['passed'] and old_smoke['smoke']
        expected_paths={str(ROOT/p) for p in ('core/test/core/mcu/CheckedSam3xArduinoAdcCorpusTest.cpp',
            'extension/src/mcu/checkedSam3xEditor.realCore.test.ts','engine/integration/qemu-static/test_sam3x_adc_corpus.py')}
        assert set(phase['history'])==expected_paths
        for name,record in phase['history'].items():
            assert sha(record['path'])==record['sha256']==old_smoke['inputs'][name]
            add('source-history/'+Path(record['path']).name,record['path'])
        cpp=ROOT/'core/test/core/mcu/CheckedSam3xArduinoAdcCorpusTest.cpp'
        inserted='''    if(wrong){
        session.components().registerFactory("error-load",[](const ComponentParams&){return std::make_unique<components::Resistor>(std::array<Pin,2>{Pin{"p"},Pin{"n"}},1000000);});
        const auto errorLoad=session.addComponent("error-load",{});session.connectWire(chip,"PA14",errorLoad,"p");session.connectWire(errorLoad,"n",g,"p");
    }
'''
        current=cpp.read_text(encoding='utf-8');assert current.count(inserted)==1
        assert current.replace(inserted,'')==Path(phase['history'][str(cpp)]['path']).read_text(encoding='utf-8')
        for key in ('smoke','commands','sources'):add('reports/phase-'+key+'.json',phase[key])
        failed=Path(phase['commands']).parent/'wrong-voltage-exclusive.log'
        assert 'nodeVoltageOfPin(chip,"PA14")>3.29' in failed.read_text(encoding='utf-8')
        add('diagnostic/unwired-error-probe.log',failed)
    for name in report['artifacts']:
        p=Path(name)
        if p.parent==args.report.parent and p.name.endswith('-state.json'):add('states/'+p.name,p)
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED) as z:
        for name,data in sorted(payload.items()):z.writestr(name,data)
    save(out/'manifesto.json',dict(passed=True,scope='Original Arduino ADC corpus: native IRQ37, 12 analog pins/resolutions, 15-channel numeric and 3-channel permuted sequences, real editor/factory IPC and corrected idle-off evidence',
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),escapedOwnSources=escaped,reportSha256=sha(args.report),
        nativeProcesses=48,nativeEpochs=96,editorProcesses=14,editorEpochs=28,idleRepairProcesses=24,idleRepairEpochs=48,
        negativeProcesses=2,negativeEpochs=4,regressionProcesses=3,regressionEpochs=6,profileContractProcesses=1,totalProcesses=92,totalEpochs=182,
        priorIdleOffLabelsInvalid=True,idleEnvironmentKey='LASECSIMUL_LQEMU_IDLE_HORIZON',
        reusedRuntimeCommands=sum('reusedFrom' in c for c in report['commands']),nativeProviderSha256=report['providerSha256'],nativeProviderReused=True,
        runtimeBridgeLibraryByteIdentical=True,positiveNativeCircuitUnchanged=True,negativeErrorProbeLoadOhms=1000000,
        commonObjects=report['commonObjects'],unchangedCommonObjects=report['unchangedCommonObjects'],sdkFilesByteIdentical=True,sdkSourcesCompiled=56,
        ownedSketchSourcesCompiled=1,usbEnabled=True,firmwareSha256=report['firmwareSha256'],vscodeSurfaceMocked=True,newBrowserRendering=False,
        sdkSourcesBundled=False,binaryPayloads=False,fullArduinoCorpusAccepted=False,fullAdcAccepted=False,fullDueBoardAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),output=str(out))))


if __name__=='__main__':main()
