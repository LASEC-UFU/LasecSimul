"""Compare full Meson compile descriptors without hiding search-path changes.
Only relocation and object/dependency output identifiers are canonicalized.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from collections import Counter
from pathlib import PurePosixPath
import re
import shlex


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
        def arguments(row,fresh):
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
        a,b = arguments(before[key],False),arguments(after[key],True)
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
