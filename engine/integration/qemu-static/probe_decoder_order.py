"""Compare fresh historical/canonical decoder translation objects privately.
Publishes hashes and structural COFF comparisons, never native/source bodies.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import zipfile
from native_packet_sdk import environment,save,sha
from native_decoder_order import stable_order
from test_context_retirement import verify


def coff(path):
    raw = path.read_bytes()
    machine,count,_,symbols,total,optional,_ = struct.unpack_from('<HHLLLHH',raw)
    assert machine == 0x8664 and optional == 0
    strings = symbols+total*18

    def string(offset):
        start = strings+offset
        return raw[start:raw.index(b'\0',start)].decode('utf-8')

    sections = []
    for i in range(count):
        values = struct.unpack_from('<8sLLLLLLHHL',raw,20+i*40)
        name = values[0].rstrip(b'\0').decode('utf-8')
        name = string(int(name[1:])) if name.startswith('/') else name
        sections.append((name,values))
    names = {i+1:row[0] for i,row in enumerate(sections)}
    names.update({0:'undefined',-1:'absolute',-2:'debug'})
    syms = {}
    i = 0
    while i < total:
        name,value,section,kind,storage,aux = struct.unpack_from('<8sLhHBB',raw,symbols+i*18)
        name = string(struct.unpack_from('<L',name,4)[0]) if name[:4] == b'\0'*4 else name.rstrip(b'\0').decode('utf-8')
        syms[i] = dict(name=name,value=value,section=names[section],kind=kind,storage=storage)
        i += 1+aux
    result = []
    for name,values in sections:
        _,_,_,size,start,relocations,_,number,_,flags = values
        assert number != 0xffff,'extended relocations not supported'
        relocs = []
        for i in range(number):
            address,symbol,kind = struct.unpack_from('<LLH',raw,relocations+i*10)
            relocs.append(dict(offset=address,kind=kind,target=syms[symbol]))
        body = raw[start:start+size] if start else bytes(size)
        result.append(dict(name=name,size=size,flags=flags,sha256=hashlib.sha256(body).hexdigest(),
            relocations=len(relocs),relocationSha256=hashlib.sha256(json.dumps(relocs,sort_keys=True).encode()).hexdigest()))
    return result


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('native','generator-packet','evidence','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a = p.parse_args()
    native = json.loads(a.native.read_text())
    verify(native)
    packet = a.generator_packet.resolve()
    recipe_file = packet/'recipe.json'
    recipe = json.loads(recipe_file.read_text())
    with zipfile.ZipFile(a.evidence) as z:
        assert z.read('history/packet-v5-exit-fixed/recipe.json') == recipe_file.read_bytes()
        assert z.read('reports/native.json') == a.native.read_bytes()
    assert recipe['version'] == 5
    for name,row in recipe['files'].items():
        assert sha(packet/name) == row['templateSha256'],name
    plan_file = packet/recipe['generation']['plan']
    assert sha(plan_file) == recipe['generation']['planSha256']
    plan = json.loads(plan_file.read_text())
    selected = [r for r in plan['commands'] if r['kind']=='decoder']
    assert len(selected)==8
    out = a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    source = out/'source'
    old_source = a.native.resolve().parent/'source'
    shutil.copytree(old_source,source,copy_function=shutil.copy2)
    source_before = {str(p):sha(p) for p in source.rglob('*') if p.is_file()}
    for name,row in plan['addedInputs'].items():
        dest = source/name[3:]
        if not dest.exists():
            dest.parent.mkdir(parents=True,exist_ok=True)
            shutil.copy2(packet/name,dest)
        assert sha(dest)==row['templateSha256'],name
    sdk = Path(native['sdkRoot'])
    runner = Path(__file__).with_name('native_decoder_order.py').resolve()
    inputs = {str(p.resolve()):sha(p) for p in (Path(__file__),runner,a.native,a.evidence,recipe_file,plan_file)}
    output_names = {str(source/'native/out-module'/r['output']) for r in selected}
    original_hashes = {name:sha(name) for name in output_names}
    commands = []
    units = []
    for i,row in enumerate(native['commands']):
        # These four translation units consume all eight selected includes.
        if any(str(v).replace('\\','/').endswith(('/translate-m-nocp.c','/translate-mve.c','/translate-vfp.c','/target/arm/tcg/translate.c')) for v in row['command']):
            units.append((i,row))
    assert len(units)==4
    save(out/'inputs.json',dict(inputs=inputs,originalDecoderHashes=original_hashes,units=[i for i,_ in units],
        policy='sorted-ready-layers-v1',compilerJobs=2,productionSourcesChanged=False))

    def compile_phase(phase):
        directory = out/phase
        directory.mkdir()

        def compile_one(item):
            i,row = item
            old = old_source.as_posix()
            expand = lambda v:v.replace(old,source.as_posix()).replace(str(old_source),str(source))
            command = [expand(v) for v in row['command']]
            target = directory/('unit-%04d.obj'%i)
            command[command.index('-o')+1] = str(target)
            if '-MF' in command:
                command[command.index('-MF')+1] = str(target)+'.d'
            result = subprocess.run(command,cwd=expand(row['cwd']),env=environment(sdk),stdout=subprocess.PIPE,stderr=subprocess.PIPE)
            assert not result.stdout,'unexpected compiler stdout remains private'
            log = directory/('unit-%04d.log'%i)
            log.write_bytes(result.stderr)
            record = dict(name=phase+'-%04d'%i,command=command,cwd=expand(row['cwd']),returncode=result.returncode,
                log=str(log),logSha256=sha(log),object=str(target),objectSha256=sha(target) if target.exists() else None)
            assert result.returncode==0,log
            return record

        with ThreadPoolExecutor(max_workers=2) as pool:
            for record in pool.map(compile_one,units):
                commands.append(record)
                save(out/'commands.json',commands)
        print(phase+' compiled: 4 units',flush=True)

    # Exercise dependency direction, missing nodes and cycles independently
    # of the generator; deterministic ties must not reorder a dependency.
    assert stable_order({'b':['a'],'a':[]}) == ['a','b']
    assert stable_order({'b':['external']}) == ['external','b']
    assert stable_order({'b':[],'a':[]}) == stable_order({'a':[],'b':[]}) == ['a','b']
    try:
        stable_order({'a':['b'],'b':['a']})
    except ValueError:
        pass
    else:
        raise AssertionError('cycle was accepted')
    compile_phase('historical')
    generation = []
    for i,row in enumerate(selected):
        report = out/('decoder-%d.json'%i)
        args = [v.replace('@@SOURCE@@',source.as_posix()) for v in row['arguments']]
        command = [sys.executable,'-I','-S','-B',str(runner),'--script',args[0],'--report',str(report),'--',*args[1:]]
        result = subprocess.run(command,cwd=source/'native/out-module',stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        log = out/('decoder-%d.log'%i)
        log.write_bytes(result.stderr)
        assert result.returncode==0 and not result.stdout,log
        report_data = json.loads(report.read_text())
        assert report_data['passed'] and report_data['isolated'] and report_data['siteDisabled']
        generation.append(dict(command=command,report=str(report),reportSha256=sha(report),log=str(log),logSha256=sha(log)))
    save(out/'generation.json',generation)
    canonical_hashes = {name:sha(name) for name in output_names}
    for name,digest in source_before.items():
        assert name in output_names or sha(name)==digest,name
    compile_phase('canonical')
    comparisons = []
    for i,_ in units:
        before,after = (coff(out/phase/('unit-%04d.obj'%i)) for phase in ('historical','canonical'))
        runtime = lambda sections:[s for s in sections if not s['name'].startswith(('.debug','.zdebug'))]
        b,c = runtime(before),runtime(after)
        changed = [x['name'] for x,y in zip(b,c,strict=True) if x!=y]
        comparisons.append(dict(unit=i,runtimeSectionsEqual=b==c,changedSections=changed,
            historicalSections=before,canonicalSections=after))
    for name,digest in inputs.items():
        assert sha(name)==digest,name
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,generation=generation,commands=commands,
        originalDecoderHashes=original_hashes,canonicalDecoderHashes=canonical_hashes,comparisons=comparisons,
        allRuntimeSectionsEqual=all(r['runtimeSectionsEqual'] for r in comparisons),
        debugSectionsExcluded=True,compilerJobs=2,nativeObjectsFreshlyCompiled=8,
        productionSourcesChanged=False,recipeAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,units=4,allRuntimeSectionsEqual=all(r['runtimeSectionsEqual'] for r in comparisons))),flush=True)


if __name__ == '__main__':
    main()
