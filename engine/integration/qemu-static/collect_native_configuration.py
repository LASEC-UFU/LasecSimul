"""Publish native configure evidence as hashes, descriptors and own tools.
No configure/SDK source bodies, compiler output or binaries are published.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import zipfile
from native_packet_sdk import save,sha


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('configuration','controls','output'):
        p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--history',type=Path,action='append',default=[])
    a = p.parse_args()
    root,controls,out = a.configuration.resolve(),a.controls.resolve(),a.output.resolve()
    config = json.loads((root/'report.json').read_text())
    tests = json.loads((controls/'report.json').read_text())
    assert config['passed'] and tests['passed'] and config['allSixHeaderTemplatesEqual']
    assert config['allMesonCompilerCommandsEqual'] and not config['configurationRecipeOriginsDereferenced']
    assert config['offline'] and config['frozenSourceTemplatesChecked']==1515 and config['frozenSourcesOverlaid']==0
    assert tests['mesonCompilerCommandsChecked']==2090 and tests['configurationHeadersChecked']==6
    assert not out.exists()
    payload = {}

    def add(name,path,digest=None):
        path = Path(path)
        raw = path.read_bytes()
        assert digest is None or sha(path)==digest,path
        raw.decode('utf-8')
        assert b'\0' not in raw and name not in payload,name
        payload[name] = raw

    for report_name,report in (('configuration',config),('controls',tests)):
        for name,digest in report['inputs'].items():
            path = Path(name)
            if report_name=='configuration' and path.name in ('probe_native_configuration.py','native_configuration_graph.py'):
                snapshot = root/'own-source-snapshot'/path.name
                add('history/configuration-run/'+path.name,snapshot,digest)
            else:
                assert sha(path)==digest,path
        add('reports/'+report_name+'.json',(root if report_name=='configuration' else controls)/'report.json')
    for name in ('source-inputs.json','source-materialization.json','launch.json','commands.json','header-comparisons.json','compile-graph.json'):
        add('configuration/'+name,root/name)
    for name in ('verified-compile-graph.json','cases.json'):
        add('controls/'+name,controls/name)
    profile = next(Path(name) for name in config['inputs'] if Path(name).name.startswith('lqemu-native-configuration-profile-'))
    add('configuration/profile.json',profile,config['inputs'][str(profile)])
    # CLI rejection logs contain only our own preflight tracebacks. Configure,
    # Meson probe and Ninja output remain private; their hashes are recorded.
    for row in tests['commands']:
        add('controls/logs/'+row['log'],controls/row['log'],row['logSha256'])
    sources = ('probe_native_configuration.py','native_configuration_graph.py','test_native_configuration.py','collect_native_configuration.py')
    for name in sources:
        add('source/'+name,Path(__file__).with_name(name))
    for index,history in enumerate(a.history):
        prefix = 'history/attempt-%d/'%index
        for name in ('failure.json','report.json','commands.json','compile-graph.json','source-git-provenance.json'):
            if (history/name).is_file():
                add(prefix+name,history/name)
        directory = history/'own-source-snapshot'
        if directory.is_dir():
            for path in directory.glob('*.py'):
                assert path.name in sources
                add(prefix+'source/'+path.name,path)
        materialization = history/'source-materialization.json'
        if materialization.is_file():
            data = json.loads(materialization.read_text())
            # Retain the drift account without duplicating the full 11k
            # source hash inventory for every intermediate configuration.
            raw = (json.dumps({k:v for k,v in data.items() if k!='files'},indent=2)+'\n').encode()
            payload[prefix+'materialization-summary.json'] = raw
    assert sha(root/'source-inputs.json')==config['sourceInventorySha256']
    assert sha(root/'source-materialization.json')==config['sourceMaterializationSha256']
    assert sha(root/'compile-graph.json')==config['compileGraphSha256']
    baseline = subprocess.check_output(['git','rev-parse','HEAD'],text=True).strip()
    out.mkdir(parents=True)
    archive = out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,raw in sorted(payload.items()):
            info = zipfile.ZipInfo(name,(1980,1,1,0,0,0))
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info,raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and len(z.namelist())==len(payload)
        for name,raw in payload.items():
            assert z.read(name)==raw
    save(out/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),entries=len(payload),
        entrySha256={name:hashlib.sha256(raw).hexdigest() for name,raw in sorted(payload.items())},baselineCommit=baseline,
        configurationReport=str(root/'report.json'),configurationReportSha256=sha(root/'report.json'),
        controlsReport=str(controls/'report.json'),controlsReportSha256=sha(controls/'report.json'),
        sourceFiles=config['originalSourceFiles'],frozenSourceTemplates=1515,frozenOverlaysInExplicitReplay=0,
        configurationHeadersReproduced=6,fullMesonCompileDescriptorsEqual=2090,controls=len(tests['cases']),
        mesonVersion='1.5.0',offline=True,maximumNinjaJobs=2,compilerFlagsDropped=False,
        explicitSourceAndProfile=True,recipeOriginsDereferencedForConfiguration=False,
        oldSourceOrBuildInDeclaredMesonGraph=False,fullProcessAndFileClosureProved=False,
        nativeRecipeIntegrated=False,configurationSnapshotsRetired=0,remainingFrozenNativeOutputs=10,
        nativeProviderRebuilt=False,coreCorpusRerun=False,fullSdkProvisioned=False,
        thirdPartySourceBodiesIncluded=False,ownSourceIncluded=True,binariesIncluded=False,
        configureAndCompilerOutputIncluded=False,privatePcLogsIncluded=False,performanceGainMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive))),flush=True)


if __name__ == '__main__':
    main()
