"""Require header/symbol pruning and actual unchanged empty PCI behavior.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import subprocess
from stage_mcu_profile import sha


def verify(args,inventory,identity):
    if not args.pci_reference_dir or not args.pci_reference_acceptance:raise ValueError('PCI baseline missing')
    baseline=json.loads(args.pci_reference_acceptance.read_text())
    if not baseline['passed']:raise ValueError('PCI baseline unaccepted')
    for name,key in [('qemu-system-arm.exe','exeSha256'),('lqemu-arm.dll','dllSha256')]:
        if sha((args.pci_reference_dir/name).read_bytes())!=baseline[key]:raise ValueError('PCI baseline changed')
    for name in ('ui/util.c','hw/pci/pci-stub.c','hw/virtio/virtio-md-stubs.c','hw/virtio/vhost-stub.c','hw/core/register.c'):
        if name in inventory['sources']:raise ValueError('unneeded device source linked: '+name)
    for name in ('include/hw/register.h','include/hw/pci/pci_device.h','include/hw/pci/msi.h','include/hw/pci/msix.h',
                 'include/hw/pci/pcie_doe.h','include/hw/virtio/virtio-bus.h',
                 'include/hw/virtio/vhost.h','include/hw/virtio/vhost-user.h','include/hw/virtio/virtio-md-pci.h','include/hw/virtio/virtio-pci.h'):
        if name in inventory['includes']:raise ValueError('device layout remains compiled: '+name)
    own=inventory['sources']['hw/pci/lqemu-no-pci.c']
    if own['spdx']!=['GPL-3.0-or-later'] or own['historical_contributions_clause'] or len(own['objects'])!=1:
        raise ValueError('unexpected empty PCI query provenance')
    def symbols(path):
        result=subprocess.run(['nm','--defined-only',str(path)],capture_output=True,text=True,check=True)
        return {line.split()[-1] for line in result.stdout.splitlines() if line.split()}
    removed={'qemu_console_fill_device_address','hmp_info_pci','hmp_pcie_aer_inject_error','msi_enabled','msi_get_message',
             'msi_is_masked','msi_nonbroken','msi_notify','msix_enabled','msix_get_message','msix_is_masked','pci_available',
             'pci_get_msi_message','pci_requester_id','virtio_md_pci_plug','virtio_md_pci_pre_plug','virtio_md_pci_unplug',
             'virtio_md_pci_unplug_request','vhost_get_free_memslots','vhost_get_max_memslots','vhost_toggle_device_iotlb',
             'vhost_user_cleanup','vhost_user_init','kvm_irqchip_update_msi_route'}
    if not removed<=symbols(args.pci_reference_dir/'lqemu-arm.dll'):raise ValueError('PCI baseline symbols missing')
    for path in (args.dll,args.exe):
        found=symbols(path)
        if found&removed or 'qmp_query_pci' not in found:raise ValueError('PCI symbol projection failed')
    report=json.loads(args.pci_contracts.read_text())
    if not report['passed'] or report['fixtureSha256']!=sha(Path(__file__).with_name('test_no_pci.py').read_bytes()):
        raise ValueError('PCI fixture failed or changed')
    if len(report['runs'])!=2 or {r['producer'] for r in report['runs']}!={'reference','candidate'}:raise ValueError('PCI producer coverage')
    for run in report['runs']:
        producer=baseline if run['producer']=='reference' else identity
        if any(run[k]!=producer[k] for k in ('exeSha256','dllSha256')):raise ValueError('PCI test identity differs')
        if len(run['requests'])!=21 or len(run['replies'])!=21:raise ValueError('PCI query coverage incomplete')
        empty=refused=0
        for request,reply in zip(run['requests'],run['replies']):
            if reply.get('id')!=request['id']:raise ValueError('PCI response mismatched')
            if request['execute']=='query-pci':
                empty+=1
                if reply.get('return')!=[]:raise ValueError('PCI topology changed')
            elif request['execute'].startswith('x-query-virtio'):
                refused+=1
                if 'Virtio is disabled' not in reply.get('error',{}).get('desc',''):raise ValueError('virtio rejection changed')
        if empty!=3 or refused!=15:raise ValueError('PCI/virtio queries incomplete')
    return {'unusedPciDeviceGraphExcluded':True,'registerLayoutHeaderExcluded':True,'pciPrivateSymbolsExcluded':len(removed),
            'emptyPciQueriesCompared':6,'virtioRejectionsCompared':30,'pciContractsSha256':sha(args.pci_contracts.read_bytes())}
