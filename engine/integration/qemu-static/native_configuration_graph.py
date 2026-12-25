"""Compare full Meson compile descriptors without hiding search-path changes.
Only relocation and object/dependency output identifiers are canonicalized.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from collections import Counter
import hashlib
import json
from pathlib import PurePosixPath
import re
import shlex

FROZEN_COMPILER_SIGNATURE = '8000d657451d7daa6c25889f356dbc9319ce3e030230a2d91319b098482c704f'


def fingerprint(value):
    return hashlib.sha256(json.dumps(value,sort_keys=True,separators=(',',':')).encode()).hexdigest()


def normalize(value,source,build,sdk,fresh):
    value = value.replace('\\','/')
    if not fresh:
        return value
    for path,token in ((source,'@@SOURCE@@/native/src-module'),(build,'@@SOURCE@@/native/out-module')):
        value = re.sub(re.escape(path.as_posix()),lambda _:token,value,flags=re.I)
    value = value.replace('../src/','../src-module/')
    if value.endswith('../src'):
        value = value[:-6]+'../src-module'
    for prefix in (sdk.as_posix()+'/bin/../',sdk.as_posix()+'/'):
        value = re.sub(re.escape(prefix),lambda _:'@@SDK@@/',value,flags=re.I)
    return value


def compiler_arguments(row,source,build,sdk,fresh):
    argv = shlex.split(row['command'])
    result = []
    identifiers = {row['output']:'@@OBJECT@@',row['output']+'.d':'@@OBJECT@@.d'}
    selectors = ('-o','-MF','-MQ','-MT')
    for index,value in enumerate(argv):
        if index and argv[index-1] in selectors:
            assert value in identifiers,('unrecognized object/dependency output',value)
            value = identifiers[value]
        else:
            for selector in selectors:
                suffix = value[len(selector):] if value.startswith(selector) else ''
                if suffix in identifiers:
                    value = selector+identifiers[suffix]
                    break
        result.append(normalize(value,source,build,sdk,fresh))
    return result


def compiler_records(rows,source,build,sdk,fresh):
    result = []
    seen = set()
    for row in rows:
        name = normalize(row['file'],source,build,sdk,fresh)
        directory = str(PurePosixPath(row['output'].replace('\\','/')).parent)
        key = name,directory
        assert key not in seen,('ambiguous source/target group',key)
        seen.add(key)
        result.append(dict(source=name,targetDirectory=directory,
            directory=normalize(row['directory'],source,build,sdk,fresh),arguments=compiler_arguments(row,source,build,sdk,fresh)))
    return sorted(result,key=lambda row:(row['source'],row['targetDirectory']))


def generator_records(text,source,build,sdk,targets):
    main,auxiliary = [],[]
    for line in text.splitlines():
        if not line.startswith(' COMMAND = '):
            continue
        parts = [normalize(value,source,build,sdk,True) for value in shlex.split(line.split(' = ',1)[1])]
        if any('qapi-gen.py' in value for value in parts) and parts[-1]=='../src-module/qapi/qapi-schema.json':
            main.append(dict(kind='qapi',arguments=parts[1:]))
        elif any('tracetool.py' in value for value in parts) and 'fs/native/out-module/'+parts[-1] in targets:
            main.append(dict(kind='trace',arguments=parts[1:]))
        capture = '--capture' in parts
        if capture:
            output = parts[parts.index('--capture')+1]
            args = parts[parts.index('--')+2:]
        else:
            args = parts[1:]
            output = args[-1] if any('decodetree.py' in value for value in args) else args[1] if len(args)>1 else ''
        if 'fs/native/out-module/'+output not in targets or output.startswith(('qapi/','trace/')):
            continue
        script = args[0]
        kind = 'decoder' if 'decodetree.py' in script else 'keymap' if 'keymap-gen' in script else 'gdb-xml' if 'feature_to_c.py' in script else 'block'
        auxiliary.append(dict(kind=kind,arguments=args,output=output,capture=capture))
    assert len(main)==259 and len(auxiliary)==28
    assert len({row['output'] for row in auxiliary})==28
    return main+auxiliary


def compare(old,new,source,build,sdk):
    def mapping(rows,fresh):
        result = {}
        for row in rows:
            name = normalize(row['file'],source,build,sdk,fresh)
            directory = str(PurePosixPath(row['output'].replace('\\','/')).parent)
            key = name,directory
            assert key not in result,('ambiguous source/target group',key)
            result[key] = row
        return result

    before,after = mapping(old,False),mapping(new,True)
    missing = sorted(set(before)-set(after))
    added = sorted(set(after)-set(before))
    results = []
    deltas = Counter()
    for key in sorted(set(before)&set(after)):
        a,b = compiler_arguments(before[key],source,build,sdk,False),compiler_arguments(after[key],source,build,sdk,True)
        directory_equal = normalize(before[key]['directory'],source,build,sdk,False)==normalize(after[key]['directory'],source,build,sdk,True)
        equal = directory_equal and a==b
        only_extra_sdk_include = directory_equal and a==[value for value in b if value!='-I@@SDK@@/include'] and a!=b
        for value in (Counter(b)-Counter(a)).elements():
            deltas['added '+value] += 1
        for value in (Counter(a)-Counter(b)).elements():
            deltas['removed '+value] += 1
        results.append(dict(source=key[0],targetDirectory=key[1],argumentsEqual=a==b,directoryEqual=directory_equal,
            extraSdkRootIncludeOnly=only_extra_sdk_include,equal=equal))
    return dict(oldEntries=len(old),newEntries=len(new),missingSourceGroups=missing,addedSourceGroups=added,
        sourceGroupsEqual=not missing and not added,matchingCommands=sum(row['equal'] for row in results),
        allCommandsEqual=not missing and not added and all(row['equal'] for row in results),
        differences=dict(sorted(deltas.items())),groups=results,
        objectOutputNamesCanonicalized=True,compilerFlagsDropped=False)
