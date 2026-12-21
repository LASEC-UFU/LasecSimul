#!/usr/bin/env python3
"""Bind complete timer producer build, staged sources and real firmware evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import hashlib
import json
from pathlib import Path
import zipfile

ROOT=Path(__file__).resolve().parents[3]
RESULTS=Path(__file__).with_name('results')
PREFIX='2026-12-21-arm-core-ptimer-producer-'

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    load=lambda name:json.loads((RESULTS/(PREFIX+name+'.json')).read_text())
    build=load('sixth');runtime=load('runtime-third');stage=load('third-stage');inventory=load('inventory-second')
    assert build['passed'] and build['sourceUnchanged'] and build['baseUnchanged']
    assert stage['passed'] and stage['idempotent'] and stage['wholePlanUnchangedOnRefusal']
    assert runtime['passed'] and len(runtime['runs'])==4
    folder=Path(build['producer']);source=Path(build['source'])
    assert sha(folder/'qemu-system-arm.exe')==build['exeSha256']
    assert sha(folder/'lqemu-arm.dll')==build['dllSha256']
    assert runtime['producers']['candidate']=={'exe':build['exeSha256'],'dll':build['dllSha256']}
    assert runtime['producers']['reference']=={'exe':build['baseIdentity']['qemu-system-arm.exe'],
        'dll':build['baseIdentity']['lqemu-arm.dll']}
    frozen=RESULTS/(PREFIX+'third-source.json')
    assert sha(frozen)==build['sourceManifestSha256']
    for name,digest in json.loads(frozen.read_text()).items():
        assert sha(source/name)==digest,name
    for name,digest in stage['marker']['outputs'].items():assert sha(source/name)==digest
    assert sha(source/'hw/core/ptimer.c')==sha(ROOT/'engine/cpu/tcg/ptimer_owned.c')
    assert sha(source/'include/hw/ptimer.h')==sha(ROOT/'engine/cpu/tcg/ptimer_owned.h')
    for filename,digest in build['logs'].items():assert sha(Path(filename))==digest
    assert sha(folder/'ptimer-dll.map')==build['linkMapSha256']
    assert not inventory['unresolved_objects'] and not inventory['inputs_newer_than_object']
    assert not inventory['extra_objects_without_depfiles']
    assert inventory['sources']['hw/core/ptimer.c']['sha256']==sha(source/'hw/core/ptimer.c')
    assert inventory['includes']['include/hw/ptimer.h']['sha256']==sha(source/'include/hw/ptimer.h')
    archive=Path(runtime['sourceSnapshot']);assert sha(archive)==runtime['sourceSnapshotSha256']
    with zipfile.ZipFile(archive) as z:
        digests={hashlib.sha256(z.read(n)).hexdigest() for n in z.namelist()}
    assert set(runtime['sourceBindings'].values())<=digests
    for clock in ('legacy','rational'):
        rows=[r for r in runtime['runs'] if r['clock']==clock]
        assert len(rows)==2 and {r['producer'] for r in rows}=={'reference','candidate'}
        assert rows[0]['result']['lines']==rows[1]['result']['lines']
        assert len(rows[0]['result']['lines'])==8
    resource=load('resource')
    assert resource['passed'] and resource['source']=='version.rc'
    object_build=Path(build['build'])
    assert sha(object_build/'deps.txt')==resource['ninjaDepsSha256']
    assert sha(object_build/'version-resource-observed.d')==resource['serializedDepfileSha256']
    assert inventory['sources']['version.rc']['objects']==['version.rc_version.o']
    names=('sixth','runtime-third','third-stage','third-source','inventory-second','resource')
    result=dict(passed=True,fullProducerBuilt=True,realSysTickCasesPerClock=8,clockModes=2,
        sourceFiles=len(json.loads(frozen.read_text())),inventoryObjects=inventory['linked_objects'],
        reports={name:sha(RESULTS/(PREFIX+name+'.json')) for name in names},
        analyzerSha256=sha(Path(__file__)),
        scope='Experimental complete ARM MCU producer with owned timer and Windows trace path adapters; exact real SysTick/DWT firmware comparison in Core fiber mode. Not production promotion, all-device equivalence, general migration, speed acceptance or license clearance.')
    (RESULTS/(PREFIX+'campaign.json')).write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: complete producer, measured provenance, SysTick/DWT firmware in two clocks')

if __name__=='__main__':
    main()
