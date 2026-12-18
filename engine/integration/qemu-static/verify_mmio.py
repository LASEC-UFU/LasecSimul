#!/usr/bin/env python3
"""Verify the first owned MMIO path, not removal of the QEMU address space.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import re
import sys
from pathlib import Path
from verify_registry import verify_differential
ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'engine/tools'))
from compile_chip import compile_descriptor
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()


def verify(args):
    inventory = json.loads(args.inventory.read_text())
    manifest = json.loads((args.source / '.lqemu-owned-mmio.json').read_text())
    if inventory['inputs_newer_than_object'] or inventory['extra_objects_without_depfiles']:
        raise ValueError('stale or incomplete compiled input evidence')
    for name, digest in manifest['outputs'].items():
        section = 'includes' if name.startswith('include/') or name.endswith('.inc') else 'sources'
        if inventory[section][name]['sha256'] != digest or sha(args.source / name) != digest:
            raise ValueError(f'compiled source mismatch: {name}')
    for name, digest in manifest['sources'].items():
        if sha(ROOT / name) != digest: raise ValueError(f'staging input changed: {name}')
    if args.descriptor:
        image, descriptor_rows = compile_descriptor(ROOT / 'engine/chips/stm32f405.xml')
        embedded = (args.source / 'accel/tcg/lqemu-chip-image.inc').read_text()
        payload = embedded.split('{', 1)[1].split('}', 1)[0]
        if bytes(int(x) for x in payload.replace('\n', '').split(',') if x.strip()) != image:
            raise ValueError('embedded descriptor differs from current XML compilation')
    differential = json.loads(args.differential.read_text())
    dll = verify_differential(differential, args.dll)
    core = sha(args.core)
    firmware = sha(args.firmware)
    if args.bitband:
        if not args.bitband_reference: raise ValueError('bitband verification requires preserved-reference firmware campaign')
        reference = json.loads(args.bitband_reference.read_text())
        if not reference['passed'] or reference['rounds'] < 6 or len(reference['runs']) != reference['rounds']:
            raise ValueError('bitband reference firmware coverage incomplete')
        if reference['binary']['dllSha256'] != differential['binaries']['a']['dllSha256'] or reference['coreSha256'] != core or reference['firmwareSha256'] != firmware:
            raise ValueError('bitband reference artifact mismatch')
        if any(not check['passed'] for check in reference['checks']): raise ValueError('bitband reference condition failed')
        for run in reference['runs']:
            if run.get('bitbandLine') != '[BITBAND] errors=0 word=aaaaaaaa smc=1':
                raise ValueError('reference bitband semantics mismatch')
            if 'owned SRAM bitband reads=' in run['stoppedLogs'] and not re.search(r'owned SRAM bitband reads=32 writes=35(?:\r?\n|$)', run['stoppedLogs']):
                raise ValueError('reference owned bitband counts mismatch')
    for path, generic in ((args.lifecycle, False), (args.generic, True)):
        report = json.loads(path.read_text())
        if not report['passed'] or report['rounds'] < 6 or len(report['runs']) != report['rounds']:
            raise ValueError('owned MMIO reload campaign incomplete')
        if not report['owned'] or report['generic'] != generic or any(not c['passed'] for c in report['checks']):
            raise ValueError('owned MMIO mode/conditions failed')
        if args.descriptor and (not report.get('descriptorRequired') or any('descriptor=stm32f405rg' not in run['stoppedLogs'] for run in report['runs'])):
            raise ValueError('runtime descriptor selection evidence missing')
        if args.descriptor and image[:8] == b'LQCHIP2\0' and any('descriptor_format=2' not in run['stoppedLogs'] for run in report['runs']):
            raise ValueError('runtime format-2 descriptor evidence missing')
        if args.storage:
            if not report.get('storageRequired'): raise ValueError('storage campaign did not require owned backing')
            for run in report['runs']:
                for name, base, size in (('flash', '08000000', 1048576), ('boot', '00000000', 1048576), ('sram', '20000000', 131072),
                                         ('ccm', '10000000', 65536), ('system', '1fff0000', 32768), ('options', '1fffc000', 4096)):
                    if f'storage=owned region={name} base=0x{base} bytes={size}' not in run['stoppedLogs']:
                        raise ValueError(f'owned backing evidence missing: {name}')
                if 'storage alias=boot target=flash' not in run['stoppedLogs']:
                    raise ValueError('descriptor alias target evidence missing')
                if 'owned storage retained: RAMBlock/device teardown pending' not in run['stoppedLogs']:
                    raise ValueError('storage retention scope missing')
        if args.shared_bus and (not report.get('sharedBusRequired') or any('owned physical bus shared: storage and DBGMCU' not in run['stoppedLogs'] for run in report['runs'])):
            raise ValueError('shared physical bus evidence missing')
        if args.owned_tlb:
            if not args.descriptor: raise ValueError('owned TLB verification requires descriptor provenance')
            expected_regions = sum(1 << index for index, row in enumerate(descriptor_rows['memory']) if row[1] in (0x08000000, 0x20000000))
            if not report.get('ownedTlbRequired'): raise ValueError('owned TLB was not required by the campaign')
            for run in report['runs']:
                fills = re.search(r'owned TLB fills=(\d+) regions=0x([0-9a-f]+)', run['stoppedLogs'])
                if not fills or int(fills[1]) <= 0 or int(fills[2], 16) & expected_regions != expected_regions:
                    raise ValueError('owned TLB fill evidence lacks flash/SRAM')
                if 'tlb=owned physical backing; RAMBlock metadata retained' not in run['stoppedLogs']:
                    raise ValueError('owned TLB scope missing')
        if args.bitband:
            if not report.get('bitbandRequired'): raise ValueError('bitband campaign did not require owned accesses')
            for run in report['runs']:
                if run.get('bitbandLine') != '[BITBAND] errors=0 word=aaaaaaaa smc=1': raise ValueError('bitband firmware semantics failed')
                if not re.search(r'owned SRAM bitband reads=32 writes=35(?:\r?\n|$)', run['stoppedLogs']):
                    raise ValueError('owned SRAM bitband traffic evidence missing')
        if report['binary']['dllSha256'] != dll or report['coreSha256'] != core or report['firmwareSha256'] != firmware:
            raise ValueError('MMIO campaign tested different artifacts')
        for run in report['runs']:
            if run['line'] != '[MMIO] word_errors=0 read_lane_errors=0 lane_errors=0 id=10076413':
                raise ValueError('MMIO firmware semantics failed')
            counts = re.search(r'owned MMIO released cpu_reads=(\d+) cpu_writes=(\d+) last_cycle=(\d+)', run['stoppedLogs'])
            if not counts or int(counts[1]) != 903 or int(counts[2]) != 137 or int(counts[3]) <= 0:
                raise ValueError('real CPU traffic or owned map release missing')
    return {'scope': manifest['scope'], 'activation': manifest['activation'],
            'descriptor_format_verified': int.from_bytes(image[8:12], 'little') if args.descriptor else None,
            'shared_physical_bus_verified': args.shared_bus,
            'owned_tlb_backing_verified': args.owned_tlb,
            'owned_sram_bitband_verified': args.bitband,
            'storage_scope': 'descriptor-derived six-region physical map; backing retained; QEMU RAMBlocks/TLB remain' if args.storage else None,
            'dll_sha256': dll, 'core_sha256': core, 'firmware_sha256': firmware,
            'differential_runs': len(differential['runs']), 'fast_and_generic_reload_campaigns_passed': True,
            'unresolved_inventory_objects': inventory['unresolved_objects'],
            'evidence': {str(p): sha(p) for p in [args.inventory, args.differential, args.lifecycle, args.generic,
                                                *([args.bitband_reference] if args.bitband else [])]}}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('inventory', 'source', 'dll', 'core', 'firmware', 'differential', 'lifecycle', 'generic', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--descriptor', action='store_true')
    parser.add_argument('--storage', action='store_true')
    parser.add_argument('--shared-bus', action='store_true')
    parser.add_argument('--owned-tlb', action='store_true')
    parser.add_argument('--bitband', action='store_true')
    parser.add_argument('--bitband-reference', type=Path)
    args = parser.parse_args()
    try: result = verify(args)
    except (ValueError, KeyError, OSError) as error: parser.exit(1, f'MMIO evidence rejected: {error}\n')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('owned descriptor storage/MMIO verified; QEMU address-space infrastructure remains' if args.storage
          else 'owned DBGMCU MMIO path verified; old address space remains')
