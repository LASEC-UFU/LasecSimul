"""Build the real pinned STM32Cube HAL/CMSIS fixture without vendoring it in Git.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[3]
VENDOR=ROOT/'vnext_prototype/guest_stm32_hal/vendor'
FIXTURE=ROOT/'engine/tests/fixtures/f401_hal'
def inputs():
    for name,commit in (('stm32f4xx-hal-driver','6ef30cf0ef6cc29ad518f37b9e6de89b6b815f90'),('cmsis-device-f4','8c79dcf2f1d866d139a5d66240083ae6194b6dd1')):
        folder=VENDOR/name
        assert subprocess.check_output(['git','-C',str(folder),'rev-parse','HEAD']).decode().strip()==commit
        assert subprocess.run(['git','-C',str(folder),'diff','--quiet','HEAD']).returncode==0
    paths=list(FIXTURE.glob('*'))+[Path(__file__)]
    for folder in (VENDOR/'stm32f4xx-hal-driver/Inc',VENDOR/'cmsis-device-f4/Include',VENDOR/'cmsis-core'):
        paths.extend(p for p in folder.rglob('*') if p.is_file())
    paths.extend([VENDOR/'stm32f4xx-hal-driver/LICENSE.md',VENDOR/'cmsis-device-f4/LICENSE.md',VENDOR/'cmsis-device-f4/Source/Templates/system_stm32f4xx.c'])
    paths.extend(VENDOR/('stm32f4xx-hal-driver/Src/stm32f4xx_hal'+name+'.c') for name in ('','_cortex','_rcc','_gpio'))
    return paths
def command(compiler,output,mode):
    flags={'bad-flash':['-DBAD_FLASH=1'],'bad-vos':['-DBAD_VOS=1'],'bad-gpio-byte':['-DBAD_GPIO_BYTE=1'],'bad-flash-byte':['-DBAD_FLASH_BYTE=1']}.get(mode,[])
    return [str(compiler),'-mcpu=cortex-m4','-mthumb','-mfloat-abi=soft','-O2','-g','-ffunction-sections','-fdata-sections','-ffreestanding','-nostdlib','-DSTM32F401xE','-DUSE_HAL_DRIVER',*flags,
        '-I'+str(FIXTURE),'-I'+str(VENDOR/'stm32f4xx-hal-driver/Inc'),'-I'+str(VENDOR/'cmsis-device-f4/Include'),'-I'+str(VENDOR/'cmsis-core'),
        str(FIXTURE/'start.S'),str(FIXTURE/'main.c'),str(VENDOR/'cmsis-device-f4/Source/Templates/system_stm32f4xx.c'),
        *[str(VENDOR/('stm32f4xx-hal-driver/Src/stm32f4xx_hal'+name+'.c')) for name in ('','_cortex','_rcc','_gpio')],
        '-Wl,--gc-sections,--build-id=none','-T',str(FIXTURE/'link.ld'),'-lgcc','-o',str(output)]
