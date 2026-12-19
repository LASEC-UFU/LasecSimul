"""Keep opaque host attachment types and compile Xen paths only for Xen.
Retained source and header text keep their original license notices.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def guard_block(text, prefix):
    if text.count(prefix) != 1: raise ValueError('unexpected Xen block: '+prefix)
    start=text.index(prefix)
    opening=text.index('{',start)
    level=1
    end=opening+1
    while level and end<len(text):
        level+=(text[end]=='{')-(text[end]=='}')
        end+=1
    if level: raise ValueError('unclosed Xen block')
    return text[:start]+'#ifdef CONFIG_XEN_IS_POSSIBLE\n'+text[start:end]+'\n#endif'+text[end:]


def project(read, outputs, inputs):
    pci=read('include/hw/pci/pci.h')
    pci=once(pci,'#include "sysemu/host_iommu_device.h"','')
    pci=once(pci,'#include "hw/isa/isa.h"','#include "hw/isa/isa.h"\n\n/* Attachment handles need no host device layout. */\ntypedef struct HostIOMMUDevice HostIOMMUDevice;')
    outputs['include/hw/pci/pci.h']=pci.encode()
    memory=read('system/physmem.c')
    memory=once(memory,'#include "sysemu/xen-mapcache.h"','#ifdef CONFIG_XEN_IS_POSSIBLE\n#include "sysemu/xen-mapcache.h"\n#endif')
    branch='    } else if (xen_enabled()) {\n        xen_invalidate_map_cache_entry(block->host);\n'
    memory=once(memory,branch,'#ifdef CONFIG_XEN_IS_POSSIBLE\n'+branch+'#endif\n')
    for prefix in ('    if (xen_enabled() && block->host == NULL) {',
                   '    if (xen_enabled()) {\n        ram_addr_t ram_addr;',
                   '        if (xen_enabled()) {\n            xen_invalidate_map_cache_entry(buffer);',
                   '    if (xen_enabled()) {\n        xen_invalidate_map_cache_entry(cache->ptr);'):
        memory=guard_block(memory,prefix)
    for line in ('    hwaddr len = 0;\n','        len = *size;\n'):
        memory=once(memory,line,'#ifdef CONFIG_XEN_IS_POSSIBLE\n'+line+'#endif\n')
    outputs['system/physmem.c']=memory.encode()
    inputs.append(Path(__file__).resolve())
