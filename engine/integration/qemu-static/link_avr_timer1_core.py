"""Rebuild the changed AVR adapter/model ahead of the reviewed Core archive.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import re
import zipfile
from test_service_api import ROOT,sha,save


def build_clients(compiler,directory,cc,cxx,env,run,inputs,protected,artifacts):
    package=ROOT/'docs/auditoria/execucao/r07-avr-arduino-digital';manifest_path=package/'manifesto.json'
    manifest=json.loads(manifest_path.read_text());archive=package/manifest['archive'];assert sha(archive)==manifest['archiveSha256']
    path=Path(manifest['reports']['core']['path']);assert sha(path)==manifest['reports']['core']['sha256'];r=json.loads(path.read_text());assert r['passed']
    for f in (manifest_path,archive,path,Path(__file__).resolve()):protected[str(f)]=sha(f)
    allowed={str(ROOT/p) for p in ('core/CMakeLists.txt','core/src/mcu/lqemu/CheckedAvrGpioAdapter.cpp','core/test/core/mcu/CheckedAvrGpioTest.cpp','core/test/core/mcu/CheckedAvrTimerTest.cpp',
        'engine/cpu/avr/prototype.c','engine/cpu/avr/prototype.h','core/test/core/mcu/CheckedAvrArduinoDigitalTest.cpp',
        'engine/integration/qemu-static/test_avr_arduino_core.py','engine/tests/avr_arduino_probe.c')}
    delta=[]
    with zipfile.ZipFile(archive) as z:
        state=json.loads(z.read('core/'+compiler+'/build-state.json'))
        for f,h in r['inputs'].items():
            current=sha(f);inputs[f]=current
            if current!=h:
                assert f in allowed,f;relative=Path(f).relative_to(ROOT);before=z.read('source/'+relative.as_posix())
                import hashlib
                assert hashlib.sha256(before).hexdigest()==h
                snapshot=directory/'before'/relative;snapshot.parent.mkdir(parents=True,exist_ok=True);snapshot.write_bytes(before)
                delta.append(dict(path=f,previous=h,current=current,snapshot=str(snapshot)))
    current=(ROOT/'core/CMakeLists.txt').read_text(encoding='utf-8')
    assert current.count(' ../engine/cpu/avr/timer1.c')==1;current=current.replace(' ../engine/cpu/avr/timer1.c','')
    for name,filename in [('checked_avr_timer1_test','CheckedAvrTimer1Test.cpp'),('checked_avr_timer1_contract_test','CheckedAvrTimer1ContractTest.cpp')]:
        block='    add_executable('+name+' test/core/mcu/'+filename+' ${TEST_COMMON_SOURCES})\n    target_include_directories('+name+' PRIVATE include src)\n    target_link_libraries('+name+' PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)\n'
        assert current.count(block)==1;current=current.replace(block,'')
    assert current==(directory/'before/core/CMakeLists.txt').read_text(encoding='utf-8')
    gpio=(ROOT/'core/test/core/mcu/CheckedAvrGpioTest.cpp').read_text(encoding='utf-8')
    assert gpio.replace('(u4?11u:9u)','(u4?8u:6u)')==(directory/'before/core/test/core/mcu/CheckedAvrGpioTest.cpp').read_text(encoding='utf-8')
    timer=(ROOT/'core/test/core/mcu/CheckedAvrTimerTest.cpp').read_text(encoding='utf-8')
    original=timer.replace('modules.size()==n+6','modules.size()==n+3').replace('levels.size()==(u4?8u:7u)','levels.size()==3').replace('    for(size_t i=3;i<levels.size();++i)CHECK(!levels[i].level);\n','')
    assert original==(directory/'before/core/test/core/mcu/CheckedAvrTimerTest.cpp').read_text(encoding='utf-8')
    def tokens(text):return re.sub(r'\s+','',re.sub(r'/\*.*?\*/|//[^\n]*','',text,flags=re.S))
    assert tokens((ROOT/'engine/cpu/avr/prototype.h').read_text())==tokens((directory/'before/engine/cpu/avr/prototype.h').read_text())
    old=Path(r['builds'][compiler]['path']);objects=state['after'];assert len(objects)==80
    for f,h in objects.items():assert sha(f)==h,f;protected[f]=h
    ninja=old/'build.ninja';protected[str(ninja)]=sha(ninja)
    section=ninja.read_text().split('build checked_avr_arduino_digital_test.exe:')[1].split('\nbuild ')[0]
    members=re.findall(r'CMakeFiles[\\/]lasecsimul_test_common\.dir[\\/][^ ]+\.obj',section.splitlines()[0])
    assert {str(Path(f).relative_to(old)).replace('\\','/') for f in objects}=={f.replace('\\','/') for f in members}
    common=[old/f.replace('\\','/') for f in members];libraries=section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split()
    host_name='liblqemu_checked_host.a' if compiler=='gcc' else 'lqemu_checked_host.lib';assert host_name in libraries
    host=old/host_name;protected[str(host)]=sha(host)
    includes=[ROOT/p for p in ('core/src','core/include','core/build/_deps/eigen-src','core/build/_deps/nlohmann_json-src/include','engine/cpu/include','engine/chips/include','engine/cpu/avr')]
    def compile_file(name,source,cpp=True):
        obj=directory/(name+'.obj');inputs[str(source)]=sha(source)
        if compiler=='gcc':cmd=[cxx if cpp else cc,'-std=c++20' if cpp else '-std=c11','-O3','-DNOMINMAX',*['-I'+str(p) for p in includes],'-c',source,'-o',obj]
        else:cmd=[cxx if cpp else cc,'/nologo','/std:c++20' if cpp else '/std:c11','/O2','/MD','/DNOMINMAX',*(['/EHsc'] if cpp else []),*['/I'+str(p) for p in includes],'/c',source,'/Fo'+str(obj)]
        run(compiler+'-compile-'+name,cmd,env);artifacts[str(obj)]=sha(obj);return obj
    overlay=[compile_file('timer1-adapter',ROOT/'core/src/mcu/lqemu/CheckedAvrGpioAdapter.cpp'),compile_file('timer1-model',ROOT/'engine/cpu/avr/timer1.c',False)]
    inputs[str(ROOT/'engine/cpu/avr/timer1.h')]=sha(ROOT/'engine/cpu/avr/timer1.h')
    sources={
        'timer1':'CheckedAvrTimer1Test.cpp','contract':'CheckedAvrTimer1ContractTest.cpp','gpio':'CheckedAvrGpioTest.cpp',
        'timer0':'CheckedAvrTimerTest.cpp','clock':'CheckedAvrClockCTest.cpp','ctor':'CheckedAvrArduinoDigitalTest.cpp'}
    executables={};maps={};client_objects={}
    def link(name,obj,overlays):
        exe=directory/(name+'.exe');mapfile=directory/(name+'.map');args=[obj,*overlays,*common,host,*[v for v in libraries if v!=host_name]]
        if compiler=='gcc':cmd=[cxx,*args,'-Wl,-Map,'+str(mapfile),'-o',exe]
        else:cmd=[cxx,'/nologo','/MD','/Fe'+str(exe),*args,'/link','/MAP:'+str(mapfile)]
        run(compiler+'-link-'+name,cmd,env);artifacts[str(exe)]=sha(exe);artifacts[str(mapfile)]=sha(mapfile);maps[name]=str(mapfile)
        return exe
    for name,filename in sources.items():
        obj=compile_file('client-'+name,ROOT/'core/test/core/mcu'/filename);client_objects[name]=obj;executables[name]=link(name,obj,overlay)
    executables['legacy']=link('legacy',client_objects['timer1'],[])
    marker='CheckedAvrGpioAdapter.cpp.obj';assert marker in Path(maps['legacy']).read_text(errors='replace')
    for name in sources:assert marker not in Path(maps[name]).read_text(errors='replace'),name
    save(directory/'build-state.json',dict(before=objects,after={f:sha(f) for f in objects},overlayObjects={str(f):sha(f) for f in overlay},
        hostArchive=str(host),hostArchiveSha256=sha(host),maps=maps,oldAdapterExcluded=True,negativeOldAdapterIncluded=True,
        sourceDelta=delta,referenceReport=str(path),coreCommonRecompiled=False,clientsCompiled=list(sources)))
    return executables
