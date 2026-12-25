"""Publish private application/pair integration receipts, not native payloads.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import zipfile
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('campaign','output'):p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args();root=a.campaign.resolve();out=a.output.resolve()
    assembled=json.loads((root/'report.json').read_text());ipc=json.loads((root/'ipc-probe-final/report.json').read_text())
    controls=json.loads((root/'receipt-controls.json').read_text())
    newline_bindings=[]
    assert assembled['passed'] and ipc['passed'] and controls['passed']
    assert assembled['realApplicationEntrypoint'] and len(assembled['reusedCommonObjects'])==80 and len(assembled['compiledMainUnits'])==5
    assert ipc['productionResolverUsed'] and len(ipc['rows'])==7 and len(controls['cases'])==10
    assert all(r['fastSlowEqual'] and r['slowReaderRetained'] and r['pauseRespected'] and r['stopClosed'] for r in ipc['rows'])
    assert len({r['prefixSha256'] for r in ipc['rows']})==1
    for report in (assembled,ipc):
        for group in ('inputs','protected','artifacts'):
            for name,h in report.get(group,{}).items():
                if sha(name)==h:continue
                file=Path(name)
                assert group=='inputs' and file in (ROOT/'scripts/build-fpga-vpi.js',ROOT/'scripts/test-development-flow.js'),name
                executed=root/'source'/file.name
                assert sha(executed)==h and file.read_bytes()==executed.read_bytes().replace(b'\r\n',b'\n'),name
                newline_bindings.append(dict(path=name,executedSha256=h,currentSha256=sha(file),onlyCrLfToLf=True))
    payload={}
    def add(name,file):
        raw=Path(file).read_bytes();raw.decode('utf-8');assert b'\0' not in raw
        assert name not in payload;payload[name]=raw
    for file in root.iterdir():
        if file.is_file() and (file.suffix=='.json' or file.name in ('receipt-controls.log','development-flow.log','normal-vpi-build.log','core-receipt.log','verify-pair.log')):
            add('assembly/'+file.name,file)
    for directory in ('ipc-probe','ipc-probe-final'):
        folder=root/directory
        for file in folder.iterdir():
            if file.is_file() and file.suffix=='.json':add(directory+'/'+file.name,file)
            if file.is_dir() and file.name!='source':
                add(directory+'/'+file.name+'/core.log',file/'core.log')
        if (folder/'source').is_dir():
            for file in (folder/'source').iterdir():add(directory+'/source/'+file.name,file)
    for component in ('core','vpi'):
        binary=Path(assembled[component]);add('receipts/'+binary.name+'.fpga-pair.json',str(binary)+'.fpga-pair.json')
    # Archive executed copies as well as current integration changes. Compiler
    # logs/headers and the actual Core/VPI/runtime binaries remain private.
    for file in (root/'source').iterdir():add('executed/'+file.name,file)
    paths=('scripts/build-all.js','scripts/build-core.js','scripts/build-development.js','scripts/build-fpga-vpi.js',
        'scripts/package-release.js','scripts/test-development-flow.js','scripts/fpga-runtime-pair.js','scripts/test-fpga-runtime-pair.js',
        'engine/integration/qemu-static/assemble_fpga_runtime_pair.py','engine/integration/qemu-static/publish_fpga_runtime_pair.py',
        'extension/test/e2e/run-fpga-paired-runtime.cjs')
    base=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip()
    for name in paths:
        add('after/'+name,ROOT/name)
        result=subprocess.run(['git','show',base+':'+name],cwd=ROOT,stdout=subprocess.PIPE,stderr=subprocess.DEVNULL)
        if result.returncode==0:
            result.stdout.decode('utf-8');payload['before/'+name]=result.stdout
    out.mkdir(parents=True,exist_ok=False);archive=out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for name,raw in sorted(payload.items()):z.writestr(name,raw)
    save(out/'manifesto.json',dict(passed=True,baseCommit=base,archive=archive.name,archiveSha256=sha(archive),entries=len(payload),
        entrySha256={name:hashlib.sha256(raw).hexdigest() for name,raw in payload.items()},
        realApplicationEntrypoint=True,mainSourceCount=85,reusedCommonObjects=80,compiledMainUnits=5,
        receiptControls=10,ipcCases=7,commonAudioPrefixRowsPerCase=4096,commonPrefixSha256=ipc['rows'][0]['prefixSha256'],
        productionResolverUsed=True,packagedLayoutWithSpaces=True,normalVpiBuilderUsed=True,
        compilerJobsMaximum=1,incrementalAssembly=True,cleanBuild=False,guiTested=False,newlineBindings=newline_bindings,
        completeInstallerProduced=False,binariesIncluded=False,thirdPartyBodiesIncluded=False,privatePcLogsIncluded=False,
        fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),ipcCases=7)))


if __name__=='__main__':main()
