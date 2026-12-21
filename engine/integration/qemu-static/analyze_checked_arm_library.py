"""Audit immutable-object DLL composition and the external MSVC ABI client.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import zipfile
import xml.etree.ElementTree as ET


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('library','client','preserved','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();assert not args.output.exists()
    inputs={str(Path(__file__).resolve()):sha(__file__)}

    def bind(path):
        path=Path(path);inputs[str(path)]=sha(path);return path

    def load(path):
        report=json.loads(bind(path).read_text());folder=path.with_suffix('')
        manifest=json.loads(bind(folder/'prebuild-sources.json').read_text())
        members=json.loads(bind(folder/'prebuild-source-members.json').read_text())
        assert report['passed'] and manifest==report['sourceBindings'] and set(manifest)==set(members)
        with zipfile.ZipFile(bind(folder/'prebuild-sources.zip')) as archive:
            assert set(archive.namelist())==set(members.values())
            for name,digest in manifest.items():
                assert sha(name)==digest,name
                assert hashlib.sha256(archive.read(members[name])).hexdigest()==digest
        return report,folder

    library,folder=load(args.library)
    assert sha(bind(library['dll']))==library['dllSha256']
    assert sha(bind(folder/'checked-arm.map'))==library['linkMapSha256']
    assert sha(bind(folder/'library-profile.obj'))==library['profileObjectSha256']
    before=json.loads(bind(folder/'prelink-objects.json').read_text())
    assert before==library['objectBindings']
    for path,digest in before.items():assert sha(bind(path))==digest
    required={'lq_cpu_engine','lq_cpu_engine_checked'}
    assert required<=set(library['exports'])
    assert all(n in required or n.startswith(('pixman_','_pixman_internal_only_','slirp_')) or
               n=='lqemu_static_registry_count' for n in library['exports'])
    assert 'lqemu_main' not in library['exports']
    objdump=Path(library['compiler']).with_name('objdump.exe');bind(objdump)
    actual=subprocess.check_output([str(objdump),'-p',library['dll']]).decode(errors='replace')
    table=actual.split('[Ordinal/Name Pointer] Table',1)[1].split('\n\n',1)[0]
    exported=re.findall(r'^\s*\[\s*\d+\]\s+(?:\+base\[\s*\d+\]\s+\w+\s+)?(\S+)\s*$',table,re.M)
    assert exported==library['exports']
    link=library['linkCommand']
    assert '-shared' in link and '-Wl,--wrap=getenv' in link and '-Wl,--wrap=__imp_getenv' in link
    assert not any('wrap='+n in arg for arg in link for n in ('tcg_cpu_exec','g_free','qemu_thread_create','vmstate_load_state'))
    response=(folder/'checked-arm.rsp').read_text()
    assert library['excludedFixture'] not in response and library['excludedLegacyWrapper'] not in response
    assert 'library-profile.obj' in response
    candidate=next(Path(p) for p in library['sourceBindings'] if p.endswith('arm-public-final-final.json'))
    assert sha(bind(candidate))==library['sourceCandidateSha256']
    gate=json.loads(candidate.read_text());assert gate['passed'] and gate['publicEngine']
    assert gate['baseIdentity']==library['baseIdentity']
    for command in gate['commands'][1:]:
        obj=command[command.index('-o')+1]
        assert obj in before and before[obj]==sha(obj)
    client,client_folder=load(args.client)
    project=Path(client['buildCommand'][2])/'cpu_checked_dll_client.vcxproj'
    tree=ET.fromstring(bind(project).read_bytes())
    assert any(n.tag.endswith('PlatformToolset') and n.text=='v143' for n in tree.iter())
    links=[n.text or '' for n in tree.iter() if n.tag.endswith('AdditionalDependencies')]
    assert not any('qemu' in text.lower() or 'lqemu' in text.lower() for text in links)
    assert client['dllSha256']==library['dllSha256'] and sha(bind(client['executable']))==client['executableSha256']
    runs=client['runs'];assert len(runs)==9
    assert {(r['clock'],r['hostileEnvironment'],r['mode']) for r in runs}=={
        ('legacy',False,'normal'),('legacy',True,'normal'),('rational',False,'normal'),('rational',True,'normal'),
        ('rational',False,'fractional'),('rational',True,'fractional'),
        ('legacy',False,'reject'),('rational',False,'reject'),('rational',False,'missing-library')}
    for index,run in enumerate(runs):
        assert run['passed'] and not run['timedOut']
        assert sha(bind(client_folder/f'case-{index}.log'))==run['logSha256']
        if run['mode']=='missing-library':assert run['returncode']==2 and 'DLL load failed:' in run['output']
        elif run['mode']=='reject':assert not run['returncode'] and 'preserved=1 guest=0' in run['output']
        else:
            assert not run['returncode']
            assert 'guest=39 mmio=2 systick=1 idle=bounded snapshot=1 handleCleared=1 abi=32/40/176' in run['output']
            for receipt in ('RCU callbacks drained and thread joined; pending=0',
                            'TCG executable cache released bytes=', 'TCG contexts released contexts=1'):
                assert receipt in run['output']
            assert 'RCU recursive drain selftest' not in run['output']
    preserved=json.loads(bind(args.preserved).read_text());assert len(preserved)==5
    for entry in preserved:assert sha(bind(entry['path']))==entry['sha256']
    result=dict(passed=True,abi_cases=6,descriptor_refusals=2,loader_refusals=1,
                reused_objects=len(before),exports=len(library['exports']),inputs=inputs,
                scope='Experimental GNU DLL loaded by public-header-only MSVC client; fixed lifecycle profile and unchanged native objects/reference; Core integration, owned queue, global-root unload, licensing and full stages remain open')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps({k:v for k,v in result.items() if k!='inputs'},indent=2))


if __name__=='__main__':main()
