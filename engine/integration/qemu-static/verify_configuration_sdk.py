"""Bind a fresh ARM configure result to its relocated configuration runtime.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import subprocess
from native_packet_sdk import sha,save
from configuration_sdk_provider import inventory
from native_configuration_graph import fingerprint,FROZEN_COMPILER_SIGNATURE


def main():
    assert __debug__
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('package','sdk-root','configuration','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    package=args.package.resolve()
    sdk=args.sdk_root.resolve()
    configuration=args.configuration.resolve()
    descriptor=package/'configuration-sdk.json'
    assert sha(descriptor)==(package/'configuration-sdk.sha256').read_text().strip()
    model=json.loads(descriptor.read_text())
    assert inventory(sdk)==model['files'],'configuration changed the SDK inventory'
    upstream=json.loads((configuration/'report.json').read_text())
    assert upstream['passed'] and upstream['allSixHeaderTemplatesEqual'] and upstream['allMesonCompilerCommandsEqual']
    assert upstream['freshGeneratorCommandsMatched']==287 and upstream['compilerJobsLimit']==2
    assert not upstream['oldSourceOrBuildInMesonGraph'] and upstream['frozenSourcesOverlaid']==0
    launch=json.loads((configuration/'launch.json').read_text())
    for name in launch['inputs']:
        path=Path(name)
        if path.name in ('bash.exe','ninja.exe','python.exe'):
            assert path.resolve().is_relative_to(sdk),'configuration runtime outside restored SDK'
    records=json.loads((configuration/'compiler-descriptors.json').read_text())
    assert len(records)==2090 and fingerprint(records)==FROZEN_COMPILER_SIGNATURE
    python=sdk/'ucrt64/bin/python.exe'
    script='import sys,json; print(json.dumps(dict(executable=sys.executable,prefix=sys.prefix,basePrefix=sys.base_prefix,paths=sys.path)))'
    done=subprocess.run([str(python),'-I','-S','-B','-c',script],capture_output=True)
    assert done.returncode==0,'restored Python runtime failed'
    runtime=json.loads(done.stdout)
    for name in ('executable','prefix','basePrefix'):
        assert Path(runtime[name]).resolve().is_relative_to(sdk),'Python runtime retained original prefix'
    assert all(Path(name).resolve().is_relative_to(sdk) for name in runtime['paths'])
    forbidden=('c:/sourcecode/tools/msys64','c:/sourcecode/lasecsimul/build/qemu/windows/python')
    inspected=[]
    for path in (configuration/'out/compile_commands.json',configuration/'out/build.ninja',
        configuration/'out/pyvenv/pyvenv.cfg',configuration/'report.json',configuration/'launch.json'):
        text=path.read_text(encoding='utf-8').lower().replace('\\','/')
        while '//' in text:text=text.replace('//','/')
        assert not any(prefix in text for prefix in forbidden),('original runtime path retained',path)
        inspected.append(dict(path=str(path),sha256=sha(path)))
    assert inventory(sdk)==model['files'],'runtime verification changed SDK inventory'
    output=args.output.resolve()
    output.mkdir(parents=True,exist_ok=False)
    save(output/'report.json',dict(passed=True,configurationSdkSha256=sha(descriptor),
        upstreamReportSha256=sha(configuration/'report.json'),sdkFiles=len(model['files']),sdkUnchanged=True,
        runtime=runtime,inspectedRuntimeReferences=inspected,originalRuntimePrefixesAbsent=True,
        compilerDescriptors=2090,compilerSignature=FROZEN_COMPILER_SIGNATURE,generatorCommands=287,
        allSixHeadersEqual=True,frozenSourceOverlays=0,compilerJobsLimit=2,
        nativeProviderRebuilt=False,processAndFileClosureProved=False,sourceCorrespondenceComplete=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,sdkFiles=len(model['files']),compilerDescriptors=2090,restoredPythonBase=True)))


if __name__=='__main__':main()
