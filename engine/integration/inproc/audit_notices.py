#!/usr/bin/env python3
"""Audit measured source/header bytes using the actual linked inventory.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
from license_notices import classify

sha = lambda data: hashlib.sha256(data).hexdigest()


def audit(inventory_path, source, build, acceptance_path, dll, exe):
    raw_inventory = inventory_path.read_bytes()
    inventory = json.loads(raw_inventory)
    acceptance = json.loads(acceptance_path.read_bytes())
    if (not acceptance['passed'] or acceptance['inventorySha256'] != sha(raw_inventory) or
        acceptance['dllSha256'] != sha(dll.read_bytes()) or acceptance['exeSha256'] != sha(exe.read_bytes())):
        raise ValueError('inventory/binaries differ from the accepted producer')
    if inventory['inputs_newer_than_object'] or inventory['extra_objects_without_depfiles']:
        raise ValueError('incomplete or stale build inventory')
    records = []
    for section in ('sources','includes'):
        for name,item in inventory[section].items():
            path = build/name.removeprefix('@build/') if name.startswith('@build/') else source/name
            if name.startswith('@external/'): raise ValueError('external path needs explicit resolution: '+name)
            raw = path.read_bytes()
            if sha(raw) != item['sha256']: raise ValueError('input changed after compilation: '+name)
            result = classify(raw[:12000].decode('utf-8',errors='replace'))
            if name.startswith('@build/') and result['attention'] == 'inheritance-review':
                result = {'license':'generated-no-explicit-notice','attention':'generated-review'}
            records.append({'section':section,'path':name,'sha256':item['sha256'],
                            'objects':len(item['objects']) if section == 'sources' else item['object_count'],**result})
    return {'passed':True,'scope':'notice classification of measured QEMU source/header inputs; not complete license or distribution approval',
            'inventorySha256':sha(raw_inventory),'acceptanceSha256':sha(acceptance_path.read_bytes()),
            'dllSha256':acceptance['dllSha256'],'exeSha256':acceptance['exeSha256'],
            'classifierSha256':sha(Path(__file__).with_name('license_notices.py').read_bytes()),
            'qemuLicenseSha256':sha((source/'LICENSE').read_bytes()),
            'unresolvedObjects':inventory['unresolved_objects'],
            'counts':{s:dict(sorted(Counter(r['license'] for r in records if r['section']==s).items())) for s in ('sources','includes')},
            'attention':dict(sorted(Counter(r['attention'] for r in records).items())), 'records':records}


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('inventory','source','build','acceptance','dll','exe','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    result=audit(args.inventory,args.source,args.build,args.acceptance,args.dll,args.exe)
    args.output.write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
    print(result['attention'])
    for row in result['records']:
        if row['attention'] in ('gpl2-only','historical-gpl2','review-expression'):
            print(row['section'],row['path'],row['license'],row['objects'])
