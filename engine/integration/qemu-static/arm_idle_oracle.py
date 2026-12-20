"""Independent instruction-atomic Thumb/SysTick schedule for the WFI fixture.
SPDX-License-Identifier: GPL-3.0-or-later
"""
def oracle():
    busy = elapsed = idle = handlers = loops = sleeps = 0
    pc = 0
    saved = None
    pending = halted = False
    next_timer = None
    reload = True
    rows = []
    mmio = []

    def dispatch():
        nonlocal next_timer, pending, reload
        while next_timer is not None and next_timer <= elapsed * 62500:
            rows.append([next_timer, elapsed * 62500, elapsed, busy])
            if reload:
                next_timer += 187000
                reload = False
            else:
                pending = True
                next_timer += 250000

    while busy < 32:
        if halted:
            if not pending:
                delta = (next_timer + 62499) // 62500 - elapsed
                elapsed += delta
                idle += delta
                dispatch()
            if pending:
                halted = False
            else:
                continue
        if pending and saved is None:
            saved, pc = pc, 0x40
            pending = False
        if pc == 0x40:
            handlers += 1
            pc = 0x42
        elif pc == 0x42:
            pc, saved = saved, None
        elif pc < 12:
            pc += 2
            if pc == 12:
                next_timer = 437000
        elif pc == 12:
            halted = True
            pc = 14
        elif pc == 14:
            loops += 1
            pc = 16
        elif pc == 16:
            mmio.append([elapsed, busy+1])
            pc = 18
        else:
            assert pc == 18
            pc = 12
        elapsed += 1
        busy += 1
        dispatch()
        if halted and busy < 32:
            sleeps += 1
    return rows, [busy, idle, elapsed, handlers, loops, 0x20001000+pc,
                  15 if saved is not None else 0, len(rows), sleeps], mmio
