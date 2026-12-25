# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify a fresh v8 build with the reviewed ARM recovery/cache source profile."""
import argparse
import json
from pathlib import Path
import re
import subprocess
from native_packet_sdk import packet,sha,save,environment
from native_owned_update import load
from provider_resource_info import inspect
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','parent-native','packet','update','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--executed-loader',type=Path,help='Relocated loader; its bytes must match the trusted current loader')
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
    if a.executed_loader:
        trusted=Path(__file__).with_name('native_owned_update.py').resolve();executed=a.executed_loader.resolve()
        assert sha(executed)==executed_inputs.pop(str(trusted))
        executed_inputs[str(executed)]=sha(executed)
    assert native['ownedUpdateInputs']==executed_inputs
    assert native['buildDriverSha256']==sha(Path(__file__).with_name('native_packet_sdk.py'))
    for name,raw in owned['payloads'].items():
        file=output/'source'/Path(name).relative_to('fs')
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
    assert len(exports['parent'])==203 and exports['parent']==exports['rebuilt']
    assert imports['parent'] and imports['parent']==imports['rebuilt']
    resources={label:{k:v for k,v in inspect(report['provider']).items() if k!='path'} for label,report in (('parent',parent),('rebuilt',native))}
    assert resources['parent']==resources['rebuilt']
    resource=next(row['output'] for row in native['commands'] if row['resource'])
    resource_sha=sha(resource)
    parent_resources=[file for file,digest in parent['objectHashes'].items() if digest==resource_sha]
    assert len(parent_resources)==1 and sha(parent_resources[0])==resource_sha
    for file,digest in inputs.items():assert sha(file)==digest
    verify(native);verify(parent)
    save(out/'report.json',dict(passed=True,inputs=inputs,commands=commands,nativeReport=str(a.native.resolve()),
        nativeReportSha256=sha(a.native),provider=native['provider'],providerSha256=native['providerSha256'],tcgCacheMiB=64,
        sourceUnits=722,nativeObjectReuse=False,ownedSourceUpdates=len(owned['payloads']),ownedUpdate=owned['identity'],exports=exports,
        imports=imports,resources=resources,resourceObjectEqual=True,resourceObjectSha256=resource_sha,
        parentResourceObject=parent_resources[0],fullAuditComplete=False))
    print(json.dumps(dict(passed=True,sourceUnits=722,exports=203,providerSha256=native['providerSha256'])))


if __name__=='__main__':main()
