"""Audit real F401 HAL DMA plus freshly rerun peripheral regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,struct,zipfile
from pathlib import Path
from checked_f401_hal_dma_oracle import verify
from checked_f401_hal_io_oracle import verify as verify_io
from checked_f401_hal_oracle import verify as verify_hal
from checked_f401_clock_oracle import verify as verify_clock
from analyze_checked_usart_burst import main as generic_audit
from build_checked_f401_hal_dma import inputs
from build_checked_f401_hal import VENDOR
ROOT=Path(__file__).resolve().parents[3]
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--root',type=Path,required=True);p.add_argument('--output-prefix',type=Path,required=True);a=p.parse_args()
    prefix=a.root/'arm-f401-hal-dma-regression-audit';cached=prefix.with_name(prefix.name+'-campaign.json')
    if not cached.exists():generic_audit(['--root',str(a.root),'--output-prefix',str(prefix),'--campaign-prefix','arm-core-f401-hal-dma-regression','--focused-label','first','--focused-cases','5','--final-cases','1988','--model-name','arm-f401-hal-dma-model-first','--model-commands','28'])
    regression=json.loads(cached.read_text());old_report=a.root/'arm-core-f401-hal-dma-regression-final.json';old=json.loads(old_report.read_text())
    assert regression['passed'] and regression['campaigns'][-1]['sha256']==sha(old_report)
    evidence=Path(regression['evidence']['path']);assert sha(evidence)==regression['evidence']['sha256']
    items={}
    with zipfile.ZipFile(evidence) as z:
        for name in z.namelist():
            items['regression/'+name]=z.read(name)
            if '/' not in name and name.endswith('.py'):assert z.read(name)==Path(__file__).with_name(name).read_bytes(),name
    items['regression/audit.json']=cached.read_bytes()
    # Freshly verify all existing F401 clock/HAL oracles, not just process exit.
    existing={};existing_matrix={};expected={(rate,origin) for rate in ('1','1.5','2','2.5','3','0') for origin in (0,1234)}
    for run in old['runs']:
        kind=run['kind']
        if kind not in ('f401-hal-io','f401-hal','f401-clock'):continue
        proof={'f401-hal-io':verify_io,'f401-hal':verify_hal,'f401-clock':verify_clock}[kind](run)
        if run['clock']=='rational':
            key=kind+'/'+run['mode'];existing.setdefault(key,proof);assert existing[key]==proof
            existing_matrix.setdefault(key,set()).add((run['rate'],run['origin']))
    assert len(existing_matrix)==14 and all(m==expected for m in existing_matrix.values())
    campaigns=[];canonical={};matrix={};source_archives=[]
    for label,count in (('fourth',7),('final',62)):
        dist=a.root/('arm-core-f401-hal-dma-'+label);report=dist.with_suffix('.json');r=json.loads(report.read_text())
        assert r['passed'] and len(r['runs'])==count
        manifest=json.loads((dist/'prebuild-sources.json').read_text());members=json.loads((dist/'prebuild-source-members.json').read_text())
        assert manifest==r['sourceBindings'] and sha(dist/'prebuild-sources.zip')==r['sourceZipSha256']
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as archive:
            for path,digest in manifest.items():
                assert hashlib.sha256(archive.read(members[path])).hexdigest()==digest,path
                if label=='final':assert sha(path)==digest,path
        for path,digest in r['preserved'].items():assert sha(path)==digest,path
        for i,run in enumerate(r['runs']):
            assert run['passed'] and run['returncode']==0 and not run['timedOut'] and sha(dist/f'case-{i}.log')==run['logSha256']
            proof=verify(run)
            if label=='final' and run['clock']=='rational':
                key=run['mode'];canonical.setdefault(key,proof);assert canonical[key]==proof,(key,run['rate'],run['origin'])
                matrix.setdefault(key,set()).add((run['rate'],run['origin']))
        for name in ('prebuild-sources.json','prebuild-source-members.json','prebuild-objects.json'):items[label+'/'+name]=(dist/name).read_bytes()
        for log in dist.glob('*.log'):items[label+'/'+log.name]=log.read_bytes()
        items[label+'/report.json']=report.read_bytes()
        source_archives.append(dict(path=str(dist/'prebuild-sources.zip'),sha256=r['sourceZipSha256'],distributed=False))
        campaigns.append(dict(name=dist.name,cases=count,passed=True,sourceInputs=len(manifest),reusedObjects=len(r['unchangedObjects']),buildSeconds=sum(r['buildDurationsNs'])/1e9,sha256=sha(report)))
    assert set(matrix)=={'normal','fifo','wrong','disconnected','stop'} and all(m==expected for m in matrix.values())
    assert {(run['origin'],run['rate']) for run in r['runs'] if run['clock']=='legacy'}=={(0,'0'),(1234,'0')}
    for path,digest in r['objects'].items():assert sha(path)==digest,path
    assert sha(r['executable']['path'])==r['executable']['sha256']
    for artifact in r['artifacts'].values():assert sha(artifact['path'])==artifact['sha256']
    previous=json.loads((ROOT/'engine/integration/qemu-static/results/2026-12-22-arm-core-f401-hal-io-campaign.json').read_text())
    changes={path:dict(previous=digest,current=sha(ROOT/path)) for path,digest in previous['productionBindings'].items() if sha(ROOT/path)!=digest}
    assert set(changes)=={'engine/ip/src/st_dma.c','engine/ip/src/st_usart.c'}
    for path in inputs():assert sha(path)==r['sourceBindings'][str(path.resolve())]
    for path,digest in old['sourceBindings'].items():assert sha(path)==digest,path
    assert old['dllSha256']==r['dllSha256']==previous['providerSha256']
    blob=Path(r['artifacts']['descriptor']['path']).read_bytes();header=struct.unpack_from('<8s6I',blob);start=header[4]
    def text(i):return blob[start+i:blob.index(b'\0',start+i)].decode()
    tables={}
    for i in range(header[3]):
        kind,stride,offset,count=struct.unpack_from('<4I',blob,32+i*16);tables[kind]=[struct.unpack_from('<'+'I'*(stride//4),blob,offset+j*stride) for j in range(count)]
    peripherals={text(row[0]):(i,row) for i,row in enumerate(tables[4])}
    index,row=peripherals['DMA1'];assert (text(row[1]),text(row[2]),row[3],row[4])==('st-dma','f4',0x40026000,1024)
    parameters={text(p[1]):p[2] for p in tables[9] if p[0]==index}
    assert parameters=={'checked-peripheral':1,'dma-index':1,'rcc-ahb1-bit':21,'dma-sram-base':0x20000000,'dma-sram-size':0x18000,'dma-flash-base':0x08000000,'dma-flash-size':0x80000}
    routes={(text(tables[4][p[0]][0]),text(p[1]),text(tables[4][p[2]][0]),p[3],p[4]) for p in tables[6]}
    assert routes=={('USART2','rx','DMA1',5,4),('USART2','tx','DMA1',6,4)}
    assert 'DMA2' not in peripherals and 'USART3' not in peripherals
    assert {(text(tables[4][p[0]][0]),p[1]) for p in tables[5] if p[0]==index}=={('DMA1',n) for n in (11,12,13,14,15,16,17,47)}
    for name in ('stm32f4xx-hal-driver','cmsis-device-f4'):items['licenses/'+name+'.txt']=(VENDOR/name/'LICENSE.md').read_bytes()
    for name,digest in previous['vendorPins']['cmsisCoreBlobs'].items():
        data=(VENDOR/'cmsis-core'/name).read_bytes();assert hashlib.sha1(('blob '+str(len(data))+'\0').encode()+data).hexdigest()==digest
    for label in ('first','second','third'):
        dist=a.root/('arm-core-f401-hal-dma-'+label);manifest=json.loads((dist/'prebuild-sources.json').read_text());members=json.loads((dist/'prebuild-source-members.json').read_text())
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            for path,digest in manifest.items():assert hashlib.sha256(z.read(members[path])).hexdigest()==digest
        items['experiments/'+label+'/prebuild-sources.json']=(dist/'prebuild-sources.json').read_bytes()
        if dist.with_suffix('.json').exists():
            trial=json.loads(dist.with_suffix('.json').read_text());assert not trial['passed'];items['experiments/'+label+'/report.json']=dist.with_suffix('.json').read_bytes()
        for log in dist.glob('*.log'):items['experiments/'+label+'/'+log.name]=log.read_bytes()
    for name in ('analyze_checked_f401_hal_dma.py','checked_f401_hal_dma_oracle.py','test_checked_f401_hal_dma.py','build_checked_f401_hal_dma.py','checked_f401_hal_io_oracle.py','checked_f401_hal_oracle.py','checked_f401_clock_oracle.py'):items[name]=Path(__file__).with_name(name).read_bytes()
    archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'x',zipfile.ZIP_DEFLATED) as z:
        for name,data in items.items():assert Path(name).suffix in ('.json','.log','.txt','.py');z.writestr(name,data)
    summary=dict(passed=True,scope='Real pinned HAL UART DMA1 stream5/6 on F401 with physical PA2/PA3, direct and FIFO 32/8 packing, half/full callbacks, TIM2 IRQ, wrong-channel/disconnect and stop; two scoped SR/IFCR flag fixes; nominal clocks, no full-chip/silicon-cycle/throughput acceptance',acceptedCases=2064,regressionCases=1988,halDmaCases=60,campaigns=campaigns,regressionCampaigns=regression['campaigns'],proofs=canonical,existingF401Proofs=existing,productionChanges=changes,unchangedProductionInputs=len(previous['productionBindings'])-len(changes),vendorPins=previous['vendorPins'],descriptor=dict(dmaParameters=parameters,routes=sorted(routes)),providerSha256=r['dllSha256'],preserved=r['preserved'],retainedProofModes=dict(timing=85,dma=14,burst=9,usartDma=12),sourceArchives=source_archives,model=dict(name='arm-f401-hal-dma-model-first',sha256=sha(a.root/'arm-f401-hal-dma-model-first/report.json'),commands=28),experimentsAccepted=False,evidence=dict(path=str(archive),sha256=sha(archive),members=len(items)))
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps(dict(passed=True,cases=2064,halDmaCases=60,productionChanges=sorted(changes))))
if __name__=='__main__':main()
