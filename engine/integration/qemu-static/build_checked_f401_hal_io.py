"""Real HAL UART/TIM guest, using the same pinned unmodified vendor inputs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import build_checked_f401_hal as base
ROOT=base.ROOT
FIXTURE=ROOT/'engine/tests/fixtures/f401_hal_io'
def inputs():
    return base.inputs()+list(FIXTURE.glob('*'))+[Path(__file__)]+[base.VENDOR/('stm32f4xx-hal-driver/Src/stm32f4xx_hal'+name+'.c') for name in ('_uart','_tim','_tim_ex','_dma')]
def command(compiler,output,mode):
    c=base.command(compiler,output,'normal')
    c=[str(FIXTURE/p.name) if (p:=Path(arg)).parent==base.FIXTURE and p.name!='link.ld' else '-I'+str(FIXTURE) if arg=='-I'+str(base.FIXTURE) else arg for arg in c]
    c[1:1]=[str(base.VENDOR/('stm32f4xx-hal-driver/Src/stm32f4xx_hal'+name+'.c')) for name in ('_uart','_tim','_tim_ex','_dma')]
    return c
