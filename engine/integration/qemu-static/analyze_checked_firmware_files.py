"""Verify frozen file-loader/Core IPC campaigns and package metadata, without native binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse, hashlib, json, struct, zipfile
from collections import Counter
from pathlib import Path

def sha(path): return hashlib.sha256(Path(path).read_bytes()).hexdigest()

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--root',type=Path,required=True)
    p.add_argument('--output-prefix',type=Path,required=True)
    a=p.parse_args(); items={}; reports=[]
    for label in ('first','smoke','final','ordered','client'):
        dist=a.root/('arm-core-files-'+label); path=dist.with_suffix('.json')
        manifest=json.loads((dist/'prebuild-sources.json').read_text())
        members=json.loads((dist/'prebuild-source-members.json').read_text())
        with zipfile.ZipFile(dist/'prebuild-sources.zip') as z:
            assert set(z.namelist())==set(members.values())
            for name,digest in manifest.items(): assert hashlib.sha256(z.read(members[name])).hexdigest()==digest,name
        if label in ('ordered','client'):
            for name,digest in manifest.items(): assert sha(name)==digest,name
        for name in ('prebuild-sources.json','prebuild-source-members.json','prebuild-objects.json'):
            if (dist/name).exists(): items[label+'/'+name]=(dist/name).read_bytes()
        for log in dist.glob('*.log'): items[label+'/'+log.name]=log.read_bytes()
        if label=='first':
            assert not path.exists()
            assert b'CHECK' in (dist/'build-1.log').read_bytes()
            reports.append(dict(label=label,passed=False,phase='build',reason='test helper referenced CHECK before its definition'))
            continue
        r=json.loads(path.read_text());assert r['passed']==(label!='final') and r['sourceBindings']==manifest
        assert sha(dist/'prebuild-sources.zip')==r['sourceZipSha256']
        if label=='client': assert 'Resultado: 15 passaram, 0 falharam' in (dist/'run-1.log').read_text(encoding='utf-8')
        for index,run in enumerate(r['runs']):
            log=dist/f'case-{index}.log' if label!='client' else dist/f'run-{index}.log'
            if not log.exists() and label=='client':
                matches=[q for q in dist.glob('*.log') if sha(q)==run['logSha256']];assert matches;log=matches[0]
            assert sha(log)==run['logSha256']
            if label=='final' and index==4:
                assert run['returncode']==1 and not run['passed'] and 'telemetria adiada' in run['output']
                continue
            assert run['returncode']==0
            if label!='client':
                assert run['passed'] and not run['timedOut']
                assert log.read_bytes().decode(errors='replace')==run['output']
                if run['kind'] in ('mcu','file-mcu') and run['mode']!='bad-width':
                    edge=lambda n:run['origin']+(n*10**9+run['hz']-1)//run['hz']
                    assert f"write={edge(3)} read={edge(4)} echo={edge(5)} value=1 pins=3.3V arena=absent" in run['output']
                if run['kind']=='ipc': assert 'refused=6 loaded=1 identity=1 gpio=1 arena=absent stopped=1' in run['output']
        if label!='client':
            for exe in r['executables'].values(): assert sha(exe['path'])==exe['sha256']
            assert sha(r['dll'])==r['dllSha256']
            for name,digest in r['preserved'].items(): assert sha(name)==digest,name
            before=json.loads((dist/'prebuild-objects.json').read_text())
            assert r['unchangedObjects']=={n:d for n,d in before.items() if r['objects'].get(n)==d}
            if label=='ordered':
                assert len(r['runs'])==105
                assert Counter(x['kind'] for x in r['runs'])=={'cold':1,'file-mcu':16,'ipc':12,'mcu':18,'continuous':14,'driver':28,'session':14,'scheduler':1,'legacy-mcu':1}
                for name,digest in r['objects'].items(): assert sha(name)==digest,name
                assert 'valid=8' in r['runs'][0]['output'] and 'refused=33' in r['runs'][0]['output']
                assert sum(x['mode']=='bin-unicode' for x in r['runs'])==2
                elf=Path(r['fileFixtures']['elf']).read_bytes()
                ph=struct.unpack_from('<I',elf,28)[0]
                text=struct.unpack_from('<8I',elf,ph); data=struct.unpack_from('<8I',elf,ph+32)
                assert text[0]==data[0]==1 and text[2]==text[3]==0x08000000
                assert data[2]==0x20000000 and data[3]==0x08000300 and data[4:6]==(4,8)
                assert elf[data[1]:data[1]+4]==bytes.fromhex('deadbeef')
                assert struct.unpack_from('<II',elf,text[1])==(0x2001f000,0x08000101)
        items[label+'/report.json']=path.read_bytes()
        reports.append(dict(label=label,passed=r['passed'],runs=len(r['runs']),sha256=sha(path),unchangedObjects=len(r.get('unchangedObjects',{}))))
    items['analyzer.py']=Path(__file__).read_bytes()
    archive=a.output_prefix.with_name(a.output_prefix.name+'-evidence.zip')
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,data in items.items(): z.writestr(name,data)
    result=dict(passed=True,finalCases=105,loaderValid=8,loaderRefused=33,ipcCases=12,ipcRefusals=72,clientTests=15,reports=reports,
                archive=archive.name,archiveSha256=sha(archive),members={n:hashlib.sha256(b).hexdigest() for n,b in items.items()},
                limitations=['Explicit API/IPC backend selection; no UI selector or full STM32 board acceptance',
                              'Static ARM ELF32/bin, fixed-frequency M4F, read-only aliases and compatible 32-bit modules',
                              'No writable alias coherence, native queue replacement, restart/unload, license or throughput acceptance'])
    a.output_prefix.with_name(a.output_prefix.name+'-campaign.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(dict(passed=True,finalCases=105,archiveBytes=archive.stat().st_size)))

if __name__=='__main__': main()
