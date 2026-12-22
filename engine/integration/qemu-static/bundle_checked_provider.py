"""Materialize and replay a source-only checked-provider recipe outside q9.

Native sources are kept in a local packet, not copied into the Git repository.
Installed compiler, system headers and static dependencies remain hash-pinned
requirements. This does not approve their licenses or distribution.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,concurrent.futures,hashlib,json,re,shlex,shutil,subprocess,time
from pathlib import Path

def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def save(path,value):path.write_bytes((json.dumps(value,indent=2)+'\n').encode())
def paths(text,old,new):
    for prefix in (str(old).replace('\\','\\\\'),str(old),old.as_posix()):
        text=re.sub(re.escape(prefix),lambda _:new,text,flags=re.I)
    return text

def create(a):
    stage=a.rebuild.resolve();report=json.loads((stage/'report.json').read_text());assert report['passed'] and not report['nativeObjectReuse']
    plan=json.loads((stage/'prebuild.json').read_text());a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False)
    roots=[(a.native_root.resolve(),'native'),(a.project.resolve(),'project')];copied={};external={}
    def template(text):
        text=paths(text,stage,'@@OUTPUT@@')
        for root,label in roots:text=paths(text,root,'@@SOURCE@@/'+label)
        return text
    def add(path,digest=None):
        path=Path(path).resolve();raw=path.read_bytes();assert digest is None or sha(path)==digest,path
        for root,label in roots:
            if path.is_relative_to(root):
                if path.suffix.lower() in ('.a','.exe','.dll','.obj','.o'):return
                name='fs/'+label+'/'+path.relative_to(root).as_posix();dest=a.output/name;dest.parent.mkdir(parents=True,exist_ok=True)
                data=raw
                if path.suffix.lower()!='.ico' and b'\0' not in raw:
                    # Prefixes are ASCII, preserve non-UTF8 bytes by Latin-1.
                    data=template(raw.decode('latin1')).encode('latin1')
                dest.write_bytes(data);copied[name]=dict(origin=str(path),originSha256=hashlib.sha256(raw).hexdigest(),templateSha256=sha(dest));return
        external[str(path)]=sha(path)
    for path,digest in plan['inputs'].items():add(path,digest)
    # GCC adds CRT objects and libgcc implicitly: the link map is part of
    # the closure, not only the explicit -l/-a arguments.
    for line in (stage/'provider.map').read_text(errors='replace').splitlines():
        if line.startswith('LOAD '):
            path=Path(line[5:].strip())
            if not path.is_absolute():path=Path(plan['units'][0]['cwd'])/path
            path=path.resolve()
            if path.is_file() and not path.is_relative_to(stage):add(path)
    # Notices are source-distribution inputs even when absent from GCC -M.
    for root in (a.native_root/'src-module',a.project):
        for pattern in ('COPYING*','LICENSE*','AUTHORS*'):
            for path in root.glob(pattern):
                if path.is_file():add(path)
        license_dir=root/'LICENSES'
        if license_dir.is_dir():
            for path in license_dir.rglob('*'):
                if path.is_file():add(path)
    units=plan['units'];index={Path(row['original']).resolve():i for i,row in enumerate(units)}
    cwd=Path(units[0]['cwd']).resolve()
    lib_path=next(Path(path) for path in plan['inputs'] if Path(path).name=='arm-frequency-library.json')
    lib=json.loads(lib_path.read_text());link=list(report['linkCommand'])
    response=Path(next(x[1:] for x in lib['linkCommand'] if x.startswith('@')))
    def absolute(value):
        p=Path(value);return p.resolve() if p.is_absolute() else (cwd/p).resolve()
    explicit=[index[absolute(v)] for v in shlex.split(response.read_text())]
    archives=[[index[Path(m).resolve()] for m in members] for members in plan['archives'].values()]
    recipe=dict(version=1,units=[dict(command=[template(x) for x in row['command']],dependencies=[template(x) for x in row['dependencies']],cwd=template(row['cwd']),output=template(row['output']),resource=row['resource']) for row in units],files=copied,external=external,archives=archives,explicit=explicit,link=[template(x) for x in link],referenceProviderSha256=report['referenceProviderSha256'],scope='Relocated source recipe; compiler/system package requirements remain external and pinned; no native object reuse, license approval, hardware acceptance or production promotion')
    shutil.copyfile(__file__,a.output/'replay.py');recipe['replaySha256']=sha(a.output/'replay.py')
    save(a.output/'recipe.json',recipe);(a.output/'recipe.sha256').write_text(sha(a.output/'recipe.json')+'\n')
    print(json.dumps(dict(packet=str(a.output),sourceFiles=len(copied),externalInputs=len(external),sourceUnits=len(units))),flush=True)

def build(a):
    packet=a.packet.resolve();a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False)
    assert sha(packet/'recipe.json')==(packet/'recipe.sha256').read_text().strip()
    recipe=json.loads((packet/'recipe.json').read_text());assert sha(packet/'replay.py')==recipe['replaySha256']
    for path,digest in recipe['external'].items():assert sha(path)==digest,('external prerequisite',path)
    source=a.output/'source';source.mkdir();source_hashes={}
    for name,item in recipe['files'].items():
        p=packet/name;assert sha(p)==item['templateSha256'],name
        relative=Path(name).relative_to('fs');dest=source/relative;dest.parent.mkdir(parents=True,exist_ok=True)
        raw=p.read_bytes().replace(b'@@SOURCE@@',source.as_posix().encode()).replace(b'@@OUTPUT@@',a.output.as_posix().encode());dest.write_bytes(raw);source_hashes[str(dest)]=sha(dest)
    def expand(value):return value.replace('@@SOURCE@@',source.as_posix()).replace('@@OUTPUT@@',a.output.as_posix())
    rows=[dict(command=[expand(x) for x in row['command']],dependencies=[expand(x) for x in row['dependencies']],cwd=expand(row['cwd']),output=expand(row['output']),resource=row['resource']) for row in recipe['units']]
    logs=a.output/'logs';logs.mkdir();allowed={Path(p).resolve():h for p,h in recipe['external'].items()};allowed.update({Path(p).resolve():h for p,h in source_hashes.items()})
    def deps(i,row):
        Path(row['cwd']).mkdir(parents=True,exist_ok=True)
        r=subprocess.run(row['dependencies'],cwd=row['cwd'],stdout=subprocess.PIPE,stderr=subprocess.PIPE);(logs/('deps-%04d.log'%i)).write_bytes(r.stderr);assert not r.returncode,('dependency scan',i)
        payload=r.stdout.decode().replace('\r\n','\n').replace('\\\n',' ').split(':',1)[1];result=[]
        for name in re.findall(r'(?:\\[ \t#]|[^\s])+',payload):
            name=re.sub(r'\\([ \t#])',r'\1',name).replace('$$','$');path=Path(name);path=path.resolve() if path.is_absolute() else (Path(row['cwd'])/path).resolve()
            assert path in allowed,('dependency outside packet/toolchain closure',i,str(path));result.append(str(path))
        return result
    closure=set()
    with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
        for names in pool.map(lambda pair:deps(*pair),enumerate(rows)):closure.update(names)
    frozen={path:sha(path) for path in closure};save(a.output/'prebuild.json',dict(sourceHashes=source_hashes,dependencies=frozen,units=rows,recipeSha256=sha(packet/'recipe.json')))
    print('relocated closure verified:',len(rows),'source units,',len(closure),'dependencies',flush=True);begin=time.monotonic()
    def compile_unit(pair):
        i,row=pair
        with (logs/('compile-%04d.log'%i)).open('wb') as f:r=subprocess.run(row['command'],cwd=row['cwd'],stdout=f,stderr=subprocess.STDOUT)
        assert not r.returncode,('compile',i);return i
    with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
        futures=[pool.submit(compile_unit,pair) for pair in enumerate(rows)]
        for count,future in enumerate(concurrent.futures.as_completed(futures),1):
            future.result()
            if count%100==0 or count==len(rows):print('compiled',count,'/',len(rows),flush=True)
    compiler=Path(recipe['link'][0]);ar=compiler.with_name('ar.exe');archive_commands=[]
    for i,members in enumerate(recipe['archives']):
        rsp=a.output/('archive-%d.rsp'%i);rsp.write_text('\n'.join(shlex.quote(rows[n]['output']) for n in members)+'\n')
        c=[str(ar),'rcs',str(a.output/('native-%d.a'%i)),'@'+str(rsp)]
        with (logs/('archive-%d.log'%i)).open('wb') as f:r=subprocess.run(c,stdout=f,stderr=subprocess.STDOUT)
        assert not r.returncode;archive_commands.append(c)
    rsp=a.output/'rebuilt.rsp';rsp.write_text('\n'.join(shlex.quote(rows[n]['output']) for n in recipe['explicit'])+'\n')
    link=[expand(x) for x in recipe['link']]
    with (logs/'link.log').open('wb') as f:r=subprocess.run(link,cwd=rows[0]['cwd'],stdout=f,stderr=subprocess.STDOUT)
    assert not r.returncode,'link'
    link_inputs={}
    for line in (a.output/'provider.map').read_text(errors='replace').splitlines():
        if not line.startswith('LOAD '):continue
        path=Path(line[5:].strip());path=path.resolve() if path.is_absolute() else (Path(rows[0]['cwd'])/path).resolve()
        if not path.is_file():continue
        assert path.is_relative_to(a.output) or path in allowed,('link input outside packet/toolchain closure',str(path))
        link_inputs[str(path)]=sha(path)
    for path,digest in source_hashes.items():assert sha(path)==digest,path
    for path,digest in recipe['external'].items():assert sha(path)==digest,path
    for path,digest in frozen.items():assert sha(path)==digest,path
    dll=Path(link[link.index('-o')+1]);report=dict(passed=True,sourceUnits=len(rows),nativeObjectReuse=False,sourceTreeRelocated=True,sourceHashes=source_hashes,dependencyHashes=frozen,externalHashes=recipe['external'],commands=rows,archiveCommands=archive_commands,linkCommand=link,linkInputHashes=link_inputs,provider=str(dll),providerSha256=sha(dll),recipeSha256=sha(packet/'recipe.json'),compileSeconds=time.monotonic()-begin,objectHashes={row['output']:sha(row['output']) for row in rows},scope=recipe['scope'])
    save(a.output/'report.json',report);print(json.dumps(dict(passed=True,sourceTreeRelocated=True,nativeObjectReuse=False,sourceUnits=len(rows))),flush=True)

def main():
    if not __debug__:raise SystemExit('Provider verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='mode',required=True)
    c=sub.add_parser('create')
    for n in ('rebuild','native-root','project','output'):c.add_argument('--'+n,type=Path,required=True)
    b=sub.add_parser('build');b.add_argument('--packet',type=Path,required=True);b.add_argument('--output',type=Path,required=True);b.add_argument('--jobs',type=int,default=8)
    a=p.parse_args()
    if a.mode=='create':create(a)
    else:assert 1<=a.jobs<=32;build(a)

if __name__=='__main__':main()
