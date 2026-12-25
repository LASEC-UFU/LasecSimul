"""Test linked-notice parsing, source resolution and archive ambiguity guards.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import sys
from native_packet_sdk import sha,save
from audit_linked_notices import map_members,unit_source,selected_listing,coff_metadata,extract_sdk_member
from native_packet_sdk import environment


def main():
    assert __debug__
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--legacy-python',type=Path,required=True)
    parser.add_argument('--sdk-root',type=Path,required=True)
    args=parser.parse_args()
    root=args.output.resolve();root.mkdir(parents=True,exist_ok=False)
    tool=Path(__file__).with_name('audit_linked_notices.py')
    inputs={str(path.resolve()):sha(path) for path in (tool,Path(__file__))}
    header='Archive member included to satisfy reference by file (symbol)\n\n'
    archive=root/'library with spaces.a'
    line=str(archive)+'(owned.obj)\n'
    text=header+line+'                              owned-reference.obj (symbol)\n\nMemory Configuration\n'
    assert map_members(text)==[(archive,'owned.obj')]
    rows=[dict(case='map-spaced-path',passed=True)]
    for label,body in (('duplicate-map-member',header+line+line+'Memory Configuration\n'),
        ('empty-map',header+'Memory Configuration\n'),('missing-map-boundary',header+line)):
        try:map_members(body)
        except (AssertionError,ValueError):pass
        else:raise AssertionError(label+' accepted')
        rows.append(dict(case=label,passed=True))
    cwd=root/'compile';cwd.mkdir()
    source=root/'sources/owned.c';source.parent.mkdir();source.write_bytes(b'/* owned fixture */\n')
    assert unit_source(dict(command=['cc','-c','../sources/owned.c'],cwd=str(cwd),resource=False))==source
    rows.append(dict(case='relative-compiler-source',passed=True))
    resource=root/'sources/owned.rc';resource.write_bytes(b'/* owned fixture */\n')
    assert unit_source(dict(command=['windres','-i',str(resource)],cwd=str(cwd),resource=True))==resource
    rows.append(dict(case='resource-source',passed=True))
    selected_listing(b'owned.obj\nlong-name.obj\n',{'owned.obj','long-name.obj'})
    rows.append(dict(case='archive-members-present',passed=True))
    for label,body,names in (('duplicate-archive-member',b'owned.obj\nowned.obj\n',{'owned.obj'}),
        ('missing-archive-member',b'owned.obj\n',{'missing.obj'})):
        try:selected_listing(body,names)
        except AssertionError:pass
        else:raise AssertionError(label+' accepted')
        rows.append(dict(case=label,passed=True))
    raw=bytearray(60);struct.pack_into('<HH',raw,0,0x8664,1);raw[20:28]=b'.idata$5'
    assert coff_metadata(bytes(raw))==dict(format='COFF',sections=['.idata$5'])
    rows.append(dict(case='coff-import-sections',passed=True))
    raw=bytearray(20);struct.pack_into('<HHHH',raw,0,0,0xffff,0,0x8664)
    assert coff_metadata(bytes(raw))['format']=='short-import'
    rows.append(dict(case='short-import-format',passed=True))
    sdk=args.sdk_root.resolve()
    inputs[str(sdk/'bin/ar.exe')]=sha(sdk/'bin/ar.exe')
    raw=bytearray(64);struct.pack_into('<HHIIIHH',raw,0,0x8664,1,0,0,0,0,0)
    raw[20:28]=b'.data\0\0\0';struct.pack_into('<II',raw,36,4,60)
    struct.pack_into('<I',raw,56,0xc0000040);raw[60:64]=b'\0\n\r\n'
    object_file=root/'owned-binary.obj';object_file.write_bytes(raw)
    archive_file=root/'owned-binary.a'
    done=subprocess.run([str(sdk/'bin/ar.exe'),'qcS',str(archive_file),str(object_file)],
        cwd=root,env=environment(sdk),capture_output=True)
    assert done.returncode==0
    extracted=extract_sdk_member(archive_file,object_file.name,sdk,root/'binary-extraction')
    assert extracted==bytes(raw)
    rows.append(dict(case='binary-LF-preservation',passed=True,sha256=sha(object_file)))
    try:extract_sdk_member(archive_file,'../owned-binary.obj',sdk,root/'escape-extraction')
    except AssertionError:pass
    else:raise AssertionError('member escape accepted')
    assert not (root/'escape-extraction').exists()
    rows.append(dict(case='archive-member-path-escape',passed=True))
    for label,python,options,expected in (('optimized-python',Path(sys.executable),['-O'],'verification requires Python without -O'),
        ('old-python',args.legacy_python,[],'Python 3.14+ with stdlib zstd is required')):
        destination=root/(label+'-audit')
        done=subprocess.run([str(python),'-B',*options,str(tool),'--output',str(destination)],capture_output=True)
        (root/(label+'.log')).write_bytes(done.stdout+done.stderr)
        assert done.returncode!=0 and expected.encode() in done.stderr and not destination.exists()
        rows.append(dict(case=label,passed=True,logSha256=sha(root/(label+'.log'))))
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(root/'report.json',dict(passed=True,inputs=inputs,cases=rows,thirdPartyFixturesUsed=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,controls=len(rows))))


if __name__=='__main__':main()
