"""Audit real pinned HAL GPIO/clock/SysTick, FLASH/VOS guards and retained regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import re
import struct
import zipfile
from pathlib import Path


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def topology(path):
    image = Path(path).read_bytes()
    magic, version, length, count, strings, size, name = struct.unpack_from('<8s6I', image)
    assert magic == b'LQCHIP3\0' and version == 3 and length == len(image) and count == 10
    def text(offset):
        return image[strings + offset:image.index(b'\0', strings + offset)].decode()
    tables = {}
    for i in range(count):
        kind, stride, start, rows = struct.unpack_from('<4I', image, 32 + 16*i)
        tables[kind] = [struct.unpack_from('<' + 'I'*(stride//4), image, start + stride*j) for j in range(rows)]
    assert text(name) == 'stm32f401re'
    cpu = tables[1][0]
    assert (text(cpu[0]), text(cpu[1]), *cpu[2:]) == ('cortex-m4f', 'armv7em', 16000000, 85, 4)
    memories = {text(r[0]): r[1:] for r in tables[2]}
    assert set(memories) == {'flash', 'boot', 'sram', 'system', 'options'}
    for name, base, size, access, kind in (
        ('flash',0x08000000,0x80000,5,3), ('boot',0,0x80000,5,4),
        ('sram',0x20000000,0x18000,7,1), ('system',0x1fff0000,0x7a10,5,2),
        ('options',0x1fffc000,8,1,2)):
        assert memories[name][:4] == (base,size,access,kind)
    assert text(tables[2][memories['boot'][4]][0]) == 'flash'
    gpio = {text(r[0]): r[3:5] for r in tables[4] if text(r[1]) == 'st-gpio'}
    assert gpio == {'GPIO'+chr(65+i):(0x40020000+1024*i,1024) for i in (0,1,2,3,7)}
    pins = {text(r[0]) for r in tables[7] if r[1] == 0xffffffff}
    expected = {'P'+p+str(i) for p in 'ABC' for i in range(16) if (p,i) != ('B',11)} | {'PD2','PH0','PH1','NRST'}
    assert pins == expected
    return dict(cpu=dict(resetHz=cpu[2],externalIrqs=cpu[3],priorityBits=cpu[4]),memories=memories,gpio=gpio,pins=sorted(pins))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root',type=Path,required=True)
    parser.add_argument('--output-prefix',type=Path,required=True)
    args = parser.parse_args()
    from analyze_checked_usart_burst import main as retained_audit
    retained_prefix=args.root/'arm-f401-hal-retained-audit'
    retained_report=retained_prefix.with_name(retained_prefix.name+'-campaign.json')
    if not retained_report.exists():
        retained_audit(['--root',str(args.root),'--output-prefix',str(retained_prefix),'--campaign-prefix','arm-core-f401-hal','--focused-label','fourth','--focused-cases','9','--final-cases','1950','--model-name','arm-f401-hal-model-accepted','--model-commands','28'])
    retained=json.loads(retained_report.read_text())
    assert retained['campaigns'][-1]['sha256']==sha(args.root/'arm-core-f401-hal-final.json')
    assert sha(retained['evidence']['path'])==retained['evidence']['sha256']
    with zipfile.ZipFile(retained['evidence']['path']) as archive:
        for name in archive.namelist():
            if '/' not in name and name.endswith('.py'):
                assert archive.read(name)==Path(__file__).with_name(name).read_bytes(),name
    assert retained['passed'] and len(retained['timingProofs'])==85
    items, campaigns, proofs = {}, [], {}
    with zipfile.ZipFile(retained['evidence']['path']) as archive:
        for name in archive.namelist():items['retained/'+name]=archive.read(name)
    items['retained/audit.json']=retained_prefix.with_name(retained_prefix.name+'-campaign.json').read_bytes()
    for label in ('fourth','final'):
        dist = args.root / ('arm-core-f401-hal-' + label)
        report = dist.with_suffix('.json')
        result = json.loads(report.read_text())
        assert result['passed'] and (label != 'fourth' or len(result['runs']) == 9)
        manifest = json.loads((dist/'prebuild-sources.json').read_text())
        members = json.loads((dist/'prebuild-source-members.json').read_text())
        assert manifest == result['sourceBindings']
        assert sha(dist/'prebuild-sources.zip') == result['sourceZipSha256']
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as archive:
            for path,digest in manifest.items():
                assert hashlib.sha256(archive.read(members[path])).hexdigest() == digest
                if label == 'final':assert sha(path) == digest,path
        for path,digest in result['preserved'].items():assert sha(path) == digest,path
        for i,run in enumerate(result['runs']):
            assert run['passed'] and run['returncode'] == 0 and not run['timedOut']
            assert sha(dist/f'case-{i}.log') == run['logSha256']
        for name in ('prebuild-sources.json','prebuild-source-members.json','prebuild-objects.json'):
            items[label+'/'+name] = (dist/name).read_bytes()
        for log in dist.glob('*.log'):items[label+'/'+log.name] = log.read_bytes()
        items[label+'/report.json'] = report.read_bytes()
        campaigns.append(dict(name=dist.name,cases=len(result['runs']),passed=True,sourceInputs=len(manifest),reusedObjects=len(result['unchangedObjects']),sha256=sha(report)))
    expected = {(clock,rate) for clock in ('legacy','rational') for rate in ('1','1.5','2','2.5','3','0')}
    for kind in ('gpio','exti'):
        runs = [r for r in result['runs'] if r['kind'] == kind and r['mode'] == 'f401']
        assert {(r['clock'],r['rate']) for r in runs} == expected and len(runs) == 12
        for run in runs:
            if kind == 'gpio':
                assert 'ports=5 pins=50 hz=16000000 high=250 low=563 setWins=688 idr01=3 invalid=6 circuit=1 arena=absent leases=retired' in run['output']
            else:
                assert 'rise=10000 fall=20000 handlers=2 ipsr=23 pr=2 ack=1 wfi=1 provisional=ignored grouped=last-clear invalid=6 arena=absent leases=retired' in run['output']
            assert 'pending=0' in run['output']
        proofs[kind] = dict(cases=len(runs),clockModes=['legacy','rational'],rates=['1','1.5','2','2.5','3','0'])
    cold = [r for r in result['runs'] if r['kind'] == 'f401-cold']
    assert len(cold) == 1
    loader = result['f401Loader']
    assert f"valid={loader['valid']} refused={loader['refused']}" in cold[0]['output']
    fixture = json.loads(Path(loader['manifest']).read_text())
    limits = {Path(c['file']).name:c['valid'] for c in fixture['cases']}
    assert {name:limits[name] for name in ('top.bin','past-top.bin','f405-stack.bin','ccm-stack.bin','past-flash.bin')} == {'top.bin':True,'past-top.bin':False,'f405-stack.bin':False,'ccm-stack.bin':False,'past-flash.bin':False}
    for path,digest in result['objects'].items():assert sha(path) == digest,path
    for key in ('executables','f401Inputs'):
        for artifact in result[key].values():assert sha(artifact['path']) == artifact['sha256']
    device = topology(result['f401Inputs']['descriptor']['path'])
    # Device support changes only descriptor data; retain exact production code.
    previous = json.loads((args.root/'arm-core-f401-clock-final.json').read_text())
    production = 0
    changed = set()
    allowed = {'core/include/lasecsimul/Types.hpp','engine/ip/src/st_rcc_clock.c','core/src/mcu/lqemu/CheckedStm32GpioAdapter.cpp','core/src/mcu/lqemu/McuComponentChecked.cpp'}
    for path,digest in previous['sourceBindings'].items():
        normalized = path.replace('\\','/')
        if any('/'+folder+'/' in normalized for folder in ('core/src','core/include','engine/ip','engine/cpu','engine/core')):
            if sha(path) != digest:
                relative=next((p for p in allowed if normalized.endswith('/'+p)),None)
                assert relative,path
                changed.add(relative)
            else:production += 1
    assert production > 100 and changed == allowed
    from checked_f401_clock_oracle import verify as verify_clock
    expected={(rate,origin) for rate in ('1','1.5','2','2.5','3','0') for origin in (0,1234)}
    clock_proofs,clock_matrices={},{}
    for run in result['runs']:
        if run['kind']!='f401-clock':continue
        proof=verify_clock(run)
        if run['clock']!='rational':continue
        mode=run['mode'];clock_matrices.setdefault(mode,set()).add((run['rate'],run['origin']))
        if mode not in clock_proofs:clock_proofs[mode]=proof
        assert clock_proofs[mode]==proof,(mode,run['rate'],run['origin'])
    assert set(clock_matrices)=={'normal','irq','stop','bad-pll','overclock'}
    assert all(matrix==expected for matrix in clock_matrices.values())
    for artifact in result['f401ClockInputs'].values():assert sha(artifact['path'])==artifact['sha256']
    # Independently decode the selected RCC parameter records in the binary.
    image=Path(result['f401ClockInputs']['descriptor']['path']).read_bytes()
    _,_,_,_,strings,_,_=struct.unpack_from('<8s6I',image)
    def text(i):return image[strings+i:image.index(b'\0',strings+i)].decode()
    tables={}
    for i in range(10):
        kind,stride,start,count=struct.unpack_from('<4I',image,32+16*i)
        tables[kind]=[struct.unpack_from('<'+'I'*(stride//4),image,start+stride*j) for j in range(count)]
    owner=next(i for i,row in enumerate(tables[4]) if text(row[0])=='RCC')
    params={text(row[1]):row[2] for row in tables[9] if row[0]==owner}
    assert params=={'hsi-start-ns':500,'hse-start-ns':1000,'pll-lock-ns':2000,'sysclk-max-hz':84000000,'hclk-max-hz':84000000,'pclk1-max-hz':42000000,'pclk2-max-hz':84000000,'pll-n-min':192,'gpio-mask':0x9f,'ahb1-fixed-bits':0}
    assert [(text(row[2]),row[1]) for row in tables[5] if row[0]==owner]==[('ready',5)]
    items['checked_f401_clock_oracle.py']=Path(__file__).with_name('checked_f401_clock_oracle.py').read_bytes()
    from checked_f401_hal_oracle import verify as verify_hal
    hal_proofs,hal_matrices={},{}
    for run in result['runs']:
        if run['kind']!='f401-hal':continue
        proof=verify_hal(run)
        if run['clock']!='rational':continue
        mode=run['mode'];hal_matrices.setdefault(mode,set()).add((run['rate'],run['origin']))
        if mode not in hal_proofs:hal_proofs[mode]=proof
        assert hal_proofs[mode]==proof,(mode,run['rate'],run['origin'])
    assert set(hal_matrices)=={'normal','bad-flash','bad-vos','bad-gpio-byte','bad-flash-byte','stop'}
    assert all(matrix==expected for matrix in hal_matrices.values())
    for artifact in result['halInputs'].values():assert sha(artifact['path'])==artifact['sha256']
    for name in ('checked_f401_hal_oracle.py','build_checked_f401_hal.py'):
        items[name]=Path(__file__).with_name(name).read_bytes()
    from build_checked_f401_hal import inputs,VENDOR
    vendor_inputs=inputs()
    core_blobs={'core_cm4.h':'e21cd149256038244e709070864c347136d5af2a','cmsis_gcc.h':'67bda4ef3c38dadc4471129d39eb4e870dc08fc7','cmsis_compiler.h':'adbf296f15a47a93e5058abddad6742bb4b9854d','cmsis_version.h':'8b4765f186efe577be5245b59c610056d3c54cbc','mpu_armv7.h':'d9eedf81a64c381157c7cfff6f9acfb2309ddff5'}
    for name,digest in core_blobs.items():
        data=(VENDOR/'cmsis-core'/name).read_bytes()
        assert hashlib.sha1(('blob '+str(len(data))+'\0').encode()+data).hexdigest()==digest,name

    assert all(str(p.resolve()) in result['sourceBindings'] for p in vendor_inputs)
    for name in ('stm32f4xx-hal-driver','cmsis-device-f4'):
        items['licenses/'+name+'.txt']=(VENDOR/name/'LICENSE.md').read_bytes()
    added={}
    for name in ('engine/ip/include/lqemu/st_clock_control.h','engine/ip/src/st_clock_control.c','core/src/mcu/lqemu/CheckedSubwordModule.hpp'):
        path=Path(__file__).resolve().parents[3]/name
        assert str(path.resolve()) in result['sourceBindings'] and str(path.resolve()) not in previous['sourceBindings']
        added[name]=sha(path)
    blob=Path(result['halInputs']['descriptor']['path']).read_bytes()
    _,_,_,_,start,_,_=struct.unpack_from('<8s6I',blob)
    def label_at(i):return blob[start+i:blob.index(b'\0',start+i)].decode()
    rows={}
    for i in range(10):
        table,stride,offset,count=struct.unpack_from('<4I',blob,32+16*i)
        rows[table]=[struct.unpack_from('<'+'I'*(stride//4),blob,offset+stride*j) for j in range(count)]
    selected={label_at(row[0]):(i,row) for i,row in enumerate(rows[4])}
    controls={}
    for name,ip,version,base,size,parameters in (
        ('FLASH_IF','st-flash-clock','f401',0x40023c00,0x400,{'vdd-mv':3300,'flash-step-hz':30000000}),
        ('PWR','st-pwr-clock','f401',0x40007000,0x400,{'rcc-apb1-bit':28,'scale2-max-hz':84000000,'scale3-max-hz':60000000}),
        ('RCC_CR_BITBAND','arm-bitband-rcc-cr','v1',0x42470000,128,{'target':0x40023800})):
        index,row=selected[name]
        assert (label_at(row[1]),label_at(row[2]),row[3],row[4])==(ip,version,base,size)
        actual={label_at(p[1]):p[2] for p in rows[9] if p[0]==index}
        assert actual==parameters
        controls[name]=dict(base=base,size=size,parameters=actual)
    provider = json.loads((args.root/'arm-frequency-library.json').read_text())
    assert sha(provider['dll']) == provider['dllSha256'] == result['dllSha256']
    for path,digest in provider['sourceBindings'].items():assert sha(path) == digest,path
    items['provider.json'] = (args.root/'arm-frequency-library.json').read_bytes()
    items['analyze_checked_f401_hal.py'] = Path(__file__).read_bytes()
    model_dist=args.root/'arm-f401-memory-tail-accepted'
    model=json.loads((model_dist/'report.json').read_text())
    assert model['passed'] and len(model['commands'])==8
    assert sha(model['compiler']['path'])==model['compiler']['sha256']
    for path,digest in model['sourceBindings'].items():
        assert sha(Path(__file__).resolve().parents[3]/path)==sha(model_dist/path)==digest,path
    for command in model['commands']:
        assert command['returncode']==0 and sha(model_dist/command['log'])==command['sha256']
        items['memory-model/'+command['log']]=(model_dist/command['log']).read_bytes()
    items['memory-model/report.json']=(model_dist/'report.json').read_bytes()
    budget_dist=args.root/'arm-f401-hal-budget-accepted'
    budget=json.loads((budget_dist/'report.json').read_text())
    assert budget['passed'] and budget['returncode']==0 and len(budget['cases'])==3
    assert sha(budget_dist/'command.log')==budget['logSha256']
    for path,digest in budget['sourceBindings'].items():assert sha(path)==digest,path
    assert Path(budget['command'][0]).resolve()==Path(result['executables']['checked_firmware_loader_test']['path']).resolve()
    for name in ('report.json','cases.json','command.log'):items['memory-budget/'+name]=(budget_dist/name).read_bytes()
    items['test_checked_f401_budget.py']=Path(__file__).with_name('test_checked_f401_budget.py').read_bytes()
    failed = args.root/'arm-core-f401-first'
    failed_manifest=json.loads((failed/'prebuild-sources.json').read_text())
    failed_members=json.loads((failed/'prebuild-source-members.json').read_text())
    with zipfile.ZipFile(failed/'prebuild-sources.zip') as archive:
        for path,digest in failed_manifest.items():assert hashlib.sha256(archive.read(failed_members[path])).hexdigest()==digest
    items['experiments/first/prebuild-sources.json']=(failed/'prebuild-sources.json').read_bytes()
    for log in failed.glob('*.log'):items['experiments/first/'+log.name]=log.read_bytes()
    hal_experiments=[]
    for experiment in ('first','second'):
        dist=args.root/('arm-core-f401-hal-'+experiment)
        trial=json.loads(dist.with_suffix('.json').read_text());assert not trial['passed']
        manifest=json.loads((dist/'prebuild-sources.json').read_text());members=json.loads((dist/'prebuild-source-members.json').read_text())
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as archive:
            for path,digest in manifest.items():assert hashlib.sha256(archive.read(members[path])).hexdigest()==digest
        items['experiments/hal-'+experiment+'/report.json']=dist.with_suffix('.json').read_bytes()
        for log in dist.glob('*.log'):items['experiments/hal-'+experiment+'/'+log.name]=log.read_bytes()
        hal_experiments.append(dict(name=dist.name,passed=False,accepted=False,sha256=sha(dist.with_suffix('.json'))))
    archive = args.output_prefix.with_name(args.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'x',zipfile.ZIP_DEFLATED) as output:
        for name,data in items.items():output.writestr(name,data)
    summary = dict(passed=True,scope='Real STM32Cube HAL 1.8.6 and CMSIS v2.6.12 on F401: RCC 84MHz, FLASH_ACR/PWR_CR guards at nominal 3.3V, GPIO electrical circuit, SysTick/HAL_Delay and stop; no full chip/HAL peripheral or analog/silicon latency acceptance',campaigns=campaigns,device=device,proofs=proofs,loader=dict(valid=loader['valid'],refused=loader['refused']),unchangedProductionInputs=production,rccProductionChanges=sorted(changed),providerSha256=provider['dllSha256'],retainedProofModes=dict(timing=85,dma=14,burst=9,usartDma=12),memoryModel=dict(passed=True,commands=8,sha256=sha(model_dist/'report.json')),clockProofs=clock_proofs,rccParameters=params,halProofs=hal_proofs,halControls=controls,addedProductionInputs=added,vendorInputCount=len(vendor_inputs),vendorPins=dict(hal='6ef30cf0ef6cc29ad518f37b9e6de89b6b815f90',cmsisDevice='8c79dcf2f1d866d139a5d66240083ae6194b6dd1',cmsisCoreBlobs=core_blobs),rccReference='https://www.st.com/resource/en/reference_manual/rm0368-stm32f401xbc-and-stm32f401xde-advanced-armbased-32bit-mcusstmicroelectronics.pdf',memoryBudget=dict(passed=True,cases=3,sha256=sha(budget_dist/'report.json')),sourceArchives=retained['sourceArchives'],experiments=[dict(name=failed.name,passed=False,accepted=False,sourceArchiveSha256=sha(failed/'prebuild-sources.zip'))],halExperiments=hal_experiments,acceptedCases=sum(c['cases'] for c in campaigns)+5,reference='https://www.st.com/resource/en/datasheet/stm32f401re.pdf',evidence=dict(path=str(archive),sha256=sha(archive),members=len(items)))
    args.output_prefix.with_name(args.output_prefix.name+'-campaign.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps(dict(passed=True,cases=sum(c['cases'] for c in campaigns)+5,f401NativeCases=24,f401ClockCases=60,f401HalCases=72,productionInputsUnchanged=production)))


if __name__ == '__main__':main()
