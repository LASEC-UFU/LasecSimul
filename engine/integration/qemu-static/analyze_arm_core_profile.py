"""Audit descriptor-driven native CPU construction, variation and lifecycle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import zipfile


def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prefix',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args();archive=Path(str(args.prefix)+'-source.zip')
    assert not args.output.exists() and not archive.exists(), 'never overwrite evidence'
    controls=('profile-clock','profile-irqs','profile-priority','profile-old','profile-early-graph')
    inputs={};counts={};normal=None
    for case in ('reference','variant',*controls):
        path=Path(str(args.prefix)+'-abi-'+case+'.json');data=json.loads(path.read_text())
        assert data['passed'] and data['chipConfig'] and data['profileReaderPrefix']=='lq_tcg_profile_chip_'
        assert [r['clock'] for r in data['runs']]==['legacy','rational']
        normal=normal or data
        for key in ('baseIdentity','baseObjectsSha256','inventorySha256'):assert data[key]==normal[key]
        for name,digest in data['sourceBindings'].items():
            if name in normal['sourceBindings']:assert digest==normal['sourceBindings'][name]
        dist=Path(data['linkCommand'][-1]).parent
        linkmap=dist/'core-test.map';assert sha(linkmap)==data['linkMapSha256']
        mapping=linkmap.read_text()
        assert re.search(r'\blq_chip_open\b',mapping) and re.search(r'\blq_tcg_profile_chip_open\b',mapping)
        image=(dist/'source-snapshot/chip-profile-v3.lqchip').read_bytes()
        assert image[:8]==b'LQCHIP3\0' and struct.unpack_from('<I',image,36)[0]==20
        cpu=struct.unpack_from('<I',image,40)[0]
        metadata=struct.unpack_from('<III',image,cpu+8)
        assert metadata==((16000000,96,4) if case=='reference' else (8000000,128,5))
        for run in data['runs']:
            assert run['passed'] and not run['timedOut']
            if case in controls:
                assert run['returncode']!=0 and run['expectedFault'] in run['output'];continue
            assert run['returncode']==0
            expected=10502 if run['clock']=='legacy' else 10496
            if case=='variant':expected=10306
            assert run['checks']==expected;counts.setdefault(case,{})[run['clock']]=expected
            assert all(run[k] for k in ('cpuFreed','graphFreed','backingFreed','runtimeFreed','mappingsFreed'))
            marker='format=3 hz='+('16000000 irqs=96 priority=4' if case=='reference' else '8000000 irqs=128 priority=5')+' board=0'
            assert marker in run['output']
            mmio=[int(n) for n in re.findall(r'ARM core MMIO: phase=\d+ write=\d+ cycle=\d+ ns=(\d+)',run['output'])]
            assert mmio==([250,312,875,937] if case=='reference' else [500,625,1625,1750])
            assert run['coreRestored']==(case=='reference')
            assert 'guest='+('16' if case=='reference' else '15')+' mmio=4 irq=1 reset=1 retained=0' in run['output']
        inputs[str(path)]=sha(path)
    standalone_path=Path(str(args.prefix)+'-standalone.json')
    standalone=json.loads(standalone_path.read_text())
    assert standalone['passed'] and standalone['tests']==10 and standalone['ownedCpuChecks']==30520 and standalone['cppLinkPassed']
    assert sha(Path(standalone['log']))==standalone['logSha256']
    assert Path(standalone['log']).read_text().count('Test Passed.')==10
    inputs[str(standalone_path)]=sha(standalone_path)
    history={};frozen={}
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as out:
        for path in sorted(args.prefix.parent.glob(args.prefix.name+'-*.json')):
            data=json.loads(path.read_text())
            if 'sourceBindings' not in data:continue
            history[str(path)]=dict(sha256=sha(path),passed=data['passed'])
            dist=Path(data['linkCommand'][-1]).parent
            for name,digest in data['sourceBindings'].items():
                source=dist/'source-snapshot'/Path(name).name;assert sha(source)==digest
                target=path.stem+'/'+source.name;out.write(source,target);frozen[target]=digest
        for name,digest in standalone['sourcesObservedAfterRun'].items():
            source=Path(name);assert sha(source)==digest
            target='standalone/'+source.name;out.write(source,target);frozen[target]=digest
        log=Path(standalone['log']);out.write(log,'standalone/LastTest.log')
    result=dict(passed=True,inputs=inputs,nativeChecks=counts,detectedControls=5,standaloneTests=10,
                ownedCpuChecks=30520,cppCLink=True,reference=dict(hz=16000000,externalIrqs=96,priorityBits=4),
                syntheticVariant=dict(hz=8000000,externalIrqs=128,priorityBits=5),
                referenceMmioNs=[250,312,875,937],variantMmioNs=[500,625,1625,1750],
                history=history,archive=str(archive),archiveSha256=sha(archive),frozenSources=frozen,
                analyzerSha256=sha(Path(__file__)),
                scope='Owned v3 descriptor CPU construction on the native private M4F, with strict model/architecture/clock/IRQ/priority preflight before graph writes. Reference profile plus Core-bound v3 restore and synthetic changed topology/rate with real Thumb/MMIO/IRQ/reset and full retirement. Standalone C/C++ descriptor tests pass; earlier native observations before the C++ linkage guard are preserved separately. The retained TLB-owned v2 reader remains untouched; only the new profile consumer binds the v3 reader namespace. No public LqCpuEngine factory/table, complete MCU/peripheral construction, second real MCU, rollback/restart, licensing reduction or global speed acceptance.')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    print('Descriptor-native campaign passed: two profiles, two clocks, five controls and ten standalone tests.')


if __name__=='__main__':main()
