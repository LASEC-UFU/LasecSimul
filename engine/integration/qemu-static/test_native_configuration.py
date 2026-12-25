"""Check configuration headers, full compiler descriptors and rejection cases.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import shlex
import subprocess
import sys
from native_configuration_graph import compare
from probe_native_configuration import normalized,HEADERS
from native_packet_sdk import save,sha


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('configuration','packet','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a = p.parse_args()
    config = a.configuration.resolve()
    report = json.loads((config/'report.json').read_text())
    assert report['passed'] and report['allSixHeaderTemplatesEqual'] and report['allMesonCompilerCommandsEqual']
    assert report['explicitConfigurationProfile'] and not report['configurationRecipeOriginsDereferenced']
    launch = json.loads((config/'launch.json').read_text())
    source,build,sdk = (Path(launch[name]) for name in ('source','build','sdk'))
    old_file = a.packet/'fs/native/out-module/compile_commands.json'
    new_file = build/'compile_commands.json'
    old,new = json.loads(old_file.read_text()),json.loads(new_file.read_text())
    out = a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    paths = [Path(__file__),Path(__file__).with_name('native_configuration_graph.py'),
        Path(__file__).with_name('probe_native_configuration.py'),config/'report.json',config/'compile-graph.json',old_file,new_file]
    inputs = {str(path.resolve()):sha(path) for path in paths}
    assert sha(config/'compile-graph.json')==report['compileGraphSha256']
    positive = compare(old,new,source,build,sdk)
    assert positive['allCommandsEqual'] and positive['matchingCommands']==2090
    assert positive==json.loads((config/'compile-graph.json').read_text()),'restricted output mapping changed the actual graph result'
    save(out/'verified-compile-graph.json',positive)
    cases = []

    def record(name,**data):
        cases.append(dict(name=name,passed=True,**data))
        save(out/'cases.json',cases)

    for name in HEADERS:
        path = build/name
        raw = path.read_bytes()
        expected = next(row['expectedTemplateSha256'] for row in report['comparisons'] if row['name']==name)
        assert hashlib.sha256(normalized(raw,source,build,sdk)).hexdigest()==expected
        altered = bytes([raw[0]^1])+raw[1:]
        assert hashlib.sha256(normalized(altered,source,build,sdk)).hexdigest()!=expected
        inputs[str(path)] = sha(path)
        record('changed-header-'+name,rejected=True)
    for label in ('extra-include','include-order','macro-value','source-file','removed-source-group','duplicate-source-group'):
        changed = copy.deepcopy(new)
        if label=='source-file':
            changed[0]['file'] += '.changed'
        elif label=='removed-source-group':
            changed.pop()
        elif label=='duplicate-source-group':
            changed.append(copy.deepcopy(changed[0]))
        else:
            args = shlex.split(changed[0]['command'])
            if label=='extra-include':
                args.insert(1,'-Iunexpected/header/path')
            elif label=='macro-value':
                args.insert(1,'-DCONFIGURATION_CONTROL=2')
            else:
                indices = [i for i,arg in enumerate(args) if arg.startswith('-I')]
                first,second = next((x,y) for x in indices for y in indices if x<y and args[x]!=args[y])
                args[first],args[second] = args[second],args[first]
            changed[0]['command'] = shlex.join(args)
        try:
            result = compare(old,changed,source,build,sdk)
        except AssertionError:
            assert label=='duplicate-source-group'
        else:
            assert not result['allCommandsEqual'],label
        record(label,rejected=True)
    # Object names may change with relocation, but a macro that happens to
    # contain an object name is a compiler input and must not be rewritten.
    toy_old = [dict(directory='@@SOURCE@@/native/out-module',file='../src-module/control.c',output='before.obj',
        command='cc -c ../src-module/control.c -o before.obj -MF before.obj.d -MQ before.obj')]
    toy_new = [dict(directory=str(build),file='../src/control.c',output='after.obj',
        command='cc -c ../src/control.c -o after.obj -MF after.obj.d -MQ after.obj')]
    assert compare(toy_old,toy_new,source,build,sdk)['allCommandsEqual']
    record('object-output-relocation',accepted=True)
    toy_old[0]['command'] += ' -DOBJECT_NAME=before.obj'
    toy_new[0]['command'] += ' -DOBJECT_NAME=after.obj'
    assert not compare(toy_old,toy_new,source,build,sdk)['allCommandsEqual']
    record('object-name-inside-macro',rejected=True)
    profile_file = next(Path(name) for name in report['inputs'] if Path(name).name.startswith('lqemu-native-configuration-profile-'))
    profile = json.loads(profile_file.read_text())
    python = next(arg.split('=',1)[1] for arg in launch['configureArguments'] if arg.startswith('--python='))
    script = Path(__file__).with_name('probe_native_configuration.py')
    base = [sys.executable,str(script),'--packet',str(a.packet),'--sdk-root',str(sdk),'--python',python,
        '--source-root',str(source),'--configuration-profile',str(profile_file)]
    commands = []
    for label in ('jobs-0','jobs-3','missing-profile-pair','wrong-profile-fingerprint','wrong-fdt-choice'):
        target = out/(label+'-absent')
        command = base+['--output',str(target)]
        if label.startswith('jobs-'):
            command += ['--jobs',label[-1]]
        elif label=='missing-profile-pair':
            index = command.index('--configuration-profile')
            del command[index:index+2]
        else:
            changed = copy.deepcopy(profile)
            if label=='wrong-profile-fingerprint':
                changed['nativeRecipeSha256']='0'*64
            else:
                changed['fdtResolved']='system'
            changed_profile = out/(label+'.json')
            save(changed_profile,changed)
            command[command.index('--configuration-profile')+1] = str(changed_profile)
        log = out/(label+'.log')
        with log.open('wb') as stream:
            done = subprocess.run(command,stdout=stream,stderr=subprocess.STDOUT,timeout=60)
        assert done.returncode!=0 and not target.exists(),label
        commands.append(dict(name=label,command=command,returncode=done.returncode,log=log.name,logSha256=sha(log)))
        record(label,rejected=True,outputAbsent=True)
    for name,digest in inputs.items():
        assert sha(name)==digest,name
    save(out/'report.json',dict(passed=True,inputs=inputs,cases=cases,commands=commands,
        mesonCompilerCommandsChecked=2090,configurationHeadersChecked=6,restrictedOutputIdentifierMapping=True,
        includeOrderAndMacroValuesPreserved=True,nativeProviderRebuilt=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,cases=len(cases),compilerCommands=2090,configurationHeaders=6)),flush=True)


if __name__ == '__main__':
    main()
