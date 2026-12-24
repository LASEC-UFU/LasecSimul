"""Link only a changed client against the immutable reviewed Core graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import re
import shutil
import zipfile
from test_service_api import ROOT,sha,save


def link_reviewed(compiler,directory,source,cxx,environment,run,inputs,protected,artifacts):
    package=ROOT/'docs/auditoria/execucao/r07-avr-arduino-digital'
    manifest_path=package/'manifesto.json';manifest=json.loads(manifest_path.read_text(encoding='utf-8'))
    archive=package/manifest['archive'];assert sha(archive)==manifest['archiveSha256']
    report_path=Path(manifest['reports']['core']['path']);assert sha(report_path)==manifest['reports']['core']['sha256']
    reviewed=json.loads(report_path.read_text(encoding='utf-8'));assert reviewed['passed']
    for file in (manifest_path,archive,report_path,Path(__file__).resolve()):protected[str(file)]=sha(file)
    allowed={str(ROOT/name) for name in ('engine/cpu/avr/prototype.c','engine/cpu/avr/prototype.h',
        'core/test/core/mcu/CheckedAvrArduinoDigitalTest.cpp','engine/integration/qemu-static/test_avr_arduino_core.py')}
    for file,digest in reviewed['inputs'].items():
        if sha(file)!=digest:assert file in allowed,file
    with zipfile.ZipFile(archive) as z:
        state=json.loads(z.read('core/'+compiler+'/build-state.json'))
        previous=z.read('source/engine/cpu/avr/prototype.h').decode('utf-8')
    def tokens(text):return re.sub(r'\s+','',re.sub(r'/\*.*?\*/|//[^\n]*','',text,flags=re.S))
    assert tokens(previous)==tokens((ROOT/'engine/cpu/avr/prototype.h').read_text())
    objects=state['after'];assert len(objects)==80
    for file,digest in objects.items():assert sha(file)==digest,file;protected[file]=digest
    old=Path(reviewed['builds'][compiler]['path']);ninja=old/'build.ninja';protected[str(ninja)]=sha(ninja)
    section=ninja.read_text(encoding='utf-8').split('build checked_avr_arduino_digital_test.exe:')[1].split('\nbuild ')[0]
    names=re.findall(r'CMakeFiles[\\/]lasecsimul_test_common\.dir[\\/][^ ]+\.obj',section.splitlines()[0])
    assert {str(Path(f).relative_to(old)).replace('\\','/') for f in objects}=={f.replace('\\','/') for f in names}
    ordered=[old/f.replace('\\','/') for f in names]
    libraries=section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split()
    host_name='liblqemu_checked_host.a' if compiler=='gcc' else 'lqemu_checked_host.lib'
    host=old/host_name;assert host_name in libraries;protected[str(host)]=sha(host)
    build=directory/'build';build.mkdir();exe=build/'checked_avr_arduino_digital_test.exe'
    includes=[ROOT/p for p in ('core/src','core/include','core/build/_deps/eigen-src','core/build/_deps/nlohmann_json-src/include')]
    if compiler=='gcc':
        cmd=[cxx,'-std=c++20','-O3','-DNOMINMAX',*['-I'+str(p) for p in includes],source,'-o',exe,*ordered,host,*[v for v in libraries if v!=host_name]]
    else:
        cmd=[cxx,'/nologo','/std:c++20','/EHsc','/O2','/MD','/DNOMINMAX',*['/I'+str(p) for p in includes],source,
            '/Fo'+str(directory)+'/', '/Fe'+str(exe),*ordered,host,*[v for v in libraries if v!=host_name]]
    run(compiler+'-link-reviewed',cmd,environment)
    clock=old/'checked_avr_clock_c_test.exe';assert sha(clock)==reviewed['artifacts'][str(clock)];protected[str(clock)]=sha(clock)
    copied=build/clock.name;shutil.copy2(clock,copied);assert sha(copied)==sha(clock)
    for file in (exe,copied):artifacts[str(file)]=sha(file)
    save(directory/'build-state.json',dict(before=objects,after={file:sha(file) for file in objects},
        mode='reviewedCoreObjectsAndHostArchive',hostArchive=str(host),hostArchiveSha256=sha(host),
        clientCompiled=True,coreRecompiled=False,clockClientCopied=True,referenceReport=str(report_path)))
    inputs[str(source)]=sha(source)
    return build,objects
