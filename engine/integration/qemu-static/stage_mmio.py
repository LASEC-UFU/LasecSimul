#!/usr/bin/env python3
"""Wire the independent MCU memory engine to real STM32 DBGMCU accesses.
Transitional integration, not removal of the old physical address space.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from compile_chip import compile_descriptor
from stage_cpu_tcg_exit import payloads_cpu
from stage_fiber_exit import once
ROOT = Path(__file__).resolve().parents[3]


def payloads_mmio(target):
    target = target.resolve()
    original, outputs, inputs = payloads_cpu(target)
    for name in ("accel/tcg/cputlb.c", "hw/arm/stm32f405_soc.c", "gdbstub/system.c", "hw/arm/armv7m.c"):
        original[name] = subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"],
                                        check=True, capture_output=True).stdout.decode().replace("\r\n", "\n")
    cpu = once(original["accel/tcg/cputlb.c"], '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "lqemu/mmio-bridge.h"')
    cpu = once(cpu, '        addend = (uintptr_t)memory_region_get_ram_ptr(section->mr) + xlat;',
               '        addend = (uintptr_t)memory_region_get_ram_ptr(section->mr) + xlat;\n        addend = lqemu_storage_tlb_host(paddr_page, TARGET_PAGE_SIZE, addend);')
    cpu = once(cpu, '    if (!(mr->plain_io_sizes & size) || mr->ioeventfd_nb ||',
               '    if (lqemu_mmio_force_generic(mr)) return NULL;\n    if (!(mr->plain_io_sizes & size) || mr->ioeventfd_nb ||')
    # A region smaller than a target page is hidden behind a subpage proxy.
    # Resolve only a single-region access; crossing accesses retain the proxy.
    anchor = '    mr = section->mr;\n\n    MMIO_LOCK_GUARD(mr);'
    if cpu.count(anchor) != 4:
        raise ValueError("generic MMIO subpage anchors changed")
    cpu = cpu.replace(anchor, '''    mr = section->mr;
    if (mr->subpage) {
        hwaddr resolved_offset = mr_offset, lo, hi;
        MemoryRegionSection *resolved = memory_region_subpage_part(section, &resolved_offset, size, &lo, &hi);
        if (resolved && lqemu_mmio_owns(resolved->mr)) {
            mr = resolved->mr;
            mr_offset = resolved_offset;
        }
    }

    MMIO_LOCK_GUARD(mr);''')
    cpu = once(cpu, '    *val = mr->ops->read(mr->opaque, offset, size) & MAKE_64BIT_MASK(0, 8 * size);', '''    if (lqemu_mmio_owns(mr)) {
        uint64_t data;
        MemTxResult result = lqemu_mmio_read(offset, &data, ctz32(size) | MO_LE, icount_get_raw());
        assert(result == MEMTX_OK);
        *val = data;
    } else {
        *val = mr->ops->read(mr->opaque, offset, size) & MAKE_64BIT_MASK(0, 8 * size);
    }''')
    cpu = once(cpu, '    mr->ops->write(mr->opaque, offset, val & MAKE_64BIT_MASK(0, 8 * size), size);', '''    if (lqemu_mmio_owns(mr)) {
        MemTxResult result = lqemu_mmio_write(offset, val, ctz32(size) | MO_LE, icount_get_raw());
        assert(result == MEMTX_OK);
    } else {
        mr->ops->write(mr->opaque, offset, val & MAKE_64BIT_MASK(0, 8 * size), size);
    }''')
    cpu = once(cpu, "        r = memory_region_dispatch_read(mr, mr_offset, &val,\n                                        this_mop, attrs);", """        if (lqemu_mmio_owns(mr)) {
            r = lqemu_mmio_read(mr_offset, &val, this_mop, icount_get_raw());
            memory_region_read_holds_until = 0;
        } else {
            r = memory_region_dispatch_read(mr, mr_offset, &val, this_mop, attrs);
        }""")
    cpu = once(cpu, "        r = memory_region_dispatch_write(mr, mr_offset, val_le,\n                                         this_mop, attrs);", """        if (lqemu_mmio_owns(mr)) {
            r = lqemu_mmio_write(mr_offset, val_le, this_mop, icount_get_raw());
        } else {
            r = memory_region_dispatch_write(mr, mr_offset, val_le, this_mop, attrs);
        }""")
    outputs["accel/tcg/cputlb.c"] = cpu.encode() + b'\n#include "lqemu-memory.inc"\n#include "lqemu-chip.inc"\n#include "lqemu-chip-memory.inc"\n#include "lqemu-register-bank.inc"\n#include "lqemu-mmio-bridge.inc"\n'
    soc = once(original["hw/arm/stm32f405_soc.c"], '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "lqemu/mmio-bridge.h"')
    own_ops = """static uint64_t lq_dbg_read(void *opaque, hwaddr offset, unsigned size)
{
    uint64_t value;
    MemTxResult result = lqemu_mmio_read(offset, &value, ctz32(size) | MO_LE, UINT64_MAX);
    assert(result == MEMTX_OK);
    return value;
}
static void lq_dbg_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    MemTxResult result = lqemu_mmio_write(offset, value, ctz32(size) | MO_LE, UINT64_MAX);
    assert(result == MEMTX_OK);
}
static const MemoryRegionOps lq_dbg_ops = {
    .read = lq_dbg_read, .write = lq_dbg_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 1, .impl.max_access_size = 4,
};

"""
    soc = once(soc, "static const MemoryRegionOps dbgmcu_ops = {", own_ops + "static const MemoryRegionOps dbgmcu_ops = {")
    soc = once(soc, 'memory_region_init_io(&s->dbgmcu, OBJECT(dev_soc), &dbgmcu_ops, s, "STM32F405.dbgmcu", sizeof(s->dbgmcu_regs));',
               'bool owned_debug = lqemu_mmio_attach_dbgmcu(&s->dbgmcu);\n    memory_region_init_io(&s->dbgmcu, OBJECT(dev_soc), owned_debug ? &lq_dbg_ops : &dbgmcu_ops, s, "STM32F405.dbgmcu", sizeof(s->dbgmcu_regs));')
    first = soc.index('    memory_region_init_rom(&s->flash,')
    last = soc.index('    /*', soc.index('    memory_region_add_subregion(system_memory, OPTION_BYTES_BASE_ADDRESS', first))
    old_map = soc[first:last]
    new_map = """    const LqStorageBinding storage[] = {
        {"flash", &s->flash}, {"boot", &s->flash_alias}, {"sram", &s->sram},
        {"ccm", &s->ccm}, {"system", &s->system_memory}, {"options", &s->option_bytes},
    };
    if (!lqemu_storage_map(system_memory, OBJECT(dev_soc), storage, ARRAY_SIZE(storage))) {
""" + old_map.replace('    fill_system_memory(s);\n', '') + """    }
    fill_system_memory(s);

"""
    soc = once(soc, old_map, new_map)
    soc = once(soc, 'memset(rom, 0xFF, SYSTEM_MEMORY_SIZE);', 'memset(rom, 0xFF, memory_region_size(&s->system_memory));')
    soc = once(soc, 'stw_le_p(rom + 0x7A22, FLASH_SIZE / 1024);', 'stw_le_p(rom + 0x7A22, memory_region_size(&s->flash) / 1024);')
    soc = once(soc, 'memset(options, 0xFF, OPTION_BYTES_SIZE);', 'memset(options, 0xFF, memory_region_size(&s->option_bytes));')
    outputs["hw/arm/stm32f405_soc.c"] = soc.encode()
    arm = once(original["hw/arm/armv7m.c"], '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "lqemu/mmio-bridge.h"')
    anchor = '    assert(size <= 4);'
    if arm.count(anchor) != 2: raise ValueError('bitband access anchors changed')
    arm = arm.replace(anchor, '''    MemTxResult owned;
    uint64_t owned_value = 0;
    if (lqemu_sram_bitband(s->base, offset, &owned_value, size, false, &owned)) {
        *data = owned_value;
        return owned;
    }
    assert(size <= 4);''', 1)
    start = arm.index('static MemTxResult bitband_write(')
    arm = arm[:start] + once(arm[start:], anchor, '''    MemTxResult owned;
    if (lqemu_sram_bitband(s->base, offset, &value, size, true, &owned)) return owned;
    assert(size <= 4);''')
    outputs["hw/arm/armv7m.c"] = arm.encode()
    gdb = once(original["gdbstub/system.c"], '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "lqemu/mmio-bridge.h"')
    gdb = once(gdb, '    CPUClass *cc;\n\n    if (phy_memory_mode)',
               '    CPUClass *cc;\n    int owned = lqemu_mmio_debug(cpu, addr, buf, len, is_write);\n    if (owned != -2) return owned;\n\n    if (phy_memory_mode)')
    outputs["gdbstub/system.c"] = gdb.encode()
    dll = outputs["system/lqemu-dll.c"].decode()
    dll = once(dll, '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "lqemu/mmio-bridge.h"')
    dll = once(dll, '        if (result < 0) fprintf(stderr, "[LQEMU] RCU shutdown refused: foreign readers remain\\n");',
               '        if (result < 0) fprintf(stderr, "[LQEMU] RCU shutdown refused: foreign readers remain\\n");\n        lqemu_mmio_shutdown();')
    outputs["system/lqemu-dll.c"] = dll.encode()
    copies = {
        "include/lqemu/cpu.h": "engine/cpu/include/lqemu/cpu.h",
        "include/lqemu/memory.h": "engine/core/include/lqemu/memory.h",
        "include/lqemu/chip.h": "engine/chips/include/lqemu/chip.h",
        "include/lqemu/register_bank.h": "engine/core/include/lqemu/register_bank.h",
        "include/lqemu/chip_memory.h": "engine/core/include/lqemu/chip_memory.h",
        "include/lqemu/mmio-bridge.h": "engine/integration/qemu-static/mmio-bridge.h",
        "accel/tcg/lqemu-memory.inc": "engine/core/src/memory.c",
        "accel/tcg/lqemu-chip.inc": "engine/chips/src/chip.c",
        "accel/tcg/lqemu-chip-memory.inc": "engine/core/src/chip_memory.c",
        "accel/tcg/lqemu-register-bank.inc": "engine/core/src/register_bank.c",
        "accel/tcg/lqemu-mmio-bridge.inc": "engine/integration/qemu-static/mmio-bridge.inc",
    }
    for name, path in copies.items():
        source = ROOT / path
        inputs.append(source)
        outputs[name] = source.read_bytes()
    image, _ = compile_descriptor(ROOT / "engine/chips/stm32f405.xml")
    outputs["accel/tcg/lqemu-chip-image.inc"] = (
        '/* Generated descriptor image. SPDX-License-Identifier: GPL-3.0-or-later */\n'
        'static const unsigned char lq_chip_image[] = {\n' +
        '\n'.join(','.join(str(b) for b in image[i:i+24]) + ',' for i in range(0, len(image), 24)) + '\n};\n').encode()
    inputs += [ROOT / "engine/tools/compile_chip.py", *sorted((ROOT / "engine/chips").glob("*.xml")), Path(__file__).resolve()]
    return original, outputs, inputs


def stage(target):
    target = target.resolve()
    original, outputs, inputs = payloads_mmio(target)
    marker = target / ".lqemu-owned-mmio.json"
    previous = [json.loads(p.read_text(encoding="utf-8")) for p in
                (marker, target / ".lqemu-cpu-tcg-exit.json") if p.exists()]
    for name, data in outputs.items():
        p = target / name
        if not p.exists(): continue
        digest = hashlib.sha256(p.read_bytes()).hexdigest()
        unchanged = name in original and p.read_text(encoding="utf-8") == original[name]
        if not unchanged and digest not in [item.get("outputs", {}).get(name) for item in previous] + [hashlib.sha256(data).hexdigest()]:
            raise ValueError(f"unrecorded changes in {name}")
    for name, data in outputs.items():
        p = target / name
        p.parent.mkdir(parents=True, exist_ok=True)
        if not p.exists() or p.read_bytes() != data: p.write_bytes(data)
    marker.write_text(json.dumps({"scope": "experimental owned memory/DBGMCU path; old TLB/address-space and other peripherals remain",
                                 "activation": "LASECSIMUL_LQEMU_MEMORY=owned",
                                 "sources": {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
                                 "outputs": {name: hashlib.sha256(data).hexdigest() for name, data in outputs.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
