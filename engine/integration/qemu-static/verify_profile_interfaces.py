"""Bind serializer/padding contracts to both producers and compiled provenance.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
import os
from pathlib import Path
import re
import subprocess
from stage_mcu_profile import ROOT, sha


def padding(source):
    found = re.findall(rb'^bool eth_pad_short_frame\([^\n]+\n.*?^}\n', source,
                       re.M | re.S)
    if len(found) != 1:
        raise ValueError('padding implementation not unique')
    return found[0]


def verify(args, inventory, identity):
    if not all((args.profile_interface_reference_contracts,
                args.profile_interface_reference_dir,
                args.profile_interface_reference_acceptance)):
        raise ValueError('interface baseline incomplete')
    directory = args.profile_interface_reference_dir
    accepted = json.loads(args.profile_interface_reference_acceptance.read_text())
    raw_inventory = (directory/'inventory.json').read_bytes()
    if not accepted['passed'] or sha(raw_inventory) != accepted['inventorySha256']:
        raise ValueError('interface baseline inventory changed')
    old_inventory = json.loads(raw_inventory)
    before = json.loads(args.profile_interface_reference_contracts.read_text())
    current = json.loads(args.profile_interface_contracts.read_text())
    fixture = Path(__file__).with_name('profile-interfaces-test.c')
    for report, producer in ((before, accepted), (current, identity)):
        if (not report['passed'] or report['returncode'] or report['checks'] != 2138451 or
            report['digest'] != '8f59c7697730bd93' or
            report['fixtureSha256'] != sha(fixture.read_bytes())):
            raise ValueError('interface contract/source coverage changed')
        if any(report[key] != producer[key] for key in ('dllSha256', 'exeSha256')):
            raise ValueError('interface contracts select another producer')
    for name, key in [('lqemu-arm.dll', 'dllSha256'), ('qemu-system-arm.exe', 'exeSha256'),
                      ('lqemu-profile-interfaces-test.exe', 'executableSha256')]:
        if sha((directory/name).read_bytes()) != before[key]:
            raise ValueError('preserved interface producer changed: '+name)
    if before['eeprom'] != 'registered-unused' or current['eeprom'] != 'absent':
        raise ValueError('unused EEPROM exclusion not proven')
    if before['layout'] == current['layout'] or set(before['layout']) != set(current['layout']):
        raise ValueError('private callback representation not independently measured')
    header = 'include/migration/register.h'
    old_header = (directory/header).read_bytes()
    if sha(old_header) != old_inventory['includes'][header]['sha256'] or sha(old_header) != before['registrationHeaderSha256']:
        raise ValueError('original callback header not bound to producer')
    own = inventory['includes'][header]
    if (own['spdx'] != ['GPL-3.0-or-later'] or own['historical_contributions_clause'] or
        own['object_count'] != 2 or own['sha256'] != current['registrationHeaderSha256'] or
        own['sha256'] != sha((ROOT/'engine/integration/qemu-static'/header).read_bytes())):
        raise ValueError('serializer callbacks not compiled from own private header')
    deps = (args.exe.parent/'deps.txt').read_text()
    consumers = set()
    for block in re.split(r'\n\n', deps):
        if str(args.source/header).replace('\\', '/') in block.replace('\\', '/'):
            consumers.add(block.split(': #deps', 1)[0].strip())
    expected = {obj for name in ('migration/savevm.c', 'net/slirp.c')
                for obj in inventory['sources'][name]['objects']}
    if consumers != expected:
        raise ValueError('serializer consumer recompilation coverage differs')
    for name in ('net/checksum.c', 'hw/nvram/eeprom_at24c.c'):
        if name not in old_inventory['sources'] or name in inventory['sources']:
            raise ValueError('unused source exclusion not proven: '+name)
    for name in ('include/net/checksum.h', 'include/hw/nvram/eeprom_at24c.h'):
        if name not in old_inventory['includes'] or name in inventory['includes']:
            raise ValueError('unused header still compiled: '+name)
    old_eth = (directory/'net/eth.c').read_bytes().replace(b'\r\n', b'\n')
    eth = (args.source/'net/eth.c').read_bytes().replace(b'\r\n', b'\n')
    if sha((directory/'net/eth.c').read_bytes()) != old_inventory['sources']['net/eth.c']['sha256']:
        raise ValueError('original Ethernet source not bound to producer')
    if (padding(old_eth) != padding(eth) or
        old_eth.split(b'#include', 1)[0] != eth.split(b'#include', 1)[0]):
        raise ValueError('retained Ethernet function/notice changed')
    removed = {'eth_calc_ip4_pseudo_hdr_csum', 'eth_calc_ip6_pseudo_hdr_csum',
        'eth_fix_ip4_checksum', 'eth_get_gso_type', 'eth_get_l3_proto', 'eth_get_protocols',
        'eth_parse_ipv6_hdr', 'eth_setup_vlan_headers', 'eth_strip_vlan', 'eth_strip_vlan_ex',
        'net_checksum_add_cont', 'net_checksum_add_iov', 'net_checksum_calculate',
        'net_checksum_finish', 'net_checksum_tcpudp', 'at24c_eeprom_init', 'at24c_eeprom_init_rom'}
    def symbols(path):
        run = subprocess.run(['nm', '--defined-only', str(path)], capture_output=True, text=True, check=True)
        return {line.split()[-1] for line in run.stdout.splitlines() if line.split()}
    if not removed <= symbols(directory/'lqemu-arm.dll'):
        raise ValueError('interface baseline symbols incomplete')
    for path in (args.dll, args.exe):
        found = symbols(path)
        if found & removed or not {'eth_pad_short_frame', 'register_savevm_live', 'unregister_savevm'} <= found:
            raise ValueError('retained/removed interface symbols differ')
    run = subprocess.run([str(directory/'lqemu-profile-interfaces-test.exe'), '-M', 'stm32f405-simul',
        '-S', '-nodefaults', '-display', 'none', '-monitor', 'none', '-serial', 'null'],
        cwd=directory, env=dict(os.environ, LQEMU_INTERFACE_EEPROM='1'), capture_output=True, text=True, timeout=60)
    marker = re.search(r'profile interfaces: checks=(\d+) digest=([0-9a-f]+) padding=8256 callbacks=17 eeprom=registered-unused', run.stdout+run.stderr)
    layout = re.search(r'profile interface layout: (\{[^\n]+\})', run.stdout+run.stderr)
    if (run.returncode or not marker or not layout or int(marker[1]) != before['checks'] or
        marker[2] != before['digest'] or json.loads(layout[1]) != before['layout']):
        raise ValueError('preserved interface oracle no longer reproduces baseline')
    cli = subprocess.run([str(args.exe), '-M', 'stm32f405-simul', '-S', '-nodefaults',
        '-display', 'none', '-monitor', 'none', '-serial', 'null', '-device', 'at24c-eeprom'],
        capture_output=True, text=True, timeout=10)
    if cli.returncode == 0 or "'at24c-eeprom' is not a valid device model name" not in cli.stderr:
        raise ValueError('excluded EEPROM still accepted at startup')
    return {'privateSerializerInterfaceIndependent': True, 'serializerHeaderConsumers': sorted(expected),
        'unusedAt24cExcluded': True, 'unusedPacketHelpersExcluded': len(removed),
        'at24cStartupRejection': {'returncode': cli.returncode, 'stderr': cli.stderr},
        'originalEthernetPaddingPreserved': True, 'interfaceReferenceOracleReplayed': True,
        'profileInterfaceContractsSha256': sha(args.profile_interface_contracts.read_bytes()),
        'profileInterfaceReferenceContractsSha256': sha(args.profile_interface_reference_contracts.read_bytes()),
        'profileInterfaceReferenceAcceptanceSha256': sha(args.profile_interface_reference_acceptance.read_bytes())}
