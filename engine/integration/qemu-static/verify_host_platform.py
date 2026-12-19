"""Check opaque host types, actual Xen preprocessing and the old memory oracle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
from stage_mcu_profile import sha


def macro_evidence(build, source):
    entries=json.loads((build/'compile_commands.json').read_text())
    entry=next(e for e in entries if e['file'].replace('\\','/').endswith('/system/physmem.c'))
    if (Path(entry['directory'])/entry['file']).resolve()!=(source/'system/physmem.c').resolve():
        raise ValueError('physical backend preprocessing selects another source')
    original=entry.get('arguments') or shlex.split(entry['command'])
    command=[];i=0
    while i<len(original):
        token=original[i]
        if token in ('-o','-MF','-MQ','-MT'):i+=2;continue
        if token not in ('-c','-MD','-MMD','-MP'):command.append(token)
        i+=1
    result=subprocess.run([*command,'-E','-dM'],cwd=entry['directory'],capture_output=True,text=True,check=True)
    macros=set(re.findall(r'^#define\s+(\w+)',result.stdout,re.M))
    if 'CONFIG_XEN_IS_POSSIBLE' in macros or 'XEN_MAPCACHE_H' in macros:
        raise ValueError('MCU physical backend still compiles Xen mapcache')
    if 'SYSEMU_XEN_H' not in macros:raise ValueError('physical backend did not establish Xen configuration')
    stable='\n'.join(line for line in result.stdout.splitlines() if not re.match(r'#define __(?:DATE|TIME|TIMESTAMP)__\s',line))
    return {'physicalBackendCompileCommandSha256':sha(json.dumps(original).encode()),
            'physicalBackendMacrosSha256':sha(stable.encode()),'xenPossibleInPhysicalBackend':False,
            'xenMapcacheHeaderPreprocessed':False}


def verify(args,inventory,identity):
    if not all((args.host_platform_reference_dir,args.host_platform_reference_acceptance,args.host_platform_reference_contracts)):
        raise ValueError('host platform baseline incomplete')
    directory=args.host_platform_reference_dir
    accepted=json.loads(args.host_platform_reference_acceptance.read_text())
    old_inventory_bytes=(directory/'inventory.json').read_bytes()
    if not accepted['passed'] or sha(old_inventory_bytes)!=accepted['inventorySha256']:
        raise ValueError('host platform baseline inventory differs')
    old_inventory=json.loads(old_inventory_bytes)
    for name,key in [('qemu-system-arm.exe','exeSha256'),('lqemu-arm.dll','dllSha256')]:
        if sha((directory/name).read_bytes())!=accepted[key]:raise ValueError('host baseline binary changed')
    for name in ('include/sysemu/host_iommu_device.h','include/sysemu/xen-mapcache.h'):
        if name not in old_inventory['includes'] or name in inventory['includes']:raise ValueError('host header exclusion not proven')
    for name,section in [('system/physmem.c','sources'),('include/hw/pci/pci.h','includes')]:
        before=(directory/name).read_bytes()
        current=(args.source/name).read_bytes()
        if sha(before)!=old_inventory[section][name]['sha256'] or sha(current)!=inventory[section][name]['sha256']:
            raise ValueError('host input bytes differ from measured producers')
        # Keep the existing license preamble; this is projection, not relicensing.
        if before.split(b'#include',1)[0].replace(b'\r\n',b'\n')!=current.split(b'#include',1)[0].replace(b'\r\n',b'\n'):
            raise ValueError('retained host source/header preamble changed')
    pci=(args.source/'include/hw/pci/pci.h').read_text()
    if 'typedef struct HostIOMMUDevice HostIOMMUDevice;' not in pci:raise ValueError('opaque host attachment type absent')
    before=json.loads(args.host_platform_reference_contracts.read_text())
    current=json.loads(args.host_platform_contracts.read_text())
    if sha(args.host_platform_reference_contracts.read_bytes())!=accepted['physicalTopologyContractsSha256']:
        raise ValueError('old whole-memory contracts not bound to accepted producer')
    fixture=Path(__file__).with_name('memory-topology-test.c')
    for report in (before,current):
        if (not report['passed'] or report['returncode'] or report['checks']!=175862 or report['snapshots']!=76 or
            report['digest']!='b1138635a3d32dad' or report['fixtureSha256']!=sha(fixture.read_bytes())):
            raise ValueError('host memory contract coverage/source changed')
    if before['dllSha256']!=accepted['dllSha256'] or current['dllSha256']!=identity['dllSha256']:
        raise ValueError('host memory contracts belong to another producer')
    executable=directory/'lqemu-memory-topology-test.exe'
    if sha(executable.read_bytes())!=before['executableSha256']:raise ValueError('old whole-memory oracle changed')
    run=subprocess.run([str(executable),'-M','stm32f405-simul','-S','-nodefaults','-display','none','-monitor','none','-serial','null'],
                       cwd=directory,env=dict(os.environ,LQEMU_TEST_UPSTREAM_MEMORY='0'),capture_output=True,text=True,timeout=60)
    output=run.stdout+run.stderr
    marker=re.search(r'memory topology contracts: (\d+) checks (\d+) snapshots digest=([0-9a-f]+)',output)
    if run.returncode or not marker or (int(marker[1]),int(marker[2]),marker[3])!=(175862,76,'b1138635a3d32dad'):
        raise ValueError('old physical backend no longer reproduces memory oracle')
    return {**macro_evidence(args.exe.parent,args.source),'hostIommuLayoutExcluded':True,'xenMapcacheHeaderExcluded':True,
            'oldWholeMemoryOracleReplayed':True,'hostPlatformContractsSha256':sha(args.host_platform_contracts.read_bytes()),
            'hostPlatformReferenceContractsSha256':sha(args.host_platform_reference_contracts.read_bytes())}
