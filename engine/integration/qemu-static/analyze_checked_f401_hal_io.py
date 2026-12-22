"""Audit real HAL USART2/TIM2, unchanged production, and retained regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,zipfile,struct
from pathlib import Path
from analyze_checked_usart_burst import main as retained_audit
from checked_f401_hal_io_oracle import verify as verify_io
from checked_f401_hal_oracle import verify as verify_hal
from checked_f401_clock_oracle import verify as verify_clock
from build_checked_f401_hal_io import inputs
from build_checked_f401_hal import VENDOR

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--root',type=Path,required=True);p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    prefix=a.root/'arm-f401-hal-io-retained-audit';cached=prefix.with_name(prefix.name+'-campaign.json')
    if not cached.exists():
        retained_audit(['--root',str(a.root),'--output-prefix',str(prefix),'--campaign-prefix','arm-core-f401-hal-io','--focused-label','third','--focused-cases','5','--final-cases','1988','--model-name','arm-f401-hal-model-accepted','--model-commands','28'])
    retained=json.loads(cached.read_text());final=a.root/'arm-core-f401-hal-io-final';report=final.with_suffix('.json');result=json.loads(report.read_text())
    assert retained['passed'] and retained['campaigns'][-1]['sha256']==sha(report)
    evidence=Path(retained['evidence']['path']);assert sha(evidence)==retained['evidence']['sha256']
    items={}
    with zipfile.ZipFile(evidence) as z:
        for name in z.namelist():
            items['retained/'+name]=z.read(name)
            if '/' not in name and name.endswith('.py'):assert z.read(name)==Path(__file__).with_name(name).read_bytes(),name
    items['retained/audit.json']=cached.read_bytes()
    assert result['passed'] and len(result['runs'])==1988
    previous=json.loads((a.root/'arm-core-f401-hal-final.json').read_text());production={}
    root=Path(__file__).resolve().parents[3]
    for path,digest in previous['sourceBindings'].items():
        relative=Path(path).relative_to(root).as_posix() if Path(path).is_relative_to(root) else ''
        if any(relative.startswith(folder+'/') for folder in ('core/src','core/include','engine/ip','engine/cpu','engine/core')):
            assert sha(path)==digest==result['sourceBindings'][path],path;production[relative]=digest
    # The full baseline was audited before the smoke report-only correction.
    # Freeze and check the corrected runner/auditor in a new focused campaign;
    # no product, descriptor, guest, executable or oracle bytes may differ.
    smoke_dist=a.root/'arm-core-f401-hal-io-optimized-smoke-accepted2'
    smoke_report=smoke_dist.with_suffix('.json');smoke=json.loads(smoke_report.read_text())
    assert smoke['passed'] and len(smoke['runs'])==5 and len(smoke['buildCommands'])==4
    smoke_manifest=json.loads((smoke_dist/'prebuild-sources.json').read_text());smoke_members=json.loads((smoke_dist/'prebuild-source-members.json').read_text())
    assert smoke_manifest==smoke['sourceBindings'] and sha(smoke_dist/'prebuild-sources.zip')==smoke['sourceZipSha256']
    with zipfile.ZipFile(smoke_dist/'prebuild-sources.zip') as archive:
        for path,digest in smoke_manifest.items():
            assert sha(path)==digest,path
            assert hashlib.sha256(archive.read(smoke_members[path])).hexdigest()==digest
    runner_changes={}
    allowed={str(Path(__file__).resolve()),str(Path(__file__).with_name('test_checked_mcu_session.py').resolve())}
    for path,digest in result['sourceBindings'].items():
        current=sha(path)
        if current!=digest:
            assert path in allowed and smoke_manifest[path]==current,path
            runner_changes[path]=dict(fullBaseline=digest,focusedCurrent=current)
    assert set(runner_changes)==allowed
    for path,digest in smoke['objects'].items():assert sha(path)==digest,path
    for artifact in smoke['halIoInputs'].values():assert sha(artifact['path'])==artifact['sha256']
    for name,artifact in smoke['executables'].items():assert sha(artifact['path'])==artifact['sha256']==result['executables'][name]['sha256']
    for i,run in enumerate(smoke['runs']):
        assert run['passed'] and run['returncode']==0 and not run['timedOut']
        assert sha(smoke_dist/f'case-{i}.log')==run['logSha256'];verify_io(run)
    for path,digest in smoke['preserved'].items():assert sha(path)==digest
    for name in ('prebuild-sources.json','prebuild-source-members.json','prebuild-objects.json'):
        items['optimized-smoke/'+name]=(smoke_dist/name).read_bytes()
    for log in smoke_dist.glob('*.log'):items['optimized-smoke/'+log.name]=log.read_bytes()
    items['optimized-smoke/report.json']=smoke_report.read_bytes()

    expected={(rate,origin) for rate in ('1','1.5','2','2.5','3','0') for origin in (0,1234)}
    proofs={};matrices={}
    for run in result['runs']:
        kind=run['kind']
        if kind not in ('f401-hal-io','f401-hal','f401-clock'):continue
        proof={'f401-hal-io':verify_io,'f401-hal':verify_hal,'f401-clock':verify_clock}[kind](run)
        if run['clock']!='rational':continue
        key=kind+'/'+run['mode'];matrices.setdefault(key,set()).add((run['rate'],run['origin']))
        if key not in proofs:proofs[key]=proof
        assert proofs[key]==proof,(key,run['rate'],run['origin'])
    assert len(matrices)==14 and all(matrix==expected for matrix in matrices.values())
    for name in ('halIoInputs','halInputs','f401Inputs','f401ClockInputs'):
        for artifact in result[name].values():assert sha(artifact['path'])==artifact['sha256']
    for path in inputs():assert sha(path)==result['sourceBindings'][str(path.resolve())]
    # Independently decode the compiled descriptor's selected IPs, IRQs and AF.
    blob=Path(result['halIoInputs']['descriptor']['path']).read_bytes();_,_,_,count,start,_,_=struct.unpack_from('<8s6I',blob)
    def text(i):return blob[start+i:blob.index(b'\0',start+i)].decode()
    tables={}
    for i in range(count):
        kind,stride,offset,rows=struct.unpack_from('<4I',blob,32+16*i);tables[kind]=[struct.unpack_from('<'+'I'*(stride//4),blob,offset+stride*j) for j in range(rows)]
    peripherals={text(row[0]):(i,row) for i,row in enumerate(tables[4])}
    for name,ip,base,irq in (('TIM2','st-timer',0x40000000,28),('USART2','st-usart',0x40004400,38)):
        index,row=peripherals[name];assert text(row[1])==ip and row[3:5]==(base,1024)
        assert any(r[0]==index and r[1]==irq for r in tables[5])
    assert 'USART3' not in peripherals
    # Pin routes are keyed by owning package pin index and peripheral index.
    pins={text(row[0]):i for i,row in enumerate(tables[7]) if row[1]==0xffffffff}
    assert 'PB11' not in pins
    routes={(text(row[0]),row[1],text(tables[4][row[2]][0]),text(row[3])) for row in tables[7] if row[1]!=0xffffffff}
    assert routes=={('PA0',1,'TIM2','ch1'),('PA2',7,'USART2','tx'),('PA3',7,'USART2','rx')}
    descriptor=dict(peripherals=sorted(peripherals),pins=sorted(pins))
    for name in ('stm32f4xx-hal-driver','cmsis-device-f4'):items['licenses/'+name+'.txt']=(VENDOR/name/'LICENSE.md').read_bytes()
    # Reuse a previously validated pin set only after checking each actual blob.
    old=json.loads((root/'engine/integration/qemu-static/results/2026-12-22-arm-core-f401-hal-campaign.json').read_text())
    for name,digest in old['vendorPins']['cmsisCoreBlobs'].items():
        data=(VENDOR/'cmsis-core'/name).read_bytes();assert hashlib.sha1(('blob '+str(len(data))+'\0').encode()+data).hexdigest()==digest
    budget=a.root/'arm-f401-hal-io-budget-accepted';b=json.loads((budget/'report.json').read_text());assert b['passed'] and len(b['cases'])==3
    for path,digest in b['sourceBindings'].items():assert sha(path)==digest
    assert Path(b['command'][0]).resolve()==Path(result['executables']['checked_firmware_loader_test']['path']).resolve()
    assert sha(budget/'command.log')==b['logSha256']
    for name in ('report.json','cases.json','command.log'):items['budget/'+name]=(budget/name).read_bytes()
    for name in ('analyze_checked_f401_hal_io.py','build_checked_f401_hal_io.py','checked_f401_hal_io_oracle.py','checked_f401_hal_oracle.py','checked_f401_clock_oracle.py'):items[name]=Path(__file__).with_name(name).read_bytes()
    first=a.root/'arm-core-f401-hal-io-first';manifest=json.loads((first/'prebuild-sources.json').read_text());members=json.loads((first/'prebuild-source-members.json').read_text())
    with zipfile.ZipFile(first/'prebuild-sources.zip') as z:
        for path,digest in manifest.items():assert hashlib.sha256(z.read(members[path])).hexdigest()==digest
    items['experiments/build-first/prebuild-sources.json']=(first/'prebuild-sources.json').read_bytes();items['experiments/build-first/build-0.log']=(first/'build-0.log').read_bytes()
    failed_smoke=a.root/'arm-core-f401-hal-io-optimized-smoke'
    failed_manifest=json.loads((failed_smoke/'prebuild-sources.json').read_text());failed_members=json.loads((failed_smoke/'prebuild-source-members.json').read_text())
    with zipfile.ZipFile(failed_smoke/'prebuild-sources.zip') as archive:
        for path,digest in failed_manifest.items():assert hashlib.sha256(archive.read(failed_members[path])).hexdigest()==digest
    items['experiments/smoke-metadata/prebuild-sources.json']=(failed_smoke/'prebuild-sources.json').read_bytes()
    for log in failed_smoke.glob('*.log'):items['experiments/smoke-metadata/'+log.name]=log.read_bytes()
    items['experiments/smoke-metadata/note.txt']=b'Five runtime cases passed; metadata export failed because inherited firmware artifacts were omitted. Not accepted as a campaign. Corrected report independently frozen and retested.'
    archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'x',zipfile.ZIP_DEFLATED) as z:
        for name,data in items.items():
            assert Path(name).suffix in ('.json','.log','.txt','.py'),name;z.writestr(name,data)
    summary=dict(passed=True,scope='Real pinned HAL USART2 1Mbaud physical self-loop and TIM2 100us IRQ on descriptor-only F401 extension; no new production implementation; nominal clock, no full chip, silicon cycle or throughput acceptance',campaigns=retained['campaigns'],acceptedCases=2003,ioCases=36,runnerReportCorrection=runner_changes,optimizedSmoke=dict(cases=5,buildCommands=4,buildSeconds=sum(smoke['buildDurationsNs'])/1e9,sha256=sha(smoke_report)),ioProofs={k:v for k,v in proofs.items() if k.startswith('f401-hal-io/')},retainedHalProofs={k:v for k,v in proofs.items() if not k.startswith('f401-hal-io/')},unchangedProductionInputs=len(production),productionBindings=production,descriptor=descriptor,vendorPins=old['vendorPins'],providerSha256=result['dllSha256'],preserved=result['preserved'],retainedProofModes=dict(timing=85,dma=14,burst=9,usartDma=12),memoryBudget=dict(cases=3,sha256=sha(budget/'report.json')),sourceArchives=retained['sourceArchives'],experiments=[dict(name=first.name,accepted=False,reason='missing real HAL TIM extension source',sourceZipSha256=sha(first/'prebuild-sources.zip'))],evidence=dict(path=str(archive),sha256=sha(archive),members=len(items)))
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps(dict(passed=True,cases=2003,ioCases=36,unchangedProductionInputs=len(production))))
if __name__=='__main__':main()
