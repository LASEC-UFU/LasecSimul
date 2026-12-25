# SPDX-License-Identifier: GPL-3.0-or-later
"""Seal own sources, functional evidence and paired cache-budget observations."""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
import zipfile


def sha(data):return hashlib.sha256(data).hexdigest()


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','validation','pressure','output'):p.add_argument('--'+name,type=Path,required=True)
    args=p.parse_args();repo=Path(__file__).resolve().parents[3]
    build=json.loads((args.build/'report.json').read_text());test=json.loads((args.validation/'report.json').read_text())
    pressure=json.loads((args.pressure/'report.json').read_text());assert pressure['passed'] and pressure['negativeControls']==3
    small=next(row for row in pressure['rows'] if row['variant']=='diagnostic-1');large=next(row for row in pressure['rows'] if row['variant']=='diagnostic-64')
    assert small['firstPassFlushes']>large['firstPassFlushes'] and small['secondPassFlushes']>large['secondPassFlushes']
    assert not next(row for row in pressure['rows'] if row['variant']=='actual-64')['counterAvailable']
    assert build['passed'] and test['passed'] and len(test['corpus'])==147 and len(test['performance'])==56 and len(test['memory'])==12
    before={repo/('engine/cpu/tcg/'+name):args.build/'source'/('before-'+name) for name in ('arm_runtime.c','arm_service.inc')}
    bindings=[]
    for report in (build,test,pressure):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():
                path=Path(file)
                if sha(path.read_bytes())!=digest:
                    assert path in before,file
                    snapshot=before[path];assert sha(snapshot.read_bytes())==digest
                    bindings.append(dict(original=file,executedSnapshot=str(snapshot),sha256=digest))
    payloads={};filtered_logs={}
    for label,root in (('build',args.build),('validation',args.validation),('pressure',args.pressure)):
        for file in root.iterdir():
            if file.suffix=='.json':
                if file.name=='memory.json':continue
                if label=='validation' and file.name=='report.json':
                    public=dict(test);public.pop('memory');public['privateOriginalReportSha256']=sha(file.read_bytes())
                    payloads[label+'/'+file.name]=(json.dumps(public,indent=2)+'\n').encode()
                else:payloads[label+'/'+file.name]=file.read_bytes()
            if label=='validation' and file.suffix=='.log':
                raw=file.read_bytes();lines=raw.splitlines(keepends=True)
                filtered=b''.join(line for line in lines if not line.startswith(b'SERVICE_RESOURCE_SAMPLE='))
                payloads[label+'/'+file.name]=filtered
                if filtered!=raw:filtered_logs[file.name]=dict(originalSha256=sha(raw),publishedSha256=sha(filtered),removedResourceRows=sum(line.startswith(b'SERVICE_RESOURCE_SAMPLE=') for line in lines))
            if label=='pressure' and file.suffix=='.log' and file.name.startswith(('test-','negative-')):payloads[label+'/'+file.name]=file.read_bytes()
        if label=='build':
            for file in (root/'source').iterdir():payloads['build/source/'+file.name]=file.read_bytes()
    pairs=[]
    for compiler in ('gcc','msvc'):
        for mode in ('normal','frontier','throw'):
            a=next(row for row in test['memory'] if row['compiler']==compiler and row['mode']==mode and row['variant']=='default')
            b=next(row for row in test['memory'] if row['compiler']==compiler and row['mode']==mode and row['variant']=='cache64')
            pairs.append(dict(compiler=compiler,mode=mode,defaultPrivateBytes=a['privateBytes'],cache64PrivateBytes=b['privateBytes'],savedPrivateBytes=a['privateBytes']-b['privateBytes'],
                              defaultWorkingSetBytes=a['workingSetBytes'],cache64WorkingSetBytes=b['workingSetBytes'],defaultHandles=a['handles'],cache64Handles=b['handles']))
    payloads['memory-comparisons.json']=(json.dumps(pairs,indent=2)+'\n').encode()
    own=('build_arm_cache_candidate.py','test_arm_cache_candidate.py','test_native_cache_pressure.py','publish_arm_cache_budget.py')
    for name in own:payloads['after/engine/integration/qemu-static/'+name]=(Path(__file__).parent/name).read_bytes()
    payloads['after/engine/tests/native_cache_pressure.cpp']=(repo/'engine/tests/native_cache_pressure.cpp').read_bytes()
    for directory in args.pressure.glob('probe-*'):
        for file in directory.iterdir():
            if file.suffix in ('.c','.inc','.json','.rsp'):payloads['pressure/'+directory.name+'/'+file.name]=file.read_bytes()
    promoted=[]
    for name in ('arm_runtime.c','arm_service.inc'):
        current=repo/'engine/cpu/tcg'/name;candidate=args.build/'source'/name
        assert current.read_bytes()==candidate.read_bytes()
        payloads['after/engine/cpu/tcg/'+name]=current.read_bytes();promoted.append(str(current.relative_to(repo)))
    args.output.mkdir(parents=True,exist_ok=False)
    for name,data in payloads.items():
        assert b'\0' not in data,name
        data.decode('utf-8')
    archive=args.output/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as target:
        for name,data in sorted(payloads.items()):target.writestr(name,data)
    manifest=dict(passed=True,entries={name:sha(data) for name,data in sorted(payloads.items())},archiveSha256=sha(archive.read_bytes()),
        memoryComparisons=pairs,medianSavedPrivateBytes=statistics.median(row['savedPrivateBytes'] for row in pairs),statistics=test['statistics'],
        historicalSourceBindings=bindings,promotedSourceFiles=promoted,installedProviderReplaced=False,cacheMiB=64,corpusProcesses=147,performanceWindows=56,
        pressure=pressure['rows'],pressureNegativeControls=3,filteredLogs=filtered_logs,
        limits=['ARM legacy/service only, Xtensa unchanged. One native unit rebuilt and 721 reused, not a clean provider build.',
                'Corpus compares every byte except exact expected cache-release size and existing idle-client host retry counter.',
                'Private commitment and resident working set differ; no claim that 960 MiB of physical RAM was previously occupied.',
                'No PC crash diagnosis or thermal claim; resource rows and compiler logs remain private with receipts.',
                'Installed provider and frozen source packets unchanged. New native builds must include the two updated own sources.',
                'IRQ100k real time, full lifecycle/unload, long soak, all platforms/hardware, clean distribution/source/SDK/licenses/CI remain open.'])
    (args.output/'manifesto.json').write_text(json.dumps(manifest,indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
    print(json.dumps(dict(passed=True,entries=len(payloads),sha256=manifest['archiveSha256'],medianSavedPrivateMiB=manifest['medianSavedPrivateBytes']/2**20)))


if __name__=='__main__':main()
