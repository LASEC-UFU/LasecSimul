#!/usr/bin/env python3
"""Bind owned UART waveforms/timing to the development STM32 USART.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]


def digest(data):
    return hashlib.sha256(data).hexdigest()


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"UART integration anchor is not unique: {old!r}")
    return text.replace(old, new, 1)


def stage(target):
    target = target.resolve()
    names = ("hw/char/stm32f2xx_usart.c", "include/hw/char/stm32f2xx_usart.h")
    originals = {name: subprocess.run(["git", "-C", str(target), "show", f"HEAD:{name}"],
                 check=True, capture_output=True).stdout.decode("utf-8").replace("\r\n", "\n") for name in names}
    c = once(originals[names[0]], "/* The shift register takes `data`", '#include "lqemu-uart-signal.inc"\n\n/* The shift register takes `data`')
    c = once(c, "/* The bit in whole ns", "static int64_t lq_uart_interval(const STM32F2XXUsartState *, unsigned);\n\n/* The bit in whole ns")
    c = once(c, "    return bit_ns * usart_frame_bits(s) + bit_ns * stop_half_bits[extract32(s->usart_cr2, 12, 2)] / 2;",
        "    const int64_t owned = lq_uart_interval(s, usart_frame_bits(s) * 2 + stop_half_bits[extract32(s->usart_cr2, 12, 2)]);\n    if (owned >= 0) return owned;\n    return bit_ns * usart_frame_bits(s) + bit_ns * stop_half_bits[extract32(s->usart_cr2, 12, 2)] / 2;")
    c = once(c, "    return bit_ns * usart_frame_bits(s) + bit_ns / 2; /* the stop bit is sampled in its middle */",
        "    const int64_t owned = lq_uart_interval(s, usart_frame_bits(s) * 2 + 1);\n    if (owned >= 0) return owned;\n    return bit_ns * usart_frame_bits(s) + bit_ns / 2; /* the stop bit is sampled in its middle */")
    c = once(c, "    s->frame_end_ns = start + length;", "    s->frame_end_ns = start + length;\n    lq_uart_tx(s, idle, data, start, &s->frame_end_ns);")
    c = once(c, "    s->shifting = false;\n    s->idle_frame = false;", "    s->shifting = false;\n    s->lq_signal_valid = false;\n    s->idle_frame = false;")
    h = once(originals[names[1]], '#include "qom/object.h"', '#include "qom/object.h"\n#include "lqemu/uart.h"')
    h = once(h, "    int64_t frame_end_ns;", "    int64_t frame_end_ns;\n    LqClock lq_signal_clock;\n    LqTime lq_signal_end_ps;\n    bool lq_signal_valid;")
    sources = [ROOT / p for p in ("engine/signal/src/uart.c", "engine/signal/include/lqemu/uart.h",
               "engine/core/include/lqemu/time.h", "engine/integration/qemu-static/usart-signal.inc")]
    outputs = {names[0]: c.encode(), names[1]: h.encode(), "include/lqemu/uart.h": sources[1].read_bytes(),
               "include/lqemu/time.h": sources[2].read_bytes(),
               "hw/char/lqemu-uart-signal.inc": sources[0].read_bytes() + b"\n" + sources[3].read_bytes()}
    # Clock implementation is installed by stage_clock; do not add a second
    # definition to the DLL. Refuse a tree without that prerequisite.
    if not (target / ".lqemu-rational-clock.json").exists():
        raise ValueError("stage_clock.py must be applied before stage_uart.py")
    marker = target / ".lqemu-uart-signal.json"
    prior = json.loads(marker.read_text(encoding="utf-8")) if marker.exists() else {}
    for name, payload in outputs.items():
        path = target / name
        if not path.exists(): continue
        current = path.read_bytes()
        old = originals.get(name)
        unchanged = old is not None and current.replace(b"\r\n", b"\n") == old.encode()
        if not unchanged and digest(current) not in (prior.get("outputs", {}).get(name), digest(payload)):
            raise ValueError(f"unrecorded changes in {name}")
    for name, payload in outputs.items():
        path = target / name
        path.parent.mkdir(parents=True, exist_ok=True)
        if not path.exists() or path.read_bytes() != payload: path.write_bytes(payload)
    commit = subprocess.run(["git", "-C", str(target), "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip()
    marker.write_text(json.dumps({"upstream_commit": commit,
        "scope": "experimental owned UART TX waveform/deadline and rational RX intervals; matching rational Core wire is selected in the STM32 adapter",
        "sources": {p.relative_to(ROOT).as_posix(): digest(p.read_bytes()) for p in sources},
        "outputs": {name: digest(data) for name, data in outputs.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu_worktree", type=Path)
    stage(parser.parse_args().qemu_worktree)
