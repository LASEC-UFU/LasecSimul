"""Test configured replay preflights and independent header-content gates.
The complete positive configure/build/corpus is a separate sequential stage.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import shutil
import subprocess
import sys
from native_packet_sdk import packet,sha,save
from native_configured_recipe import HEADERS,header_templates
from probe_native_configuration import normalized


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('packet','sdk-root','configuration','configuration-sdk-root','configuration-python','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a = p.parse_args()
    original = a.packet.resolve()
    recipe = packet(original)
    assert recipe['version'] in (7,8)
    original_files = {path.relative_to(original).as_posix():sha(path) for path in original.rglob('*') if path.is_file()}
    out = a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    inputs = {str(path.resolve()):sha(path) for path in (Path(__file__),original/'recipe.json',a.configuration/'report.json')}
    for name in ('native_configured_recipe.py','native_packet_sdk.py','probe_native_configuration.py','native_configuration_graph.py'):
        path=Path(__file__).with_name(name).resolve();inputs[str(path)]=sha(path)
    cases,commands = [],[]

    def clone(label):
        root = out/label
        shutil.copytree(original,root,copy_function=shutil.copy2)
        return root

    def run(label,command,success=False,marker=None,absent=None):
        log = out/(label+'.log')
        with log.open('wb') as stream:
            done = subprocess.run(list(map(str,command)),stdout=stream,stderr=subprocess.STDOUT,timeout=120)
        assert (done.returncode==0)==success,label
        assert marker is None or marker in log.read_bytes(),label
        assert absent is None or not absent.exists(),label
        commands.append(dict(name=label,command=list(map(str,command)),returncode=done.returncode,log=log.name,logSha256=sha(log)))
        cases.append(dict(name=label,passed=True,rejected=not success,outputAbsent=bool(absent)))
        save(out/'cases.json',cases)

    relocated = clone('relocated packet with spaces')
    cache = relocated/'__pycache__'
    cache.mkdir()
    for name in ('native_generators','native_configured_recipe','native_configuration_graph'):
        (cache/(name+'.cpython-%d%d.pyc'%sys.version_info[:2])).write_bytes(b'deliberately invalid bytecode cache\n')
    run('relocated-verify',[sys.executable,relocated/'replay.py','verify','--packet',relocated,'--sdk-root',a.sdk_root],
        success=True,marker=b'packet and SDK verified')

    def build(root,label):
        return [sys.executable,root/'replay.py','build','--packet',root,'--sdk-root',a.sdk_root,
            '--output',out/(label+'-absent'),'--configuration-source-root',a.configuration/'src',
            '--configuration-sdk-root',a.configuration_sdk_root,'--configuration-python',a.configuration_python,
            '--configuration-work-root',out/(label+'-configuration-absent'),'--jobs','2']

    for label in ('optimized-python','jobs-0','jobs-3','missing-configuration-source-root','configuration-work-whitespace'):
        command = build(relocated,label)
        if label=='optimized-python':
            command.insert(1,'-O')
        elif label.startswith('jobs-'):
            command[-1]=label[-1]
        elif label=='configuration-work-whitespace':
            command[command.index('--configuration-work-root')+1] = out/'work root with spaces'
        else:
            index=command.index('--configuration-source-root')
            del command[index:index+2]
        run(label,command,absent=out/(label+'-absent'))
    for label,filename in (('changed-profile','configuration-profile.json'),('changed-evidence','configuration-evidence.zip'),
        ('changed-parent','configuration-parent-recipe.json'),('changed-configuration-tool','probe_native_configuration.py')):
        changed = clone(label)
        file = changed/filename
        file.write_bytes(file.read_bytes()+b'\n')
        run(label,build(changed,label),absent=out/(label+'-absent'))
    seeded = clone('reintroduced-header')
    original_parent = json.loads((original/'configuration-parent-recipe.json').read_text())
    # Add an undeclared header too: physical snapshots are forbidden, even
    # when the file table would otherwise ignore the extra input.
    key = 'fs/native/out-module/config-host.h'
    target = seeded/key
    target.parent.mkdir(parents=True,exist_ok=True)
    target.write_bytes(b'deliberately seeded header\n')
    run('reintroduced-header',build(seeded,'reintroduced-header'),marker=b'configuration snapshot present',absent=out/'reintroduced-header-absent')
    tiny_source = out/'changed-source'
    tiny_source.mkdir()
    (tiny_source/'VERSION').write_text('changed\n')
    command = build(relocated,'changed-source-inventory')
    command[command.index('--configuration-source-root')+1] = tiny_source
    run('changed-source-inventory',command,marker=b'configuration source inventory changed',absent=out/'changed-source-inventory-absent')
    fake_python = out/'wrong-python.exe'
    fake_python.write_bytes(b'not a Python runtime\n')
    command = build(relocated,'changed-python-runtime')
    command[command.index('--configuration-python')+1] = fake_python
    run('changed-python-runtime',command,marker=b'configuration runtime fingerprint changed',absent=out/'changed-python-runtime-absent')
    fixture = out/'header-fixture'
    fixture.mkdir()
    upstream=json.loads((a.configuration/'report.json').read_text())
    if recipe['version']==8:
        from native_configuration_graph import generator_records,fingerprint
        original_launch=json.loads((a.configuration/'launch.json').read_text())
        original_source,original_build=Path(original_launch['source']),Path(original_launch['build'])
        plan=json.loads((original/'generator-plan.json').read_text())
        records=generator_records((original_build/'build.ninja').read_text(),original_source,original_build,a.configuration_sdk_root.resolve(),plan['targets'])
        assert records==plan['commands']
        save(fixture/'generator-descriptors.json',records)
        upstream.update(freshGeneratorCommandsMatched=287,generatorDescriptors=str(fixture/'generator-descriptors.json'),generatorDescriptorsSha256=sha(fixture/'generator-descriptors.json'))
        old_graph=json.loads(Path(upstream['compileGraph']).read_text())
        old_graph['normalizedSha256']=recipe['metadata']['compilerSignature']['normalizedSha256']
        save(fixture/'compile-graph.json',old_graph)
        upstream.update(compileGraph=str(fixture/'compile-graph.json'),compileGraphSha256=sha(fixture/'compile-graph.json'))
    save(fixture/'report.json',upstream)
    launch = json.loads((a.configuration/'launch.json').read_text())
    old_source,old_build = Path(launch['source']),Path(launch['build'])
    new_source,new_build = fixture/'src',fixture/'out'
    new_build.mkdir()
    launch.update(source=str(new_source),build=str(new_build))
    save(fixture/'launch.json',launch)
    for name in HEADERS:
        raw = normalized((old_build/name).read_bytes(),old_source,old_build,a.configuration_sdk_root.resolve())
        for token,value in ((b'@@SOURCE@@/native/src-module',new_source.as_posix()),
            (b'@@SOURCE@@/native/out-module',new_build.as_posix()),(b'@@SDK@@',a.configuration_sdk_root.resolve().as_posix())):
            raw=raw.replace(token,value.encode())
        (new_build/name).write_bytes(raw)
    assert len(header_templates(fixture,recipe,a.configuration_sdk_root.resolve()))==6
    cases.append(dict(name='derived-headers-positive',passed=True,rejected=False))
    for name in HEADERS:
        path = new_build/name
        raw = path.read_bytes()
        path.write_bytes(bytes([raw[0]^1])+raw[1:])
        try:
            header_templates(fixture,recipe,a.configuration_sdk_root.resolve())
        except AssertionError as error:
            assert 'configured header differs' in str(error)
        else:
            raise AssertionError('altered configured header accepted: '+name)
        path.write_bytes(raw)
        cases.append(dict(name='altered-derived-header-'+name,passed=True,rejected=True))
    for filename in ('native_configured_recipe.py','native_configuration_driver.py'):
        run('standalone-optimized-'+filename,[sys.executable,'-O',relocated/filename],marker=b'verification requires Python without -O')
    assert original_files=={path.relative_to(original).as_posix():sha(path) for path in original.rglob('*') if path.is_file()}
    for name,digest in inputs.items():
        assert sha(name)==digest,name
    save(out/'cases.json',cases)
    save(out/'report.json',dict(passed=True,inputs=inputs,cases=cases,commands=commands,relocatedPacket=str(relocated),
        packetUnchangedIncludingFileSet=True,headerSnapshotsAbsentFromInputTable=True,
        generatedHeaderContentGateChecked=True,fullSourceConfigurationRerun=False,nativeProviderRebuilt=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,cases=len(cases))),flush=True)


if __name__=='__main__':
    main()
