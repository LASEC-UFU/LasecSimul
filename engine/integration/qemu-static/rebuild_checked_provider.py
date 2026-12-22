"""Rebuild the checked provider from compilation recipes, without native .o reuse.

Stage R02: still reads original source/generated headers and system archives.
This is not yet a relocatable source distribution or license approval.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,concurrent.futures,hashlib,json,re,shlex,shutil,subprocess,time
from pathlib import Path

def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def command(row):return list(row.get('arguments') or shlex.split(row['command']))

def main():
    if not __debug__:raise SystemExit('Provider verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('library','candidate','build','dist'):p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--jobs',type=int,default=8);a=p.parse_args();assert 1<=a.jobs<=32
    a.build=a.build.resolve();a.dist=a.dist.resolve();a.dist.mkdir(parents=True,exist_ok=False)
    lib=json.loads(a.library.read_text());candidate=json.loads(a.candidate.read_text())
    assert lib['passed'] and candidate['passed'] and sha(a.candidate)==lib['sourceCandidateSha256']
    assert sha(lib['dll'])==lib['dllSha256']
    for group in ('sourceBindings','objectBindings'):
        for path,digest in lib[group].items():assert sha(path)==digest,path
    compiler=Path(shutil.which(lib['linkCommand'][0])).resolve();ar=compiler.with_name('ar.exe');windres=compiler.with_name('windres.exe')
    assert ar.is_file() and windres.is_file()
    def absolute(path,cwd=a.build):
        v=Path(path);return v.resolve() if v.is_absolute() else (cwd/v).resolve()
    rows=json.loads((a.build/'compile_commands.json').read_text())
    recipes={absolute(row['output'],Path(row['directory'])):(command(row),Path(row['directory'])) for row in rows if row.get('output')}
    for c in [*candidate['commands'],lib['profileCompileCommand']]:recipes[absolute(c[c.index('-o')+1])]=(list(c),a.build)
    link=list(lib['linkCommand']);response=absolute(next(x[1:] for x in link if x.startswith('@')))
    explicit=[absolute(x) for x in shlex.split(response.read_text())]
    archives={};archive_scans=[]
    # Rebuild both native archives, including all their members. System
    # toolchain dependencies remain installed packages and are hash-bound.
    for token in link:
        if not token.endswith('.a'):continue
        path=absolute(token)
        if not path.is_relative_to(a.build):continue
        scan=[str(ar),'t',str(path)];r=subprocess.run(scan,stdout=subprocess.PIPE,stderr=subprocess.PIPE);assert not r.returncode
        names=r.stdout.decode().splitlines();archive_scans.append(scan)
        if path.read_bytes()[:8]==b'!<thin>\n':members=[absolute(n,path.parent) for n in names]
        else:
            members=[]
            for name in names:
                matches=[obj for obj in recipes if obj.name==name and obj.is_relative_to(path.parent)]
                assert len(matches)==1,(path,name,matches);members.append(matches[0])
        archives[path]=members
    units=sorted(set(explicit+[m for members in archives.values() for m in members]),key=str)
    outputs={old:a.dist/('unit-%04d.obj'%i) for i,old in enumerate(units)}
    resource=a.build/'version.rc_version.o';ninja=(a.build/'build.ninja').read_text();start=ninja.index('build version.rc_version.o:')
    resource_command=shlex.split(next(line.strip().removeprefix('COMMAND = ') for line in ninja[start:].splitlines() if line.startswith(' COMMAND = ')))
    inputs={};logs=a.dist/'logs';logs.mkdir();compiled=[]
    def bind(path):
        path=absolute(path)
        if str(path) in inputs:return
        assert path.is_file(),path;digest=sha(path)
        inputs[str(path)]=digest
    for path in (a.library,a.candidate,a.build/'compile_commands.json',a.build/'build.ninja',response,Path(__file__),compiler,ar,windres):bind(path)
    for token in link:
        if token.endswith('.a') or token.endswith('.def') or token.startswith('@'):
            bind(token[1:] if token.startswith('@') else token)
    for old,new in outputs.items():
        if old==resource:
            c=[str(windres),*resource_command[1:]]
            c=[str(new) if x=='version.rc_version.o' else '--preprocessor-arg=-MQ'+str(new) if x.startswith('--preprocessor-arg=-MQ') else '--preprocessor-arg=-MF'+str(new)+'.d' if x.startswith('--preprocessor-arg=-MF') else x for x in c]
            bind(absolute('../src-module/version.rc'));bind(absolute('../src-module/pc-bios/qemu-nsis.ico'));bind(a.build/'config-host.h')
            dep=[str(compiler),*[x for x in c if x.startswith('-I')],'-DRC_INVOKED','-M','-MT','lqdeps','-x','c','../src-module/version.rc']
            compiled.append(dict(original=str(old),output=str(new),command=c,cwd=str(a.build),resource=True,dependencies=dep));continue
        assert old in recipes,('no source recipe',old)
        c,cwd=recipes[old];c=list(c);c[0]=str(compiler)
        for flag,value in (('-o',str(new)),('-MF',str(new)+'.d'),('-MQ',str(new))):
            if flag in c:c[c.index(flag)+1]=value
        dep=[];skip=False
        for x in c:
            if skip:skip=False;continue
            if x in ('-o','-MF','-MQ','-MT'):skip=True;continue
            if x in ('-c','-MD','-MMD','-MP'):continue
            dep.append(x)
        dep+=['-M','-MT','lqdeps']
        compiled.append(dict(original=str(old),output=str(new),command=c,cwd=str(cwd),dependencies=dep,resource=False))
    def scan(i,row):
        r=subprocess.run(row['dependencies'],cwd=row['cwd'],stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        (logs/('deps-%04d.log'%i)).write_bytes(r.stderr);assert not r.returncode,('dependency scan',i)
        data=r.stdout.decode().replace('\r\n','\n').replace('\\\n',' ').split(':',1)[1]
        return [absolute(re.sub(r'\\([ \t#])',r'\1',name).replace('$$','$'),Path(row['cwd'])) for name in re.findall(r'(?:\\[ \t#]|[^\s])+',data)]
    with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
        futures={pool.submit(scan,i,row):i for i,row in enumerate(compiled)}
        for future in concurrent.futures.as_completed(futures):
            for path in future.result():bind(path)
    frozen=dict(inputs)
    (a.dist/'prebuild.json').write_text(json.dumps(dict(inputs=frozen,units=compiled,archives={str(k):[str(x) for x in v] for k,v in archives.items()},archiveScans=archive_scans),indent=2)+'\n')
    print('frozen',len(compiled),'source units,',len(frozen),'inputs',flush=True)
    begin=time.monotonic()
    def build(i,row):
        with (logs/('compile-%04d.log'%i)).open('wb') as f:r=subprocess.run(row['command'],cwd=row['cwd'],stdout=f,stderr=subprocess.STDOUT)
        assert not r.returncode,('compile',i,row['original']);return i
    with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
        futures=[pool.submit(build,i,row) for i,row in enumerate(compiled)]
        for count,future in enumerate(concurrent.futures.as_completed(futures),1):
            future.result()
            if count%50==0 or count==len(compiled):print('compiled',count,'/',len(compiled),flush=True)
    recreated={};archive_commands=[]
    for i,(old,members) in enumerate(archives.items()):
        new=a.dist/('native-%d.a'%i);member_rsp=a.dist/('archive-%d.rsp'%i)
        member_rsp.write_text('\n'.join(shlex.quote(str(outputs[m])) for m in members)+'\n')
        cmd=[str(ar),'rcs',str(new),'@'+str(member_rsp)]
        with (logs/('archive-%d.log'%i)).open('wb') as f:r=subprocess.run(cmd,cwd=a.build,stdout=f,stderr=subprocess.STDOUT)
        assert not r.returncode;recreated[old]=new;archive_commands.append(cmd)
    rsp=a.dist/'rebuilt.rsp';rsp.write_text('\n'.join(shlex.quote(str(outputs[x])) for x in explicit)+'\n')
    dll=a.dist/'lqemu-cpu-arm.dll';new_link=[]
    for token in link:
        if token=='@'+str(response):token='@'+str(rsp)
        elif token.endswith('.a') and absolute(token) in recreated:token=str(recreated[absolute(token)])
        elif token.startswith('-Wl,-Map,'):token='-Wl,-Map,'+str(a.dist/'provider.map')
        new_link.append(token)
    new_link[0]=str(compiler);new_link[new_link.index('-o')+1]=str(dll)
    with (logs/'link.log').open('wb') as f:r=subprocess.run(new_link,cwd=a.build,stdout=f,stderr=subprocess.STDOUT)
    assert not r.returncode,'link'
    for path,digest in frozen.items():assert sha(path)==digest,path
    for path,digest in lib['objectBindings'].items():assert sha(path)==digest,path
    report=dict(passed=True,nativeObjectReuse=False,sourceUnits=len(compiled),compileSeconds=time.monotonic()-begin,sourceInputs=frozen,commands=compiled,archiveCommands=archive_commands,linkCommand=new_link,provider=str(dll),providerSha256=sha(dll),referenceProviderSha256=lib['dllSha256'],objectHashes={str(x):sha(x) for x in outputs.values()},resourceByteIdentical=sha(outputs[resource])==sha(resource),scope='Source recompilation and native archive reconstruction in a fresh output directory; still depends on original source/generated headers and installed toolchain packages. Not relocatable distribution, license clearance, functional acceptance or production promotion.')
    (a.dist/'report.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(dict(passed=True,sourceUnits=len(compiled),nativeObjectReuse=False,resourceByteIdentical=report['resourceByteIdentical'])),flush=True)

if __name__=='__main__':main()
