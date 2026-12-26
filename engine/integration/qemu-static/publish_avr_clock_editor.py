"""Publish original-sketch time/graph evidence as own text and hash metadata.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from test_service_api import ROOT, sha, save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','core','native','multiply_controls','firmware','negative','client','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();data={key:json.loads(getattr(a,key).read_text(encoding='utf-8')) for key in ('campaign','core','native','multiply_controls','firmware','negative','client')}
    report=data['campaign'];assert report['passed'] and not report['smoke'] and report['epochs']==32
    assert report['positiveProcesses']==16 and report['negativeProcesses']==2
    for name,r in data.items():
        groups=('inputs','protected','artifacts') if name in ('campaign','core','native','multiply_controls') else ('inputs','outputs') if name=='client' else ('inputs','upstream','artifacts')
        for group in groups:
            for file,digest in r.get(group,{}).items():assert sha(file)==digest,file
    payload={}
    def add(name,file,expected=None):
        file=Path(file);assert name not in payload
        if expected:assert sha(file)==expected,file
        file.read_bytes().decode('utf-8');payload[name]=file
    for name in data:add('reports/'+name+'.json',getattr(a,name))
    add('campaign/commands.json',a.campaign.parent/'commands.json')
    for file,digest in report['artifacts'].items():add('campaign/'+Path(file).name,file,digest)
    for name in ('before-multiply-probe.json','before-multiply-probe.log'):
        file=a.campaign.parent.parent/name;add('diagnostic/'+name,file)
    assert data['native']['passed'] and data['multiply_controls']['passed'] and data['multiply_controls']['negativeProcesses']==10
    for row in data['native']['commands']:
        if row['name'].endswith('-ctest'):
            file=a.native.parent/row['log'];assert '100% tests passed out of 88' in file.read_text(encoding='utf-8')
            add('native/'+row['log'],file,row['logSha256'])
    for row in data['multiply_controls']['commands']:
        if row['name'].endswith('-run'):
            file=Path(row['log']);add('multiply-controls/'+file.parent.name+'/'+file.name,file,row['logSha256'])
    # Accepted smoke inputs may differ after a diagnostic fix; it is not acceptance.
    for attempt in a.campaign.parent.parent.glob('smoke-*'):
        commands=attempt/'commands.json'
        if not commands.exists():continue
        add('attempts/'+attempt.name+'/commands.json',commands)
        for row in json.loads(commands.read_text(encoding='utf-8')):
            if not row['returncode']:continue
            add('attempts/'+attempt.name+'/'+row['log'],attempt/row['log'],row['logSha256'])
    add('client/tsc.log',data['client']['log'],data['client']['logSha256'])
    names=['engine/integration/qemu-static/build_avr_arduino.py','engine/tests/fixtures/avr_arduino_clock.cpp']
    for name in names:add('source/'+name,ROOT/name,data['firmware']['inputs'][str(ROOT/name)])
    for name in ('engine/CMakeLists.txt','engine/cpu/avr/prototype.c','engine/cpu/avr/prototype.h','engine/tests/avr_multiply_test.c'):
        add('source/'+name,a.native.parent/'source'/name,data['native']['inputs'][str(ROOT/name)])
    for name,owner in [('build_avr_multiply.py','native'),('test_avr_multiply_controls.py','multiply_controls')]:
        file=ROOT/'engine/integration/qemu-static'/name;add('source/'+file.relative_to(ROOT).as_posix(),file,data[owner]['inputs'][str(file)])
    probe=ROOT/'engine/tests/avr_arduino_clock_probe.c';add('source/'+probe.relative_to(ROOT).as_posix(),probe)
    for name in ('build_avr_clock_editor.py','compile_avr_clock_editor.py','test_avr_clock_editor.py'):
        file=ROOT/'engine/integration/qemu-static'/name;owner='core' if name.startswith('build_') else 'client' if name.startswith('compile_') else 'campaign'
        add('source/'+file.relative_to(ROOT).as_posix(),file,data[owner]['inputs'][str(file)])
    test=ROOT/'extension/src/mcu/checkedAvrClock.realCore.test.ts'
    add('source/'+test.relative_to(ROOT).as_posix(),test,data['client']['inputs'][str(test)])
    add('source/'+Path(__file__).relative_to(ROOT).as_posix(),__file__)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);archive=out/'evidencias-textuais.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,file in sorted(payload.items()):z.writestr(name,file.read_bytes())
    with ZipFile(archive) as z:
        assert not z.testzip()
        for name,file in payload.items():assert z.read(name)==file.read_bytes()
    save(out/'manifesto.json',dict(passed=True,epochs=32,positiveProcesses=16,negativeProcesses=2,rowsPerCapture=1251,
        digitalRows=40032,analogRowsPerChannel=40032,analogChannels=4,productionMain=True,vscodeSurfaceMocked=True,
        ramInjected=False,throughputMeasured=False,coreCompilerJobs=1,maxConcurrentCompilerProcesses=2,
        multiplyCasesPerCompiler=3538944,multiplyNegativeProcesses=10,engineTestsPerCompiler=88,
        archive=dict(path=archive.name,sha256=sha(archive),entries=len(payload)),entries={name:sha(file) for name,file in sorted(payload.items())},
        binaryBodiesPublished=False,thirdPartySourceBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
