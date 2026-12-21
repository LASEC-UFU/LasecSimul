"""Link the checked ARM provider DLL from verified immutable native objects.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[3]


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('build','candidate','acceptance','inventory','dist','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args = parser.parse_args()
    base = args.build.resolve()
    candidate = json.loads(args.candidate.read_text())
    accepted = json.loads(args.acceptance.read_text())
    inventory = json.loads(args.inventory.read_text())
    assert candidate['passed'] and candidate['publicEngine'] and candidate['control']=='normal'
    assert not candidate['publicFailures'] and not candidate['publicHz'] and not candidate['runtimeNoAssertions']
    assert all(r['passed'] and not r['timedOut'] and not r['returncode'] for r in candidate['runs'])
    assert accepted['passed'] and sha(args.inventory)==accepted['inventorySha256']==candidate['inventorySha256']
    identity = {name:sha(base/name) for name in ('qemu-system-arm.exe','lqemu-arm.dll')}
    assert identity==candidate['baseIdentity']
    assert identity['qemu-system-arm.exe']==accepted['exeSha256'] and identity['lqemu-arm.dll']==accepted['dllSha256']
    folder = args.candidate.with_suffix('')
    sources = json.loads((folder/'prebuild-sources.json').read_text())
    members = json.loads((folder/'prebuild-source-members.json').read_text())
    assert sources==candidate['sourceBindings']
    with zipfile.ZipFile(folder/'prebuild-sources.zip') as archive:
        for name,digest in sources.items():
            assert sha(name)==digest
            assert hashlib.sha256(archive.read(members[name])).hexdigest()==digest
    assert sha(folder/'core-test.exe')==candidate['executableSha256']
    assert sha(folder/'core-test.map')==candidate['linkMapSha256']
    original = shlex.split((base/'lqemu.rsp').read_text())
    baseline = {str((base/p).resolve()):sha(base/p) for p in original}
    assert hashlib.sha256(json.dumps({p:sha(base/p) for p in original},sort_keys=True).encode()).hexdigest()==candidate['baseObjectsSha256']
    objects = shlex.split((folder/'core.rsp').read_text())
    fixture = candidate['commands'][0][candidate['commands'][0].index('-o')+1]
    old_dll = inventory['sources']['system/lqemu-dll.c']['objects']
    assert len(old_dll)==1 and objects.count(old_dll[0])==1 and objects.count(fixture)==1
    objects.remove(old_dll[0])
    objects[objects.index(fixture)]=candidate['removedMain']
    resolved = [Path(p).resolve() if Path(p).is_absolute() else (base/p).resolve() for p in objects]
    compiled = {Path(c[c.index('-o')+1]).resolve() for c in candidate['commands'][1:]}
    assert compiled <= set(resolved)
    assert set(resolved) <= compiled | {Path(p) for p in baseline}
    bindings = {str(p):sha(p) for p in resolved}
    assert str(Path(fixture).resolve()) not in bindings and str((base/old_dll[0]).resolve()) not in bindings
    dist = args.dist.resolve()
    dist.mkdir(parents=True,exist_ok=False)
    exports = dist/'checked-arm.def'
    exports.write_text('LIBRARY lqemu-cpu-arm\nEXPORTS\n lq_cpu_engine_checked\n lq_cpu_engine\n lq_cpu_clock_api\n')
    response = dist/'checked-arm.rsp'
    profile = ROOT/'engine/cpu/tcg/arm_library_profile.c'
    profile_object = dist/'library-profile.obj'
    response.write_text(' '.join(shlex.quote(str(p)) for p in [*resolved,profile_object]))
    inputs = {Path(p):Path(p).read_bytes() for p in sources}
    for p in (Path(__file__).resolve(),args.candidate,args.acceptance,args.inventory,
              folder/'core.rsp',folder/'prebuild-sources.json',folder/'prebuild-source-members.json',
              base/'build.ninja',base/'lqemu.rsp',exports,response,profile):
        inputs[p.resolve()]=p.read_bytes()
    manifest = {str(p):hashlib.sha256(data).hexdigest() for p,data in inputs.items()}
    (dist/'prebuild-sources.json').write_text(json.dumps(manifest,indent=2))
    (dist/'prebuild-source-members.json').write_text(json.dumps({str(p):str(n) for n,p in enumerate(inputs)},indent=2))
    with zipfile.ZipFile(dist/'prebuild-sources.zip','w',zipfile.ZIP_DEFLATED) as archive:
        for n,data in enumerate(inputs.values()):archive.writestr(str(n),data)
    (dist/'prelink-objects.json').write_text(json.dumps(bindings,indent=2))
    compile_command = list(next(c for c in candidate['commands'] if c[c.index('-c')+1].endswith('arm_engine.c')))
    for flag,value in (('-c',str(profile)),('-o',str(profile_object)),('-MF',str(profile_object)+'.d'),('-MQ',str(profile_object))):
        compile_command[compile_command.index(flag)+1]=value
    with (dist/'profile-compile.log').open('wb') as log:
        built = subprocess.run(compile_command,cwd=base,stdout=log,stderr=subprocess.STDOUT)
    assert not built.returncode, 'profile compile failed'
    block = re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',(base/'build.ninja').read_text(),re.M)
    flags = shlex.split(re.search(r'^ LINK_ARGS = (.+)$',block[1],re.M)[1])
    dll = dist/'lqemu-cpu-arm.dll'
    link_map = dist/'checked-arm.map'
    command = ['cc','-m64','-shared','@'+str(response),str(exports),*flags,
               '-Wl,--wrap=getenv','-Wl,--wrap=__imp_getenv',
               '-Wl,--exclude-all-symbols','-Wl,--wrap=arm_cpu_tlb_fill_align',
               '-Wl,--defsym=__wrap_arm_cpu_tlb_fill_align=lq_tcg_arm_map_tlb_fill',
               '-Wl,-Map,'+str(link_map),'-o',str(dll)]
    with (dist/'link.log').open('wb') as log:
        linked = subprocess.run(command,cwd=base,stdout=log,stderr=subprocess.STDOUT)
    assert linked.returncode==0, 'DLL link failed; see '+str(dist/'link.log')
    assert fixture not in link_map.read_text() and old_dll[0] not in link_map.read_text()
    dumped = subprocess.check_output(['objdump','-p',str(dll)])
    (dist/'exports.log').write_bytes(dumped)
    table = dumped.decode(errors='replace').split('[Ordinal/Name Pointer] Table',1)[1].split('\n\n',1)[0]
    names = re.findall(r'^\s*\[\s*\d+\]\s+(?:\+base\[\s*\d+\]\s+\w+\s+)?(\S+)\s*$',table,re.M)
    required = {'lq_cpu_engine','lq_cpu_engine_checked','lq_cpu_clock_api'}
    assert required <= set(names)
    # Explicit dllexport directives in retained Pixman/Slirp/registry objects
    # survive --exclude-all-symbols. Record and whitelist that inherited ABI.
    inherited = set(names)-required
    assert all(n.startswith(('pixman_','_pixman_internal_only_','slirp_')) or n=='lqemu_static_registry_count' for n in inherited), names
    baseline_dump = subprocess.check_output(['objdump','-p',str(base/'lqemu-arm.dll')]).decode(errors='replace')
    baseline_table = baseline_dump.split('[Ordinal/Name Pointer] Table',1)[1].split('\n\n',1)[0]
    baseline_exports = re.findall(r'^\s*\[\s*\d+\]\s+(?:\+base\[\s*\d+\]\s+\w+\s+)?(\S+)\s*$',baseline_table,re.M)
    assert inherited <= set(baseline_exports)
    dependencies = {}
    for path in base.glob('*.dll'):
        if path.name=='lqemu-arm.dll':continue
        shutil.copy2(path,dist/path.name)
        dependencies[path.name]=sha(path)
    assert all(sha(p)==h for p,h in bindings.items()) and all(sha(p)==h for p,h in baseline.items())
    assert all(p.read_bytes()==data for p,data in inputs.items())
    assert identity=={name:sha(base/name) for name in identity}
    result = dict(passed=True,dll=str(dll),dllSha256=sha(dll),exports=names,
                  linkMapSha256=sha(link_map),linkCommand=command,objectBindings=bindings,
                  excludedFixture=fixture,excludedLegacyWrapper=old_dll[0],sourceBindings=manifest,
                  sourceCandidateSha256=sha(args.candidate),baseIdentity=identity,dependencies=dependencies,
                  profileCompileCommand=compile_command,profileObjectSha256=sha(profile_object),
                  compiler=str(Path(shutil.which('cc')).resolve()),compilerSha256=sha(shutil.which('cc')),
                  scope='Experimental checked provider DLL; no test fixture/instrumentation or legacy DLL wrapper; module unload and production Core promotion remain unverified')
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps({k:v for k,v in result.items() if k in ('passed','dll','dllSha256')},indent=2))


if __name__=='__main__':
    main()
