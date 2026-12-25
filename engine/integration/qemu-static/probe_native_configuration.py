"""Reconfigure copied native sources offline and compare six frozen headers.
Full SDK provisioning, process/file closure and distribution remain open.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import time
from native_packet_sdk import packet,sdk_files,environment,save,sha
from native_configuration_graph import compare,compiler_records,fingerprint,generator_records,FROZEN_COMPILER_SIGNATURE


HEADERS = ('config-host.h','arm-softmmu-config-target.h','arm-softmmu-config-devices.h',
    'config-poison.h','qemu-version.h','qemu-options.def')


def file_hash(path):
    value = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda:stream.read(1024*1024),b''):
            value.update(chunk)
    return value.hexdigest()


def normalized(raw,source,build,sdk):
    for root,token in ((source,'@@SOURCE@@/native/src-module'),(build,'@@SOURCE@@/native/out-module'),(sdk,'@@SDK@@')):
        for prefix in (str(root).replace('\\','\\\\'),str(root),root.as_posix()):
            raw = re.sub(re.escape(prefix.encode()),lambda _:token.encode(),raw,flags=re.I)
    return raw


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('packet','sdk-root','output'):
        p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--python',type=Path,required=True)
    p.add_argument('--jobs',type=int,default=2)
    p.add_argument('--materialize-frozen-inputs',action='store_true')
    p.add_argument('--source-root',type=Path)
    p.add_argument('--configuration-profile',type=Path)
    a = p.parse_args()
    assert 1<=a.jobs<=2,'jobs must be between 1 and 2'
    recipe = packet(a.packet.resolve())
    assert recipe['version'] in (6,7,8)
    sdk = a.sdk_root.resolve()
    prerequisites = sdk_files(recipe,sdk)
    assert bool(a.source_root)==bool(a.configuration_profile),'explicit source and profile must be supplied together'
    old_build = None
    reference_inputs = {}
    if a.configuration_profile:
        profile = json.loads(a.configuration_profile.read_text())
        assert profile['schema']==1 and profile['nativeRecipeSha256']==(recipe['configuration']['parentRecipeSha256'] if recipe['version'] in (7,8) else sha(a.packet/'recipe.json'))
        assert profile['fdtResolved']=='internal'
        args = profile['configureArguments']
        old_source = a.source_root.resolve()
        reference_inputs[str(a.configuration_profile.resolve())] = sha(a.configuration_profile)
    else:
        old_build = Path(recipe['files']['fs/native/out-module/config-host.h']['origin']).parent
        old_source = old_build.parent/'src-module'
        config_log,old_meson_log = old_build/'config.log',old_build/'meson-logs/meson-log.txt'
        configured = next(line for line in config_log.read_text().splitlines() if line.startswith('# Configured with: '))
        args = shlex.split(configured.split(': ',1)[1])[1:]
        assert re.search(r'fdt support\s*:\s*internal',old_meson_log.read_text(errors='replace'))
        reference_inputs = {str(path):sha(path) for path in (config_log,old_meson_log)}
    assert args.count('--target-list=arm-softmmu')==1 and '--without-default-devices' in args
    args = [arg for arg in args if not arg.startswith('--python=')]
    assert not any('fdt=' in arg for arg in args)
    args += ['--disable-download','--enable-fdt=internal','--python='+a.python.resolve().as_posix()]
    bash = sdk.parent/'usr/bin/bash.exe'
    ninja = sdk/'bin/ninja.exe'
    assert all(path.is_file() for path in (bash,ninja,a.python))
    out = a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    source,build = out/'src',out/'out'
    inputs = {str(path.resolve()):sha(path) for path in (Path(__file__),Path(__file__).with_name('native_configuration_graph.py'),a.packet/'recipe.json',bash,ninja,a.python)}
    inputs.update(reference_inputs)
    original_files = {}
    for path in old_source.rglob('*'):
        relative = path.relative_to(old_source)
        if '.git' in relative.parts or '__pycache__' in relative.parts or path.suffix=='.pyc':
            continue
        if path.is_file():
            assert path.resolve().is_relative_to(old_source.resolve()),('source symlink escapes tree',str(relative))
            original_files[relative.as_posix()] = file_hash(path)
    save(out/'source-inputs.json',dict(source=str(old_source),files=original_files,
        gitAndBytecodeExcluded=True,sourceBodiesPublished=False))
    print('source inventory:',len(original_files),'files',flush=True)
    shutil.copytree(old_source,source,copy_function=shutil.copy2,ignore=shutil.ignore_patterns('.git','__pycache__','*.pyc'))
    for name,digest in original_files.items():
        assert file_hash(source/name)==digest,name
    overlaid = []
    selected_source_files = 0
    for name,row in recipe['files'].items():
        prefix = 'fs/native/src-module/'
        if name.startswith(prefix):
            selected_source_files += 1
            relative = name[len(prefix):]
            target = source/relative
            raw = (a.packet/name).read_bytes()
            for token,value in ((b'@@SOURCE@@/native/src-module',source.as_posix()),
                (b'@@SOURCE@@/native/out-module',build.as_posix()),(b'@@SDK@@',sdk.as_posix())):
                raw = raw.replace(token,value.encode())
            assert b'@@SOURCE@@' not in raw and b'@@OUTPUT@@' not in raw,'unhandled frozen source relocation'
            previous = file_hash(target) if target.is_file() else None
            if not target.is_file() or target.read_bytes()!=raw:
                assert a.materialize_frozen_inputs,('frozen source drift requires explicit materialization',name)
                target.parent.mkdir(parents=True,exist_ok=True)
                target.write_bytes(raw)
                overlaid.append(dict(path=relative,sourceSeedSha256=previous,frozenTemplateSha256=row['templateSha256'],materializedSha256=sha(target)))
            assert hashlib.sha256(normalized(target.read_bytes(),source,build,sdk)).hexdigest()==row['templateSha256'],name
    materialized_files = {path.relative_to(source).as_posix():file_hash(path) for path in source.rglob('*') if path.is_file()}
    save(out/'source-materialization.json',dict(passed=True,overlaid=overlaid,selectedSourceTemplates=selected_source_files,
        files=materialized_files,sourceSeedIsFrozenCompilationTree=not overlaid,originalSourceModified=False))
    print('frozen source materialization:',len(overlaid),'overlays;',selected_source_files,'templates checked',flush=True)
    build.mkdir()
    env = environment(sdk)
    env['PATH'] = ';'.join((str(sdk/'bin'),str(sdk.parent/'usr/bin'),str(Path(os.environ['SystemRoot'])/'System32'),str(Path(os.environ['SystemRoot']))))
    for name in ('PYTHONPATH','PYTHONHOME','CC','CXX','AR','CFLAGS','CXXFLAGS','CPPFLAGS','LDFLAGS','PKG_CONFIG_PATH','PKG_CONFIG_LIBDIR'):
        env.pop(name,None)
    env.update(MSYSTEM='UCRT64',MSYS2_PATH_TYPE='strict',CHERE_INVOKING='1',PYTHONNOUSERSITE='1',
        MAKEFLAGS='-j'+str(a.jobs),CMAKE_BUILD_PARALLEL_LEVEL=str(a.jobs))
    system_includes = ';'.join(((sdk/'include').as_posix(),sdk.as_posix()+'/bin/../include'))
    env['PKG_CONFIG_SYSTEM_INCLUDE_PATH'] = system_includes
    commands = []
    save(out/'launch.json',dict(inputs=inputs,configureArguments=args,source=str(source),build=str(build),sdk=str(sdk),
        offline=True,compilerJobsLimit=a.jobs,oldBuildArtifactsReused=False,pkgConfigSystemIncludePath=system_includes,
        explicitConfigurationProfile=bool(a.configuration_profile)))

    def run(label,command):
        log = out/(label+'.log')
        started = time.perf_counter()
        with log.open('wb') as stream:
            result = subprocess.run(list(map(str,command)),cwd=build,env=env,stdout=stream,stderr=subprocess.STDOUT)
        commands.append(dict(name=label,command=list(map(str,command)),returncode=result.returncode,
            log=log.name,logSha256=sha(log),elapsedSeconds=time.perf_counter()-started))
        save(out/'commands.json',commands)
        assert result.returncode==0,('configuration command failed; private log',str(log))
        print(label+' completed',flush=True)

    run('configure',[bash,'--noprofile','--norc',source/'configure',*args])
    run('headers',[ninja,'-j',str(a.jobs),'config-poison.h','qemu-version.h','qemu-options.def'])
    comparisons = []
    for name in HEADERS:
        path = build/name
        table=recipe['configuration']['headers'] if recipe['version'] in (7,8) else recipe['files']
        expected = table['fs/native/out-module/'+name]['templateSha256']
        digest = hashlib.sha256(normalized(path.read_bytes(),source,build,sdk)).hexdigest()
        comparisons.append(dict(name=name,actualSha256=sha(path),templateSha256=digest,expectedTemplateSha256=expected,
            bytesEqualAfterPathTokens=digest==expected,bytes=path.stat().st_size))
    save(out/'header-comparisons.json',comparisons)
    assert all(row['bytesEqualAfterPathTokens'] for row in comparisons),'configuration header templates differ'
    for name,digest in materialized_files.items():
        assert file_hash(source/name)==digest,('materialized source was modified by configure',name)
    for name,digest in original_files.items():
        assert file_hash(old_source/name)==digest,('original source changed',name)
    for name,digest in {**inputs,**prerequisites}.items():
        assert sha(name)==digest,name
    meson_log = (build/'meson-logs/meson-log.txt').read_text(errors='replace')
    assert 'Version: 1.5.0' in meson_log
    buildsystem = json.loads((build/'meson-info/intro-buildsystem_files.json').read_text())
    forbidden = [old_source]+([old_build] if old_build else [])
    old_dependencies = [name for name in buildsystem if any(str(path).replace('\\','/').lower() in name.replace('\\','/').lower() for path in forbidden)]
    assert not old_dependencies,('old build/source retained in Meson input graph',old_dependencies)
    if recipe['version']==8:
        records=compiler_records(json.loads((build/'compile_commands.json').read_text()),source,build,sdk,True)
        signature=fingerprint(records)
        assert len(records)==2090 and signature==recipe['metadata']['compilerSignature']['normalizedSha256']==FROZEN_COMPILER_SIGNATURE,'fresh compiler descriptors differ'
        save(out/'compiler-descriptors.json',records)
        plan=json.loads((a.packet/'generator-plan.json').read_text())
        generators=generator_records((build/'build.ninja').read_text(),source,build,sdk,plan['targets'])
        assert generators==plan['commands'],'fresh generator descriptors differ'
        save(out/'generator-descriptors.json',generators)
        graph=dict(allCommandsEqual=True,matchingCommands=2090,compilerFlagsDropped=False,normalizedSha256=signature,
            sourceCompilerDescriptorsSha256=sha(build/'compile_commands.json'),sourceNinjaSha256=sha(build/'build.ninja'))
    else:
        graph = compare(json.loads((a.packet/'fs/native/out-module/compile_commands.json').read_text()),
            json.loads((build/'compile_commands.json').read_text()),source,build,sdk)
    save(out/'compile-graph.json',graph)
    assert graph['allCommandsEqual'],'Meson compiler graph differs; inspect compile-graph.json'
    save(out/'report.json',dict(passed=True,inputs=inputs,prerequisites=prerequisites,commands=commands,
        comparisons=comparisons,allSixHeaderTemplatesEqual=all(row['bytesEqualAfterPathTokens'] for row in comparisons),
        originalSourceFiles=len(original_files),sourceInventory=str(out/'source-inputs.json'),sourceInventorySha256=sha(out/'source-inputs.json'),
        sourceMaterialization=str(out/'source-materialization.json'),sourceMaterializationSha256=sha(out/'source-materialization.json'),
        frozenSourceTemplatesChecked=selected_source_files,frozenSourcesOverlaid=len(overlaid),sourceSeedIsFrozenCompilationTree=not overlaid,
        mesonVersion='1.5.0',mesonBuildsystemFiles=buildsystem,oldSourceOrBuildInMesonGraph=False,
        compileGraph=str(out/'compile-graph.json'),compileGraphSha256=sha(out/'compile-graph.json'),allMesonCompilerCommandsEqual=True,
        freshGeneratorCommandsMatched=287 if recipe['version']==8 else None,
        generatorDescriptors=str(out/'generator-descriptors.json') if recipe['version']==8 else None,
        generatorDescriptorsSha256=sha(out/'generator-descriptors.json') if recipe['version']==8 else None,
        explicitConfigurationProfile=bool(a.configuration_profile),configurationRecipeOriginsDereferenced=not bool(a.configuration_profile),
        pkgConfigSystemIncludePath=system_includes,
        offline=True,oldBuildArtifactsReused=False,compilerJobsLimit=a.jobs,
        nativeProviderRebuilt=False,fullSdkProvisioned=False,processAndFileClosureProved=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,headerComparisons=6,allSixHeaderTemplatesEqual=all(row['bytesEqualAfterPathTokens'] for row in comparisons))),flush=True)


if __name__ == '__main__':
    main()
