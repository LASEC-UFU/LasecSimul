"""Exclude unused CXL/eBPF/SMBIOS platform dependencies from the MCU build.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    outputs['hw/cxl/meson.build'] = b'# CXL hosts are excluded from the MCU library.\n'
    outputs['ebpf/meson.build'] = b'# eBPF is excluded from the MCU library.\n'
    outputs['hw/smbios/meson.build'] = b'# SMBIOS is excluded from the MCU library.\n'
    meson=read('hw/mem/meson.build')
    outputs['hw/mem/meson.build']=once(meson,"system_ss.add(when: 'CONFIG_CXL_MEM_DEVICE', if_false: files('cxl_type3_stubs.c'))", "system_ss.add(files('lqemu-no-cxl.c'))").encode()
    own=Path(__file__).with_name('no-cxl.c')
    outputs['hw/mem/lqemu-no-cxl.c']=own.read_bytes(); inputs.append(own)
    machine=read('hw/core/machine.c')
    machine=once(machine,'#include "migration/global_state.h"','#include "migration/global_state.h"\n#include "migration/vmstate.h"')
    for header in ('hw/pci/pci_bridge.h','hw/virtio/virtio-pci.h','hw/virtio/virtio-net.h','hw/virtio/virtio-iommu.h'):
        machine=once(machine,'#include "'+header+'"','')
    # QOM type strings are compatibility identifiers. The tables do not need
    # the register layouts, device bodies or host transport header graph.
    for name,value in {'TYPE_PCI_BRIDGE':'base-pci-bridge','TYPE_PCI_DEVICE':'pci-device',
                       'TYPE_VIRTIO_IOMMU_PCI':'virtio-iommu-pci','TYPE_VIRTIO_NET':'virtio-net-device',
                       'TYPE_VIRTIO_PCI':'virtio-pci','TYPE_VIRTIO_DEVICE':'virtio-device'}.items():
        import re
        machine=re.sub(r'\b'+name+r'\b','"'+value+'"',machine)
    outputs['hw/core/machine.c']=machine.encode()
    vl=read('system/vl.c')
    for header in ('hw/i386/x86.h','hw/i386/pc.h','hw/firmware/smbios.h'):
        vl=once(vl,'#include "'+header+'"','')
    vl=once(vl,'#include "hw/loader.h"','#include "hw/loader.h"\n#include "hw/boards.h"')
    a=vl.index('            case QEMU_OPTION_smbios:')
    b=vl.index('            case QEMU_OPTION_fwcfg:',a)
    vl=vl[:a]+'''            case QEMU_OPTION_smbios:
                error_report("SMBIOS is unavailable in the LQEMU MCU library profile");
                exit(1);
'''+vl[b:]
    outputs['system/vl.c']=vl.encode()
    vhost=read('hw/net/vhost_net-stub.c')
    outputs['hw/net/vhost_net-stub.c']=once(vhost,'#include "hw/virtio/virtio-net.h"','').encode()
    inputs.append(Path(__file__).resolve())
    return ['hw/cxl/cxl-host-stubs.c','hw/mem/cxl_type3_stubs.c','ebpf/ebpf_rss-stub.c','hw/smbios/smbios-stub.c']
