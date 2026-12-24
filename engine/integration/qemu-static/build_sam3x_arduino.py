"""Build pinned original Arduino SAM main/init/variant/USB with an owned sketch.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import time
from test_service_api import ROOT, sha, save
from test_sam3x_sdk_startup import SDK_COMMIT, FAMILY


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--sketch', type=Path, default=ROOT/'engine/tests/fixtures/sam3x_arduino_sketch.cpp')
    args = parser.parse_args()
    assert subprocess.check_output(['git', '-C', str(args.sdk), 'rev-parse', 'HEAD'], text=True).strip() == SDK_COMMIT
    out = args.output.resolve();out.mkdir(parents=True, exist_ok=False)
    sdk = out/'sdk';sdk.mkdir()
    paths = ['cores/arduino', 'variants/arduino_due_x', 'system/libsam', 'system/CMSIS/CMSIS/Include',
        'system/CMSIS/Device/ATMEL', 'boards.txt', 'platform.txt']
    raw = subprocess.check_output(['git', '-C', str(args.sdk), 'archive', SDK_COMMIT, *paths])
    upstream = {}
    with tarfile.open(fileobj=io.BytesIO(raw)) as archive:
        for member in archive.getmembers():
            target = (sdk/member.name).resolve()
            assert target.is_relative_to(sdk) and (member.isfile() or member.isdir())
            if member.isdir():
                target.mkdir(parents=True, exist_ok=True)
            else:
                target.parent.mkdir(parents=True, exist_ok=True);target.write_bytes(archive.extractfile(member).read())
                upstream[str(target)] = sha(target)
    env = dict(os.environ);env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    tools = {name: Path(shutil.which('arm-none-eabi-'+name, path=env['PATH'])) for name in ('gcc', 'g++', 'nm', 'readelf', 'objdump', 'objcopy')}
    inputs = {str(path): sha(path) for path in tools.values()}
    for driver, program in (('gcc', 'cc1'), ('g++', 'cc1plus'), ('gcc', 'as'), ('g++', 'collect2'), ('g++', 'ld')):
        found = subprocess.check_output([tools[driver], '-print-prog-name='+program], env=env, text=True).strip()
        path = Path(found) if Path(found).is_absolute() else Path(shutil.which(found, path=env['PATH']))
        assert path.is_file();inputs[str(path.resolve())] = sha(path)
    inputs[str(Path(__file__).resolve())] = sha(__file__)
    sketch = args.sketch.resolve();assert sketch.is_file() and sketch.is_relative_to(ROOT)
    inputs[str(sketch)] = sha(sketch)
    commands, artifacts, generated = [], {}, {}

    def run(name, command):
        command = list(map(str, command));start = time.monotonic()
        result = subprocess.run(command, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)
        log = out/(name+'.log');log.write_bytes(result.stdout)
        commands.append(dict(name=name, command=command, returncode=result.returncode, seconds=time.monotonic()-start,
            log=log.name, logSha256=sha(log)))
        save(out/'commands.json', commands)
        assert not result.returncode, (name, result.stdout[-6000:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')

    includes = [sdk/'cores/arduino', sdk/'variants/arduino_due_x', sdk/'system/libsam', sdk/'system/libsam/include',
        sdk/'system/CMSIS/CMSIS/Include', sdk/'system/CMSIS/Device/ATMEL', sdk/FAMILY/'include']
    flags = ['-mcpu=cortex-m3', '-mthumb', '-Os', '-g0', '-ffunction-sections', '-fdata-sections',
        '-D__SAM3X8E__', '-DF_CPU=84000000L', '-DARDUINO=10819', '-DARDUINO_SAM_DUE', '-DARDUINO_ARCH_SAM',
        '-DUSBCON', '-DUSB_VID=0x2341', '-DUSB_PID=0x003e', '-DUSB_MANUFACTURER="Arduino LLC"', '-DUSB_PRODUCT="Arduino Due"',
        *['-I'+str(path) for path in includes]]
    # No precompiled SDK library and no replacement init, table or peripheral stubs.
    sources = [sdk/FAMILY/'source/gcc/startup_sam3xa.c', sdk/FAMILY/'source/system_sam3xa.c']
    sources += sorted((sdk/'system/libsam/source').glob('*.c'))
    sources += sorted((sdk/'cores/arduino').glob('*.c')) + sorted((sdk/'cores/arduino').glob('*.cpp'))
    sources += sorted((sdk/'cores/arduino/USB').glob('*.cpp'))
    sources += [sdk/'variants/arduino_due_x/variant.cpp', sketch]
    # IAR calls are a mutually exclusive toolchain entry point.
    sources = [path for path in sources if path.name != 'iar_calls_sam3.c']
    objects = []
    for index, source in enumerate(sources):
        cpp = source.suffix == '.cpp';obj = out/f'firmware-{index}.o';dep = out/f'firmware-{index}.d'
        language = ['-std=gnu++11', '-fno-rtti', '-fno-exceptions', '-fno-threadsafe-statics'] if cpp else ['-std=gnu11']
        run('compile-'+str(index)+'-'+source.stem, [tools['g++' if cpp else 'gcc'], *flags, *language, '-MD', '-MF', dep, '-c', source, '-o', obj])
        objects.append(obj);artifacts[str(obj)] = sha(obj);generated[str(dep)] = sha(dep)
        body = re.split(r':\s', dep.read_text(encoding='utf-8'), maxsplit=1)[1].replace('\\\n', ' ')
        for token in re.findall(r'(?:\\.|[^\s])+', body):
            path = Path(token.replace('\\ ', ' ').replace('\\:', ':')).resolve();assert path.is_file(), path
            if path.is_relative_to(sdk):
                assert sha(path) == upstream[str(path)]
            else:
                inputs[str(path)] = sha(path)
    linker = sdk/'variants/arduino_due_x/linker_scripts/gcc/flash.ld';elf = out/'sam3x-arduino.elf'
    link_trace = run('link', [tools['g++'], '-mcpu=cortex-m3', '-mthumb', '-Wl,--gc-sections', '-Wl,--build-id=none', '-Wl,--trace',
        '-Wl,-e,Reset_Handler', '-Wl,-T,'+str(linker), '-Wl,-Map,'+str(out/'firmware.map'), *objects,
        '-Wl,--start-group', '-lm', '-lc', '-lgcc', '-Wl,--end-group', '-o', elf])
    linked = {}
    for line in link_trace.splitlines():
        path = Path(line.strip())
        if path.is_file():
            linked[str(path.resolve())] = sha(path)
            if str(path.resolve()) not in artifacts:
                inputs[str(path.resolve())] = sha(path)
    assert any(Path(name).name == 'libc.a' for name in linked)
    assert any(Path(name).name == 'libstdc++.a' for name in linked)
    artifacts[str(elf)] = sha(elf);generated[str(out/'firmware.map')] = sha(out/'firmware.map')
    symbols_text = run('symbols', [tools['nm'], '-n', elf]);run('segments', [tools['readelf'], '-lW', elf]);run('disassembly', [tools['objdump'], '-d', elf])
    symbols = {name: int(address, 16) for address, name in re.findall(r'^([0-9a-fA-F]+)\s+\w\s+(\S+)\s*$', symbols_text, re.M)}
    for name in ('main', 'Reset_Handler', 'init', 'SystemInit', 'SysTick_Handler', 'PIOB_Handler', 'sam_arduino_state', '__libc_init_array'):
        assert name in symbols, name
    image = out/'sam3x-arduino.bin';run('raw', [tools['objcopy'], '-O', 'binary', elf, image]);artifacts[str(image)] = sha(image)
    for path, digest in {**inputs, **artifacts, **generated, **upstream}.items():
        assert sha(path) == digest, path
    save(out/'report.json', dict(compiled=True, runtimeAccepted=False, sdkCommit=SDK_COMMIT, sdkSourcesUnmodified=True,
        usbEnabled=True, sources=[str(p) for p in sources], inputs=inputs, artifacts=artifacts, generated=generated,
        upstream=upstream, commands=commands, symbols=symbols, linkedInputs=linked, elf=str(elf), image=str(image), fullAuditComplete=False))
    print(json.dumps(dict(compiled=True, sources=len(sources), output=str(out))))


if __name__ == '__main__':
    main()
