"""Exclude host sound services; do not alter MCU SPI/I2S/DMA implementations.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    # Replace the entire host backend/module selection, independent of which
    # host audio libraries Meson happens to discover on the build machine.
    outputs['audio/meson.build'] = (
        "# No QEMU host sound backends in the MCU library.\n"
        "system_ss.add(files('lqemu-no-host-audio.c'))\n"
        "modules += {'audio': {}}\n").encode()
    # Retain conditional device declarations. Enabling one must fail to link
    # rather than acquiring dummy successful AUD_read/AUD_write semantics.
    outputs['hw/audio/meson.build'] = once(
        read('hw/audio/meson.build'),
        "system_ss.add(files('soundhw.c'))", "# No host sound card selector.\n").encode()
    outputs['replay/meson.build'] = once(
        read('replay/meson.build'), "  'replay-audio.c',", "").encode()
    own = Path(__file__).with_name('no-host-audio.c')
    outputs['audio/lqemu-no-host-audio.c'] = own.read_bytes()
    inputs.extend([own, Path(__file__).resolve()])
    return ['audio/audio.c', 'audio/audio_win_int.c', 'audio/dsoundaudio.c',
            'audio/mixeng.c', 'audio/noaudio.c', 'audio/wavaudio.c',
            'audio/wavcapture.c', 'hw/audio/soundhw.c', 'replay/replay-audio.c']
