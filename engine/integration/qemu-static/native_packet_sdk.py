"""Relocate a frozen native packet and its verified SDK build requirements.
Private SDK/source copies are not redistribution approval or a clean CI image.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import concurrent.futures
from datetime import datetime,timezone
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
import types


def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def save(path,value):Path(path).write_text(json.dumps(value,indent=2)+'\n',encoding='utf-8',newline='\n')
def child(root,name):
    path=(root/name).resolve()
    if not path.is_relative_to(root) or path==root:raise ValueError('path escapes root: '+str(name))
    return path
def substitute(text,root,token):
    for prefix in (str(root).replace('\\','\\\\'),str(root),root.as_posix()):
        text=re.sub(re.escape(prefix),lambda _:token,text,flags=re.I)
    return text
def environment(sdk):
    env=dict(os.environ)
    for key in ('CPATH','C_INCLUDE_PATH','CPLUS_INCLUDE_PATH','OBJC_INCLUDE_PATH','LIBRARY_PATH','COMPILER_PATH','GCC_EXEC_PREFIX','INCLUDE','LIB'):
        env.pop(key,None)
    windows=Path(os.environ['SystemRoot'])
    env['PATH']=';'.join(map(str,(sdk/'bin',windows/'System32',windows)))
    return env
def packet(path):
    recipe=json.loads((path/'recipe.json').read_text(encoding='utf-8'))
    assert sha(path/'recipe.json')==(path/'recipe.sha256').read_text().strip()
    assert sha(path/'replay.py')==recipe['replaySha256']
    for name,row in recipe['files'].items():assert sha(child(path,name))==row['templateSha256'],name
    for name in recipe.get('sdkFiles',{}):child(path,name)
    if recipe['version']==3:validate_archive_profile(path,recipe)
    if recipe['version'] in (4,5,6,7,8):
        parent=json.loads(child(path,recipe['generation']['parentRecipe']).read_text(encoding='utf-8'))
        validate_archive_profile(path,parent)
        generator_module(path,recipe).validate(path,recipe)
    if recipe['version'] in (7,8):configuration_module(path,recipe).validate(path,recipe)
    return recipe

def configuration_module(path,recipe):
    file=child(path,'native_configured_recipe.py')
    assert sha(file)==recipe['configuration']['tools'][file.name],'configuration module fingerprint changed'
    module=types.ModuleType('lqemu_bound_configuration');module.__file__=str(file)
    exec(compile(file.read_bytes(),str(file),'exec'),module.__dict__)
    return module

def generator_module(path,recipe):
    file=child(path,'native_generators.py')
    assert sha(file)==recipe['generation']['moduleSha256'],'generator module fingerprint changed'
    # Execute the hash-checked source directly; never consume or create a
    # packet-local bytecode cache while verifying immutable build inputs.
    module=types.ModuleType('lqemu_bound_native_generators');module.__file__=str(file)
    exec(compile(file.read_bytes(),str(file),'exec'),module.__dict__)
    return module
def sdk_files(recipe,sdk):
    assert recipe['version'] in (2,3,4,5,6,7,8) and sdk.is_dir()
    for name,digest in recipe['sdkFiles'].items():
        path=child(sdk,name);assert path.is_file() and sha(path)==digest,('SDK prerequisite',name)
    return {str(child(sdk,name)):digest for name,digest in recipe['sdkFiles'].items()}


def validate_archive_profile(path,recipe):
    profile=recipe['archiveProfile'];parent_file=child(path,profile['parentRecipe']);map_file=child(path,profile['parentMap'])
    assert sha(parent_file)==profile['parentRecipeSha256'],'archive profile parent recipe changed'
    assert sha(map_file)==profile['parentMapSha256'],'archive profile parent map changed'
    parent=json.loads(parent_file.read_text(encoding='utf-8'));assert parent['version']==2 and len(parent['units'])==916
    found={}
    for archive,member in re.findall(r'(native-\d+\.a)\(([^)]+)\)',map_file.read_text(encoding='utf-8',errors='replace')):found.setdefault(archive,set()).add(member)
    assert set(found)=={'native-%d.a'%i for i in range(len(parent['archives']))}
    groups=[]
    for i,members in enumerate(parent['archives']):
        names={parent['units'][n]['output'].replace('\\','/').rsplit('/',1)[-1]:n for n in members}
        assert len(names)==len(members) and found['native-%d.a'%i]<=set(names)
        groups.append([n for n in members if n in {names[name] for name in found['native-%d.a'%i]}])
    selected=sorted(set(parent['explicit']).union(*(set(group) for group in groups)));index={old:new for new,old in enumerate(selected)}
    assert selected==profile['selectedOriginalIndices'] and len(selected)==722
    assert recipe['units']==[parent['units'][i] for i in selected],'archive profile units changed'
    assert recipe['explicit']==[index[i] for i in parent['explicit']],'archive profile explicit set changed'
    assert recipe['archives']==[[index[i] for i in group] for group in groups],'archive profile archive set changed'
    link=list(parent['link']);assert not any('--image-base' in value for value in link);link.insert(1,'-Wl,--image-base='+hex(profile['preferredImageBase']))
    assert recipe['link']==link and recipe['files']==parent['files'] and recipe['sdkFiles']==parent['sdkFiles']
    assert recipe['sdkToolObservations']==parent['sdkToolObservations'] and recipe['sdkSysrootExplicit'] and recipe['preprocessorFromBoundPath']


def prepare(args):
    original=args.packet.resolve();sdk=args.sdk_root.resolve();out=args.output.resolve()
    old=packet(original);native=json.loads(args.native.read_text(encoding='utf-8'))
    assert native['passed'] and not native['nativeObjectReuse'] and native['sourceUnits']==916
    assert native['recipeSha256']==sha(original/'recipe.json') and sha(native['provider'])==native['providerSha256']
    for group in ('sourceHashes','dependencyHashes','externalHashes','objectHashes','linkInputHashes'):
        for name,digest in native[group].items():assert sha(name)==digest,name
    assert len(old['units'])==916 and old['version']==1
    bound={}
    def bind(path):
        path=Path(path).resolve();assert path.is_relative_to(sdk) and path.is_file(),path
        name=path.relative_to(sdk).as_posix();bound[name]=sha(path);return path
    for name,digest in old['external'].items():assert sha(bind(name))==digest,name
    cc=bind(Path(old['link'][0]));assert cc.parent==sdk/'bin'
    env=environment(sdk);tool_observations={}
    for name in ('cc1','collect2','as','ld','lto-wrapper','lto1'):
        body=subprocess.check_output([str(cc),'-print-prog-name='+name],env=env,text=True).strip()
        helper=bind(body);tool_observations[name]=dict(path=helper.relative_to(sdk).as_posix(),reported=body)
    private=Path(subprocess.check_output([str(cc),'-print-libgcc-file-name'],env=env,text=True).strip()).resolve().parent
    for path in private.glob('*lto*.dll'):bind(path)
    for name in ('gcc.exe','as.exe','ld.exe','ar.exe','windres.exe','objdump.exe'):bind(sdk/'bin'/name)
    objdump=sdk/'bin/objdump.exe';imports={};system=set();pending=list(bound)
    # These PE executables can invoke helpers with a different import set.
    # Resolve SDK imports recursively; OS imports remain explicit host needs.
    scanned=set()
    while pending:
        name=pending.pop()
        if name in scanned or Path(name).suffix.lower() not in ('.exe','.dll'):continue
        scanned.add(name);file=child(sdk,name)
        text=subprocess.check_output([str(objdump),'-p',str(file)],env=env,text=True,errors='replace')
        names=re.findall(r'DLL Name:\s*(\S+)',text);imports[name]=names
        for dll in names:
            candidate=sdk/'bin'/dll
            if candidate.is_file():
                added=bind(candidate).relative_to(sdk).as_posix()
                if added not in scanned:pending.append(added)
            else:
                assert (Path(os.environ['SystemRoot'])/'System32'/dll).is_file() or dll.lower().startswith(('api-ms-win-','ext-ms-win-')),('unresolved runtime DLL',name,dll)
                system.add(dll.lower())
    def convert(value):
        if isinstance(value,str):return substitute(value,sdk,'@@SDK@@')
        if isinstance(value,list):return [convert(v) for v in value]
        if isinstance(value,dict):return {k:convert(v) for k,v in value.items()}
        return value
    recipe=convert(old);recipe['version']=2;recipe['external']={}
    # MSYS2 GCC infers /ucrt64 from its installed directory layout. Bind
    # that choice explicitly so renaming the SDK does not change headers.
    for row in recipe['units']:
        row['dependencies'].insert(1,'--sysroot=@@SDK@@')
        if row['resource']:
            options=[i for i,x in enumerate(row['command']) if x.startswith('--preprocessor=')];assert len(options)==1
            # windres invokes a command shell; its executable-path quoting
            # fails with spaces. A bare name uses the strictly bound PATH.
            row['command'][options[0]]='--preprocessor=cc.exe'
            row['command'].append('--preprocessor-arg=--sysroot=@@SDK@@')
        else:row['command'].insert(1,'--sysroot=@@SDK@@')
    recipe['link'].insert(1,'--sysroot=@@SDK@@')
    recipe['sdkSysrootExplicit']=True;recipe['preprocessorFromBoundPath']=True
    recipe['compilerIdentity']={flag:subprocess.check_output([str(cc),flag],env=env,text=True).strip() for flag in ('-dumpmachine','-dumpfullversion')}
    recipe['sdkFiles']=dict(sorted(bound.items()));recipe['sdkRuntimeImports']=imports;recipe['systemRuntimeImports']=sorted(system)
    recipe['sdkOriginalRoot']=str(sdk);recipe['sdkToolObservations']=tool_observations
    recipe['scope']='Relocated frozen native sources and hash-bound SDK requirement subset; generated snapshots retained; OS runtime, corresponding SDK sources/notices, distribution and clean CI remain open.'
    sources={};changes=[]
    for name,row in old['files'].items():
        before=(original/name).read_bytes();after=before
        if b'\0' not in before:after=substitute(before.decode('latin1'),sdk,'@@SDK@@').encode('latin1')
        sources[name]=after;digest=hashlib.sha256(after).hexdigest()
        recipe['files'][name]=dict(row,templateSha256=digest)
        if after!=before:changes.append(dict(path=name,beforeSha256=hashlib.sha256(before).hexdigest(),afterSha256=digest))
    out.mkdir(parents=True,exist_ok=False)
    for name,raw in sources.items():dest=child(out,name);dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(raw)
    shutil.copy2(__file__,out/'replay.py');recipe['replaySha256']=sha(out/'replay.py')
    save(out/'recipe.json',recipe);(out/'recipe.sha256').write_text(sha(out/'recipe.json')+'\n',encoding='utf-8')
    save(out/'sdk-change.json',dict(passed=True,parentPacket=str(original),parentRecipeSha256=sha(original/'recipe.json'),native=str(args.native.resolve()),
        nativeReportSha256=sha(args.native),referenceProviderSha256=native['providerSha256'],recipeSha256=sha(out/'recipe.json'),
        sourceUnits=len(recipe['units']),sdkRequirements=len(bound),changedTemplates=changes,sdkFiles=recipe['sdkFiles'],toolObservations=tool_observations,
        runtimeImports=imports,systemRuntimeImports=sorted(system),inputs={str(Path(__file__).resolve()):sha(__file__)},licenseApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,packet=str(out),sdkRequirements=len(bound),changedTemplates=len(changes))),flush=True)


def clone(args):
    p=args.packet.resolve();recipe=packet(p);sdk=args.sdk_root.resolve();files=sdk_files(recipe,sdk);out=args.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    for name in recipe['sdkFiles']:
        dest=child(out,name);dest.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(child(sdk,name),dest)
    sdk_files(recipe,out)
    save(out/'sdk-copy.json',dict(passed=True,recipeSha256=sha(p/'recipe.json'),originalRoot=str(sdk),relocatedRoot=str(out),files=len(files),
        bytes=sum(child(out,n).stat().st_size for n in recipe['sdkFiles']),sourceSdkUnchanged=all(sha(f)==h for f,h in files.items()),fullSdkProvisioned=False))
    print(json.dumps(dict(passed=True,sdk=str(out),files=len(files))),flush=True)


def build(args):
    p=args.packet.resolve();sdk=args.sdk_root.resolve();out=args.output.resolve();recipe=packet(p);external=sdk_files(recipe,sdk)
    driver_sha=sha(Path(__file__).resolve())
    owned=None
    if getattr(args,'owned_update',None):
        from native_owned_update import load
        owned=load(p,recipe,args.owned_update)
    assert len(recipe['units'])==(722 if recipe['version'] in (3,4,5,6,7,8) else 916)
    if args.mode=='generate' and recipe['version'] not in (4,5,6,7,8):raise ValueError('generate requires a generator packet')
    if recipe['version'] in (4,5,6,7,8):generator_module(p,recipe).runtime(args.generator_python.resolve(),recipe['generation']['pythonRuntime'])
    config_preflight=configuration_module(p,recipe).preflight(p,recipe,args) if recipe['version'] in (7,8) else None
    env=environment(sdk);observations={}
    assert Path(shutil.which('cc.exe',path=env['PATH'])).resolve()==child(sdk,'bin/cc.exe')
    out.mkdir(parents=True,exist_ok=False);source=out/'source';source.mkdir();source_hashes={};commands=[];logs=out/'logs';logs.mkdir()
    recipe_sha=sha(p/'recipe.json')
    if owned:
        save(out/'build-recipe.json',owned['identity']);recipe_sha=sha(out/'build-recipe.json')
    def expand(value):return value.replace('@@SOURCE@@',source.as_posix()).replace('@@OUTPUT@@',out.as_posix()).replace('@@SDK@@',sdk.as_posix())
    for name,row in recipe['files'].items():
        dest=child(source,str(Path(name).relative_to('fs')));dest.parent.mkdir(parents=True,exist_ok=True)
        raw=owned['payloads'][name] if owned and name in owned['payloads'] else (p/name).read_bytes()
        for token,value in ((b'@@SOURCE@@',source.as_posix()),(b'@@OUTPUT@@',out.as_posix()),(b'@@SDK@@',sdk.as_posix())):raw=raw.replace(token,value.encode())
        dest.write_bytes(raw);source_hashes[str(dest)]=sha(dest)
    if owned:
        for name,raw in owned['payloads'].items():
            if name in recipe['files']:continue
            # Only the closed loader's reviewed additions reach this point.
            # Materialize them beside the existing project sources so the
            # compiler closure accounts for every newly included header/inc.
            dest=child(source,str(Path(name).relative_to('fs')));dest.parent.mkdir(parents=True,exist_ok=True)
            for token,value in ((b'@@SOURCE@@',source.as_posix()),(b'@@OUTPUT@@',out.as_posix()),(b'@@SDK@@',sdk.as_posix())):raw=raw.replace(token,value.encode())
            dest.write_bytes(raw);source_hashes[str(dest)]=sha(dest)
    configuration_hashes=configuration_module(p,recipe).run(p,recipe,args,source,out,sdk) if recipe['version'] in (7,8) else {}
    source_hashes.update(configuration_hashes)
    generation=None
    if recipe['version'] in (4,5,6,7,8):
        generation=generator_module(p,recipe).generate(p,recipe,source,sdk,out,args.generator_python.resolve())
        source_hashes.update(generation['generatedHashes'])
    if args.mode=='generate':
        assert generation is not None,'generate requires a generator packet'
        if owned:
            for name,digest in owned['inputs'].items():assert sha(name)==digest,'owned update changed during generation'
        assert sha(Path(__file__).resolve())==driver_sha,'build driver changed during generation'
        save(out/'report.json',dict(passed=True,recipeSha256=recipe_sha,baseRecipeSha256=sha(p/'recipe.json'),ownedUpdateInputs=owned['inputs'] if owned else {},
            ownedUpdate=owned['identity'] if owned else None,buildDriverSha256=driver_sha,sourceHashes=source_hashes,
            externalHashes=external,generationReportSha256=sha(out/'generation-report.json'),
            generatedSnapshotsReused=False,compilerInvoked=bool(configuration_hashes),nativeProviderObjectsBuilt=False,configurationReportSha256=sha(out/'configuration-report.json') if configuration_hashes else None,fullAuditComplete=False))
        print(json.dumps(dict(passed=True,generatedOutputs=generation['requiredOutputs']+len(configuration_hashes),compilerInvoked=bool(configuration_hashes),nativeProviderObjectsBuilt=False)),flush=True)
        return
    for name,row in recipe['sdkToolObservations'].items():
        body=subprocess.check_output([str(sdk/'bin/cc.exe'),'-print-prog-name='+name],env=env,text=True).strip()
        actual=Path(body).resolve();assert actual==child(sdk,row['path']),('compiler helper escaped relocated SDK',name,body)
        observations[name]=str(actual)
    rows=[dict(command=[expand(x) for x in row['command']],dependencies=[expand(x) for x in row['dependencies']],cwd=expand(row['cwd']),output=expand(row['output']),resource=row['resource']) for row in recipe['units']]
    allowed={Path(f).resolve():h for f,h in {**external,**source_hashes}.items()}
    def run(label,argv,cwd):
        log=logs/(label+'.log');start=datetime.now(timezone.utc).isoformat();wall=time.perf_counter()
        result=subprocess.run(argv,cwd=cwd,env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        log.write_bytes(result.stderr);stdout=logs/(label+'.stdout');stdout.write_bytes(result.stdout)
        record=dict(name=label,command=argv,cwd=str(cwd),returncode=result.returncode,startedUtc=start,elapsedSeconds=time.perf_counter()-wall,stderrSha256=sha(log),stdoutSha256=sha(stdout))
        save(logs/(label+'.command.json'),record)
        assert result.returncode==0,(label,result.stderr.decode(errors='replace')[-3000:])
        return result.stdout,record
    def dependencies(pair):
        i,row=pair;Path(row['cwd']).mkdir(parents=True,exist_ok=True);raw,record=run('deps-%04d'%i,row['dependencies'],row['cwd'])
        body=raw.decode().replace('\r\n','\n').replace('\\\n',' ').split(':',1)[1];found=[]
        for name in re.findall(r'(?:\\[ \t#]|[^\s])+',body):
            path=Path(re.sub(r'\\([ \t#])',r'\1',name).replace('$$','$'));path=path.resolve() if path.is_absolute() else (Path(row['cwd'])/path).resolve()
            assert path in allowed,('dependency outside relocated closure',i,str(path));found.append(str(path))
        return found,record
    closure=set()
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for found,record in pool.map(dependencies,enumerate(rows)):closure.update(found);commands.append(record)
    frozen={f:sha(f) for f in sorted(closure)}
    save(out/'prebuild.json',dict(recipeSha256=recipe_sha,baseRecipeSha256=sha(p/'recipe.json'),sourceHashes=source_hashes,dependencies=frozen,units=rows,externalHashes=external,toolObservations=observations))
    print('relocated SDK closure verified:',len(rows),'units,',len(closure),'dependencies',flush=True)
    resource=next(row for row in rows if row['resource']);preflight=list(resource['command'])
    preflight[preflight.index('-o')+1]=str(out/'preflight-resource.obj')
    _,record=run('resource-preflight',preflight,resource['cwd']);commands.append(record)
    save(out/'commands.json',commands)
    def compile_unit(pair):
        i,row=pair;raw,record=run('compile-%04d'%i,row['command'],row['cwd']);(logs/('compile-%04d.stdout'%i)).write_bytes(raw);return record
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures=[pool.submit(compile_unit,pair) for pair in enumerate(rows)]
        for count,future in enumerate(concurrent.futures.as_completed(futures),1):
            commands.append(future.result());save(out/'commands.json',commands)
            if count%100==0 or count==len(rows):print('compiled',count,'/',len(rows),flush=True)
    archive_commands=[]
    for i,members in enumerate(recipe['archives']):
        rsp=out/('archive-%d.rsp'%i);rsp.write_text('\n'.join(shlex.quote(rows[n]['output']) for n in members)+'\n',encoding='utf-8')
        command=[str(sdk/'bin/ar.exe'),'rcs',str(out/('native-%d.a'%i)),'@'+str(rsp)];_,record=run('archive-%d'%i,command,out);commands.append(record);archive_commands.append(command)
    rsp=out/'rebuilt.rsp';rsp.write_text('\n'.join(shlex.quote(rows[n]['output']) for n in recipe['explicit'])+'\n',encoding='utf-8')
    link=[expand(x) for x in recipe['link']];_,record=run('link',link,rows[0]['cwd']);commands.append(record);save(out/'commands.json',commands)
    linked={}
    for line in (out/'provider.map').read_text(errors='replace').splitlines():
        if not line.startswith('LOAD '):continue
        file=Path(line[5:].strip());file=file.resolve() if file.is_absolute() else (Path(rows[0]['cwd'])/file).resolve()
        if not file.is_file():continue
        assert file.is_relative_to(out) or file in allowed,('link input escaped relocated closure',str(file));linked[str(file)]=sha(file)
    for group in (source_hashes,external,frozen):
        for file,digest in group.items():assert sha(file)==digest,file
    if owned:
        for name,digest in owned['inputs'].items():assert sha(name)==digest,'owned update changed during build'
    assert sha(Path(__file__).resolve())==driver_sha,'build driver changed during build'
    dll=Path(link[link.index('-o')+1])
    save(out/'report.json',dict(passed=True,sourceUnits=len(rows),nativeObjectReuse=False,sourceTreeRelocated=True,sdkRelocated=str(sdk)!=recipe['sdkOriginalRoot'],
        sdkRoot=str(sdk),recipeSha256=recipe_sha,baseRecipeSha256=sha(p/'recipe.json'),ownedUpdateInputs=owned['inputs'] if owned else {},ownedUpdate=owned['identity'] if owned else None,
        buildDriverSha256=driver_sha,provider=str(dll),providerSha256=sha(dll),sourceHashes=source_hashes,dependencyHashes=frozen,
        externalHashes=external,objectHashes={row['output']:sha(row['output']) for row in rows},linkInputHashes=linked,commands=rows,executions=commands,
        linkCommand=link,archiveCommands=archive_commands,toolObservations=observations,systemRuntimeImports=recipe['systemRuntimeImports'],
        archiveProfile=recipe.get('archiveProfile'),generationReportSha256=sha(out/'generation-report.json') if generation else None,
        qapiAndTraceRegenerated=bool(generation),armAuxiliaryGeneratorsReplayed=recipe['version']>=5,decoderGeneratorsReplayed=recipe['version'] in (6,7,8),sdkSourcesCorresponding=False,configurationGeneratorsReplayed=bool(configuration_hashes),configurationReportSha256=sha(out/'configuration-report.json') if configuration_hashes else None,configurationPreflight=config_preflight,systemCallClosureProved=False,licenseApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,sourceUnits=len(rows),sdkRelocated=str(sdk)!=recipe['sdkOriginalRoot'],providerSha256=sha(dll))),flush=True)


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__);sub=parser.add_subparsers(dest='mode',required=True)
    for name in ('prepare','clone-sdk','build','generate','verify'):
        p=sub.add_parser(name);p.add_argument('--packet',type=Path,required=True);p.add_argument('--sdk-root',type=Path,required=True)
        if name!='verify':p.add_argument('--output',type=Path,required=True)
        if name=='prepare':p.add_argument('--native',type=Path,required=True)
        if name in ('build','generate'):
            p.add_argument('--jobs',type=int,default=2)
            p.add_argument('--owned-update',type=Path,help='Hash-bound reviewed own-source update, without changing the base packet')
            p.add_argument('--generator-python',type=Path,default=Path(sys.executable))
            for option in ('configuration-source-root','configuration-sdk-root','configuration-python','configuration-work-root'):
                p.add_argument('--'+option,type=Path)
    args=parser.parse_args()
    if args.mode in ('build','generate') and not 1<=args.jobs<=2:raise SystemExit('jobs must be between 1 and 2')
    if args.mode=='prepare':prepare(args)
    elif args.mode=='clone-sdk':clone(args)
    elif args.mode in ('build','generate'):build(args)
    else:sdk_files(packet(args.packet.resolve()),args.sdk_root.resolve());print('packet and SDK verified')


if __name__=='__main__':main()
