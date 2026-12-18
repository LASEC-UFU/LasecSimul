"""Prune unreferenced PCI/virtio frontiers and their device layout headers.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    outputs['hw/pci/meson.build']=b"system_ss.add(files('lqemu-no-pci.c'))\n"
    own=Path(__file__).with_name('no-pci.c')
    outputs['hw/pci/lqemu-no-pci.c']=own.read_bytes()
    inputs.append(own)
    ui=read('ui/meson.build')
    outputs['ui/meson.build']=once(ui,"  'util.c',",'').encode()
    virtio=read('hw/virtio/meson.build')
    virtio=once(virtio,"system_ss.add(when: 'CONFIG_VIRTIO', if_false: files('vhost-stub.c'))",'# No vhost implementation in the MCU library.')
    virtio=once(virtio,"system_ss.add(when: 'CONFIG_VIRTIO_MD', if_false: files('virtio-md-stubs.c'))",'# No virtio memory device implementation in the MCU library.')
    outputs['hw/virtio/meson.build']=virtio.encode()
    kvm=read('accel/stubs/kvm-stub.c')
    kvm=once(kvm,'#include "hw/pci/msi.h"','')
    start=kvm.index('int kvm_irqchip_update_msi_route(')
    end=kvm.index('void kvm_irqchip_commit_routes(',start)
    outputs['accel/stubs/kvm-stub.c']=(kvm[:start]+kvm[end:]).encode()
    inputs.append(Path(__file__).resolve())
    return ['hw/pci/pci-stub.c','ui/util.c','hw/virtio/virtio-md-stubs.c','hw/virtio/vhost-stub.c']
