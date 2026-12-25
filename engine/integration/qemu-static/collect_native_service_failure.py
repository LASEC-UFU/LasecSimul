"""Archive text evidence for native ARM failed service cleanup.
Native/SDK source bodies, binaries and private PC logs are excluded.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import subprocess
from zipfile import ZipFile,ZipInfo,ZIP_DEFLATED
from native_packet_sdk import environment,sha,save
from test_context_retirement import verify
from provider_resource_info import inspect


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('root','core','core-evidence','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[])
    a=p.parse_args();root=a.root.resolve();out=a.output.resolve();assert not out.exists()
    report=json.loads((root/'report.json').read_text(encoding='utf-8'));assert report['passed']
    dual=report.get('twoCoreM4FailureMatrixAccepted',False)
    if dual:
        assert report['baselineRefusals']==8 and report['failedBootstrapClosures']==158 and len(report['cases'])==166
        assert Counter((r['baseline'],r['count'],r['mode']) for r in report['cases'])=={
            (True,1,1):4,(True,2,1):4,(False,1,0):22,(False,1,2):22,(False,1,4):6,
            (False,2,0):44,(False,2,2):44,(False,2,4):12,(False,2,8):8}
    else:
        assert report['baselineRefusals']==4 and report['failedBootstrapClosures']==50 and len(report['cases'])==54
        assert Counter((r['baseline'],r['mode']) for r in report['cases'])=={(True,1):4,(False,0):22,(False,2):22,(False,4):6}
    for file,digest in report['inputs'].items():assert sha(file)==digest,file
    parent_path=next(Path(f) for f in report['inputs'] if Path(f).name=='report.json' and 'native reduced build' in f)
    parent=json.loads(parent_path.read_text(encoding='utf-8'));verify(parent)
    builds={name:json.loads(Path(file).read_text(encoding='utf-8')) for name,file in report['builds'].items()}
    changed=2 if dual else 1
    for record in builds.values():
        verify(record);assert record['nativeObjectReuse'] and record['recompiledUnits']==changed and record['reusedObjects']==722-changed
    product=builds['product'];assert not product['diagnosticHooks']
    old_stage=Path(parent['provider']).parent/'source';new_stage=Path(product['provider']).parent/'source'
    old_sources={Path(f).relative_to(old_stage).as_posix():h for f,h in parent['sourceHashes'].items()}
    new_sources={Path(f).relative_to(new_stage).as_posix():h for f,h in product['sourceHashes'].items()}
    assert old_sources.keys()==new_sources.keys() and len(old_sources)==2099
    delta=[name for name in old_sources if old_sources[name]!=new_sources[name]]
    expected_delta=['project/engine/cpu/tcg/'+name for name in (('arm_core.c','arm_service.h','arm_service.inc') if dual else ('arm_service.inc',))]
    assert sorted(delta)==sorted(expected_delta),delta
    core=json.loads(a.core.read_text(encoding='utf-8'));assert core['passed'] and core['providerSha256']==product['providerSha256']
    assert core['fixtureProcesses']==34 and core['nativeProcesses']==12 and core['clockProcesses']==4 and len(core['cases'])==58
    for file,digest in {**core['inputs'],**core['artifacts']}.items():assert sha(file)==digest,file
    core_evidence=json.loads(a.core_evidence.read_text(encoding='utf-8'))
    assert core_evidence['passed'] and core_evidence['providerSha256']==product['providerSha256']
    assert sha(a.core_evidence.parent/core_evidence['archive'])==core_evidence['archiveSha256']
    payload={};transcoded=[]
    def add_bytes(name,raw):
        try:raw.decode('utf-8')
        except UnicodeDecodeError:
            assert name.endswith('.log');transcoded.append(dict(entry=name,originalSha256=hashlib.sha256(raw).hexdigest(),encoding='cp1252'));raw=raw.decode('cp1252').encode('utf-8')
        assert b'\0' not in raw and name not in payload;payload[name]=raw
    def add(name,file):add_bytes(name,Path(file).read_bytes())
    metadata={};tool=Path(product['sdkRoot'])/'bin/objdump.exe';exports={};imports={}
    tools={Path(file).resolve():digest for file,digest in parent['externalHashes'].items()}
    assert sha(tool)==tools[tool.resolve()]
    for label,record in (('parent',parent),('product',product)):
        command=[str(tool),'-p',record['provider']];result=subprocess.run(command,env=environment(Path(product['sdkRoot'])),stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=30);assert result.returncode==0
        add_bytes('metadata/'+label+'.log',result.stdout);text=result.stdout.decode(errors='replace')
        section=text.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        exports[label]=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M)
        imports[label]=sorted(set(re.findall(r'DLL Name:\s*(\S+)',text)))
        metadata[label]=dict(command=command,toolSha256=sha(tool),logSha256=hashlib.sha256(result.stdout).hexdigest())
    assert len(exports['parent'])==203 and exports['parent']==exports['product']
    assert len(imports['parent'])==22 and imports['parent']==imports['product']
    resources={label:{k:v for k,v in inspect(record['provider']).items() if k!='path'} for label,record in (('parent',parent),('product',product))}
    assert resources['parent']==resources['product']
    add_bytes('metadata/report.json',(json.dumps(dict(passed=True,commands=metadata,exports=exports,imports=imports,resources=resources),indent=2)+'\n').encode())
    for name in ('report.json','epoch.json','commands.json','cases.json'):add('campaign/'+name,root/name)
    for row in report['commands']:assert sha(root/row['log'])==row['logSha256'];add('logs/'+row['log'],root/row['log'])
    for label,file in report['builds'].items():
        file=Path(file);add('builds/'+label+'/report.json',file);add('builds/'+label+'/provider.map',file.parent/'provider.map')
    for file in (root/'own-sources').rglob('*'):
        if file.is_file():add('source/'+file.relative_to(root/'own-sources').as_posix(),file)
    for name in ('collect_native_service_failure.py','provider_resource_info.py'):
        add('source/engine/integration/qemu-static/'+name,Path(__file__).with_name(name))
    history=[];project=Path(__file__).resolve().parents[3]
    for index,directory in enumerate(a.history):
        epoch=json.loads((directory/'epoch.json').read_text(encoding='utf-8'))
        expected={Path(file).resolve():digest for file,digest in epoch['inputs'].items()}
        for file in (directory/'own-sources').rglob('*'):
            if file.is_file():
                relative=file.relative_to(directory/'own-sources');assert sha(file)==expected[(project/relative).resolve()]
                add('history/'+str(index)+'/source/'+relative.as_posix(),file)
        for file in directory.iterdir():
            if file.is_file() and file.suffix in ('.json','.log'):add('history/'+str(index)+'/'+file.name,file)
        history.append(dict(epochSha256=sha(directory/'epoch.json'),includedAsHistoricalOnly=True))
    add('core/report.json',a.core);add('core/manifesto.json',a.core_evidence)
    out.mkdir(parents=True);archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'w',compression=ZIP_DEFLATED,compresslevel=9) as zip:
        for name,raw in sorted(payload.items()):
            info=ZipInfo(name,(1980,1,1,0,0,0));info.compress_type=ZIP_DEFLATED;zip.writestr(info,raw)
    with ZipFile(archive) as zip:assert zip.testzip() is None and all(zip.read(name)==raw for name,raw in payload.items())
    save(out/'manifesto.json',dict(passed=True,entries=len(payload),archive=archive.name,archiveSha256=sha(archive),
        entrySha256={n:hashlib.sha256(raw).hexdigest() for n,raw in sorted(payload.items())},transcodedLogs=transcoded,history=history,
        baselineRefusals=report['baselineRefusals'],failedBootstrapClosures=report['failedBootstrapClosures'],requestedCores=2 if dual else 1,
        callerFiberCases=66 if dual else 22,pinnedGraphCases=26 if dual else 6,peerGraphPinCases=8 if dual else 0,
        twoCoreM4FailureMatrixAccepted=dual,productProviderSha256=product['providerSha256'],recompiledUnits=changed,reusedObjects=722-changed,nativeObjectReuse=True,
        productSourceDelta=delta,exports=203,imports=22,resourceEqual=True,coreNativeProcesses=16,coreLogicalSessions=792,
        coreEvidenceSha256=core_evidence['archiveSha256'],fullCoreRebuilt=False,fullNativeRebuild=False,
        allTwoCoreFailureShapesAccepted=False,runtimeRestartAccepted=False,unloadAccepted=False,fullR01Complete=False,
        sourceAndSdkBodiesIncluded=False,binariesIncluded=False,privatePcLogsIncluded=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
