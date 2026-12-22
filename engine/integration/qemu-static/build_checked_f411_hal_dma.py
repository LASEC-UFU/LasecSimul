"""Pinned real HAL DMA fixture. SPDX-License-Identifier: GPL-3.0-or-later"""
from pathlib import Path
import build_checked_f411_hal_io as base
FIXTURE=base.ROOT/'engine/tests/fixtures/f411_hal_dma'
def inputs():return base.inputs()+list(FIXTURE.glob('*'))+[Path(__file__)]
def command(compiler,output,mode):
    c=base.command(compiler,output,'normal')
    c=[str(FIXTURE/p.name) if (p:=Path(arg)).parent==base.FIXTURE else '-I'+str(FIXTURE) if arg=='-I'+str(base.FIXTURE) else arg for arg in c]
    c[1:1]=['-DLQ_FIXTURE_FIFO='+str(int(mode=='fifo')),'-DWRONG_CHANNEL='+str(int(mode=='wrong'))]
    return c
