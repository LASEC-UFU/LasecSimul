# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify a fresh v8 build with the reviewed ARM recovery/cache source profile."""
import argparse
import json
from pathlib import Path
import re
import subprocess
from native_packet_sdk import packet,sha,save,environment
from native_owned_update import load,ADMISSION_KIND
from provider_resource_info import inspect
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','parent-native','packet','update','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--executed-loader',type=Path,help='Relocated loader; its bytes must match the trusted current loader')
    p.add_argument('--legacy-definition',action='store_true',help='Also relink the fresh objects with the original 203-export definition')
    a=p.parse_args();native=json.loads(a.native.read_text());parent=json.loads(a.parent_native.read_text())
    assert native['passed'] and parent['passed'];verify(native);verify(parent)
    root=a.packet.resolve();recipe=packet(root);owned=load(root,recipe,a.update)
    assert native['sourceUnits']==722 and not native['nativeObjectReuse']
    assert len(native['commands'])==len(native['objectHashes'])==722
    executions=native['executions'];compiles=[row for row in executions if row['name'].startswith('compile-')]
    assert {row['name'] for row in compiles}=={'compile-%04d'%i for i in range(722)} and len(compiles)==722
    assert all(row['returncode']==0 for row in executions)
    output=Path(native['provider']).parent
    assert native['recipeSha256']==sha(output/'build-recipe.json')
    assert json.loads((output/'build-recipe.json').read_text())==native['ownedUpdate']==owned['identity']
    assert native['baseRecipeSha256']==sha(root/'recipe.json')
    executed_inputs=dict(owned['inputs'])
    checkpoint=owned['data']['version'] in (4,5,6,7,8,9)
    single_capture=owned['data']['version'] in (5,6,7,8,9)
    if a.executed_loader:
        names=['native_owned_update.py']+(['native_checkpoint_update.py'] if checkpoint else [])
        if single_capture:names.append('native_single_capture_update.py')
        if owned['data']['version'] in (6,7,8,9):names.append('native_nvic_snapshot_update.py')
        if owned['data']['version'] in (7,8,9):names.append('native_cpu_numeric_update.py')
        if owned['data']['version'] in (8,9):names.append('native_unit_tb_update.py')
        if owned['data']['version']==9:names.append('native_snapshot_view_update.py')
        for name in names:
            trusted=Path(__file__).with_name(name).resolve();executed=a.executed_loader.resolve().with_name(name)
            assert sha(executed)==executed_inputs.pop(str(trusted))
            executed_inputs[str(executed)]=sha(executed)
    assert native['ownedUpdateInputs']==executed_inputs
    assert native['buildDriverSha256']==sha(Path(__file__).with_name('native_packet_sdk.py'))
    for name,raw in owned['payloads'].items():
        file=output/'source'/Path(name).relative_to('fs')
        for token,value in ((b'@@SOURCE@@',(output/'source').as_posix()),(b'@@OUTPUT@@',output.as_posix()),(b'@@SDK@@',Path(native['sdkRoot']).as_posix())):
            raw=raw.replace(token,value.encode())
        assert file.read_bytes()==raw and native['sourceHashes'][str(file)]==sha(file)
    configuration=json.loads((output/'configuration-report.json').read_text())
    generation=json.loads((output/'generation-report.json').read_text())
    assert configuration['passed'] and configuration['generatedHeaders']==6
    assert configuration['compilerDescriptorsEqual']==2090 and configuration['freshGeneratorCommandsMatched']==287
    assert not configuration['configuredHeaderSnapshotsReused'] and not configuration['generatedMetadataSnapshotsReused']
    assert generation['passed'] and generation['requiredOutputs']==632 and generation['decoderGraphsChecked']==1427
    assert not generation['generatedSnapshotsReused']
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (a.native,a.parent_native,root/'recipe.json',Path(__file__))}
    inputs.update(owned['inputs'])
    inputs.update(executed_inputs)
    for name in ('native_packet_sdk.py','provider_resource_info.py','test_context_retirement.py'):
        file=Path(__file__).with_name(name).resolve();inputs[str(file)]=sha(file)
    tool=Path(native['sdkRoot'])/'bin/objdump.exe';inputs[str(tool)]=sha(tool)
    exports={};imports={};commands=[]
    for label,report in (('parent',parent),('rebuilt',native)):
        argv=[str(tool),'-p',report['provider']]
        result=subprocess.run(argv,env=environment(Path(native['sdkRoot'])),stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=30)
        log=out/(label+'-metadata.log');log.write_bytes(result.stdout);assert result.returncode==0
        commands.append(dict(name=label,command=argv,returncode=0,log=log.name,logSha256=sha(log)))
        text=result.stdout.decode(errors='replace');imports[label]=sorted(set(re.findall(r'DLL Name:\s*(\S+)',text)))
        section=text.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        exports[label]=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M)
    if single_capture:
        assert len(exports['parent'])==len(exports['rebuilt'])==205 and exports['parent']==exports['rebuilt']
        assert not re.search(rb'LQEMU_TEST_[A-Z_]+',Path(native['provider']).read_bytes())
        assert b'single capture reference mismatch' not in Path(native['provider']).read_bytes()
        assert b'nvicSyntheticVectors' not in Path(native['provider']).read_bytes()
        assert b'CPU numeric reference mismatch' not in Path(native['provider']).read_bytes()
        assert b'cpuNumericSynthetic' not in Path(native['provider']).read_bytes()
        assert b'snapshot view reference mismatch' not in Path(native['provider']).read_bytes()
        assert b'snapshotViewCompared' not in Path(native['provider']).read_bytes()
        if owned['data']['version'] in (8,9):
            assert b'unitTbGuard' not in Path(native['provider']).read_bytes()
            assert b'LQEMU_PRIVATE_TB_GUARD' not in Path(native['provider']).read_bytes()
    elif checkpoint:
        assert len(exports['parent'])==204 and len(exports['rebuilt'])==205
        assert [row for row in exports['rebuilt'] if row[2]!='lq_cpu_checkpoint_api']==exports['parent']
        assert next(row[1] for row in exports['rebuilt'] if row[2]=='lq_cpu_checkpoint_api')=='205'
        assert not re.search(rb'LQEMU_TEST_[A-Z_]+',Path(native['provider']).read_bytes())
    elif owned['data']['kind']==ADMISSION_KIND:
        assert len(exports['parent'])==203 and len(exports['rebuilt'])==204
        assert [row for row in exports['rebuilt'] if row[2]!='lq_cpu_io_admission_api']==exports['parent']
        assert next(row[1] for row in exports['rebuilt'] if row[2]=='lq_cpu_io_admission_api')=='204'
    else:assert len(exports['parent'])==203 and exports['parent']==exports['rebuilt']
    assert imports['parent'] and imports['parent']==imports['rebuilt']
    resources={label:{k:v for k,v in inspect(report['provider']).items() if k!='path'} for label,report in (('parent',parent),('rebuilt',native))}
    assert resources['parent']==resources['rebuilt']
    resource=next(row['output'] for row in native['commands'] if row['resource'])
    resource_sha=sha(resource)
    parent_resources=[file for file,digest in parent['objectHashes'].items() if digest==resource_sha]
    assert len(parent_resources)==1 and sha(parent_resources[0])==resource_sha
    legacy=None
    if a.legacy_definition:
        assert owned['data']['kind']==ADMISSION_KIND
        definition=root/'fs/native/arm-frequency-library/checked-arm.def'
        assert sha(definition)==recipe['files']['fs/native/arm-frequency-library/checked-arm.def']['templateSha256']
        inputs[str(definition)]=sha(definition);link=list(native['linkCommand']);current=next(value for value in link if value.endswith('.def'))
        link[link.index(current)]=str(definition);dll=out/'legacy-definition.dll';link[link.index('-o')+1]=str(dll)
        link=[('-Wl,-Map,'+str(out/'legacy.map')) if value.startswith('-Wl,-Map,') else value for value in link]
        log=out/'legacy-link.log'
        with log.open('wb') as stream:result=subprocess.run(link,cwd=native['commands'][0]['cwd'],env=environment(Path(native['sdkRoot'])),stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name='legacy-link',command=link,returncode=result.returncode,log=log.name,logSha256=sha(log)))
        assert not result.returncode,log.read_bytes()[-2500:]
        argv=[str(tool),'-p',str(dll)];result=subprocess.run(argv,env=environment(Path(native['sdkRoot'])),stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=30)
        log=out/'legacy-metadata.log';log.write_bytes(result.stdout);assert not result.returncode
        commands.append(dict(name='legacy-exports',command=argv,returncode=0,log=log.name,logSha256=sha(log)))
        section=result.stdout.decode(errors='replace').split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        rows=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M)
        assert rows==exports['parent']
        legacy=dict(provider=str(dll),sha256=sha(dll),exports=rows,compilerInvoked=False)
        facade=dict(native,legacyDefinitionProvider=str(dll),legacyDefinitionProviderSha256=sha(dll),
            exportOrdinalsPreserved=True,defaultAdmissionEnabled=False,fullNativeRebuild=True)
        save(out/'native-with-legacy-report.json',facade)
    for file,digest in inputs.items():assert sha(file)==digest
    verify(native);verify(parent)
    save(out/'report.json',dict(passed=True,inputs=inputs,commands=commands,nativeReport=str(a.native.resolve()),
        nativeReportSha256=sha(a.native),provider=native['provider'],providerSha256=native['providerSha256'],tcgCacheMiB=64,
        sourceUnits=722,nativeObjectReuse=False,ownedSourceUpdates=len(owned['payloads']),ownedUpdate=owned['identity'],exports=exports,
        imports=imports,resources=resources,resourceObjectEqual=True,resourceObjectSha256=resource_sha,
        parentResourceObject=parent_resources[0],legacyDefinition=legacy,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,sourceUnits=722,exports=len(exports['rebuilt']),providerSha256=native['providerSha256'])))


if __name__=='__main__':main()
