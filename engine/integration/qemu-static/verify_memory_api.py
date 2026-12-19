"""Provenance, measured ABI and replayed pre-replacement memory-header oracle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import re
import subprocess
from stage_mcu_profile import ROOT, sha

def file_sha(path):
    return sha(path.read_bytes())

def verify(source, inventory, manifest, identity, current_path, reference_path,
           reference_acceptance_path, reference_dir):
    current = json.loads(current_path.read_text())
    before = json.loads(reference_path.read_text())
    acceptance = json.loads(reference_acceptance_path.read_text())
    for report in (current, before):
        if (not report['passed'] or report['returncode'] != 0 or report['checks'] != 853 or
            report['digest'] != '875b1312ae3e3db3' or len(report['layout']) != 170 or
            report['fixtureSha256'] != file_sha(Path(__file__).with_name('memory-header-test.c'))):
            raise ValueError('memory API fixture incomplete or source changed')
    if current['layout'] != before['layout']:
        raise ValueError('public memory record layout differs from measured producer')
    if current['dllSha256'] != identity['dllSha256'] or current['exeSha256'] != identity['exeSha256']:
        raise ValueError('memory API contracts belong to different binaries')
    if (not acceptance['passed'] or before['dllSha256'] != acceptance['dllSha256'] or
        before['exeSha256'] != acceptance['exeSha256'] or before['dllSha256'] == identity['dllSha256']):
        raise ValueError('memory API reference does not match previously accepted producer')
    if before['headers']['include/exec/memory.h'] != acceptance['retainedMemoryHeaderDependencies']['include/exec/memory.h']:
        raise ValueError('reference public header differs from accepted producer')
    for name, key in [('lqemu-arm.dll','dllSha256'), ('qemu-system-arm.exe','exeSha256'),
                      ('lqemu-memory-header-test.exe','executableSha256')]:
        if file_sha(reference_dir/name) != before[key]:
            raise ValueError('pre-change reference artifact differs: '+name)
    for name in ('memory.h','address-spaces.h'):
        if file_sha(reference_dir/'include/exec'/name) != before['headers']['include/exec/'+name]:
            raise ValueError('preserved reference header differs: '+name)
    owned = {}
    excluded_consumers = [name for name in ('target/arm/tcg/neon_helper.c', 'target/arm/tcg/translate-neon.c')
                          if name in manifest['removed_sources'] and name not in inventory['sources']]
    if len(excluded_consumers) not in (0, 2):
        raise ValueError('incomplete NEON memory-header consumer projection')
    excluded_cxl = ('hw/cxl/cxl-host-stubs.c' in manifest['removed_sources'] and
                    'hw/cxl/cxl-host-stubs.c' not in inventory['sources'])
    if excluded_cxl: excluded_consumers.append('hw/cxl/cxl-host-stubs.c')
    pci_consumers = ['ui/util.c', 'hw/pci/pci-stub.c', 'hw/virtio/virtio-md-stubs.c', 'hw/virtio/vhost-stub.c']
    excluded_pci = [name for name in pci_consumers if name in manifest['removed_sources'] and name not in inventory['sources']]
    if len(excluded_pci) not in (0, 4): raise ValueError('incomplete PCI memory-header projection')
    excluded_consumers.extend(excluded_pci)
    service_sources = ['system/balloon.c','backends/cryptodev.c','backends/cryptodev-builtin.c','stats/stats-qmp-cmds.c']
    excluded_services = [name for name in service_sources if name in manifest['removed_sources'] and name not in inventory['sources']]
    if len(excluded_services) not in (0, 4): raise ValueError('incomplete VM service projection')
    if excluded_services: excluded_consumers.append('backends/cryptodev.c')
    from verify_host_audio import REMOVED as host_audio_sources
    excluded_host_audio = [name for name in host_audio_sources
                           if name in manifest['removed_sources'] and name not in inventory['sources']]
    if len(excluded_host_audio) not in (0, len(host_audio_sources)):
        raise ValueError('incomplete host-audio memory-header projection')
    # The preserved dependency records show soundhw.c as the sole consumer
    # among these removed roots, for both memory.h and address-spaces.h.
    # The mandatory host-audio gate separately binds the exact source/header
    # delta and unchanged retained-input hashes to the accepted baseline.
    if excluded_host_audio:
        excluded_consumers.append('hw/audio/soundhw.c')
    if excluded_pci and 'include/hw/pci/msi.h' in inventory['includes']:
        raise ValueError('KVM still includes the excluded MSI device graph')
    for name in ('memory.h','lqemu-memory-types.h','lqemu-memory-api.h','lqemu-memory-inline.h','address-spaces.h'):
        installed = 'include/exec/'+name
        project = 'engine/integration/qemu-static/'+installed
        expected = file_sha(ROOT/project)
        item = inventory['includes'][installed]
        expected_objects = 32 - int(excluded_cxl) - len(excluded_pci) - int(bool(excluded_host_audio)) if name == 'address-spaces.h' else 137 - len(excluded_consumers)
        if (item['sha256'] != expected or file_sha(source/installed) != expected or
            manifest['sources'].get(project) != expected or item['spdx'] != ['GPL-3.0-or-later'] or
            item['historical_contributions_clause'] or item['object_count'] != expected_objects):
            raise ValueError('memory interface not compiled from owned source: '+name)
        owned[installed] = {'sha256': expected, 'objects': item['object_count']}
    for name, digest in current['headers'].items():
        if inventory['includes'][name]['sha256'] != digest:
            raise ValueError('memory API fixture header differs from current runtime: '+name)
    retained = ['include/exec/memory-internal.h', 'include/exec/memory_ldst.h.inc',
                'include/exec/memory_ldst_phys.h.inc', 'include/exec/memory_ldst_cached.h.inc']
    if any(current['headers'][name] != before['headers'][name] for name in retained):
        raise ValueError('retained helpers changed during public-header comparison')
    replay = subprocess.run([str(reference_dir/'lqemu-memory-header-test.exe'), '-M', 'stm32f405-simul',
        '-S','-nodefaults','-display','none','-monitor','none','-serial','null'],
        cwd=reference_dir, capture_output=True, text=True, timeout=60)
    output = replay.stdout+replay.stderr
    result = re.search(r'memory header contracts: (\d+) checks digest=([0-9a-f]{16})',output)
    layout = re.search(r'memory header layout: (\{[^\n]+\})',output)
    if (replay.returncode or not result or not layout or int(result[1]) != before['checks'] or
        result[2] != before['digest'] or json.loads(layout[1]) != before['layout']):
        raise ValueError('preserved memory-header producer no longer reproduces its contracts')
    return {'memoryPublicInterfaceIndependent': True, 'physicalRootDeclarationsIndependent': True,
        'memoryApiContractsSha256': file_sha(current_path), 'memoryApiReferenceSha256': file_sha(reference_path),
        'memoryApiReferenceAcceptanceSha256': file_sha(reference_acceptance_path),
        'memoryApiReferenceReplayed': True, 'memoryApiLayoutEntriesCompared': 170,
        'memoryOwnedHeaders': owned, 'memoryRetainedHelperDependencies': retained,
        'memoryRemovedHeaderConsumerSources': excluded_consumers,
        'memoryBackendAndTemplateApprovalPending': True}
