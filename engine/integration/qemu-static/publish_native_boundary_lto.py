# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish selected text from the private native-boundary LTO experiment."""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile


def sha(data): return hashlib.sha256(data).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--campaign',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args();root=args.campaign.resolve();report=json.loads((root/'report.json').read_text())
    assert report['passed'] and not report['promoted'] and len(report['rows'])==56
    for group in ('inputs','protected','artifacts','generated'):
        for file,digest in report[group].items():assert sha(Path(file).read_bytes())==digest,file
    payloads={}
    for file in root.iterdir():
        if file.suffix=='.json':payloads['campaign/'+file.name]=file.read_bytes()
        if file.suffix=='.log' and not any(marker in file.name for marker in ('-compile-','-deps-','-link')):
            payloads['campaign/'+file.name]=file.read_bytes()
    for file in (root/'source').iterdir():payloads['source/'+file.name]=file.read_bytes()
    build=Path(report['reusedBuild']);assert build!=root
    payloads['preserved-build/commands.json']=(build/'commands.json').read_bytes()
    payloads['preserved-build/executed-runner.py']=(build/'source/experiment_native_boundary_lto.py').read_bytes()
    for file in report['generated']:
        path=Path(file);assert path.suffix in ('.json','.rsp')
        payloads['build-metadata/'+path.parent.name+'/'+path.name]=path.read_bytes()
    payloads['source/publish_native_boundary_lto.py']=Path(__file__).read_bytes()
    args.output.mkdir(parents=True,exist_ok=False)
    for name,data in payloads.items():
        assert b'\0' not in data,name
        data.decode('utf-8')
    archive=args.output/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as target:
        for name,data in sorted(payloads.items()):target.writestr(name,data)
    manifest=dict(passed=True,entries={name:sha(data) for name,data in sorted(payloads.items())},archiveSha256=sha(archive.read_bytes()),
                  statistics=report['statistics'],promoted=False,sourceChanged=False,grantsChanged=False,nativeChecksRemoved=False,
                  reusedBuild=str(build),recompiledInMeasurementRun=report['recompiledInThisRun'],
                  limitations=['Seven own units per variant were compiled; remaining 715 objects reused. No clean provider build.',
                               'First run stopped on duplicate backend field while recording its first measurement. Its build was preserved and reused after exact command/dependency checks.',
                               'Six MMIO streams and RAM snapshots matched across canonical/standard/LTO and both backends; no complete candidate CPU/firmware corpus after failed performance gate.',
                               'Owner affinity restored by benchmark; host frequency/load/power scheme not isolated or recorded by this runner.',
                               'IRQ100k remains below real time. No historical 1.714 causality or full-audit acceptance.',
                               'Compiler/link/dependency logs private with receipts; no binaries, third-party bodies or PC telemetry.'])
    (args.output/'manifesto.json').write_text(json.dumps(manifest,indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
    print(json.dumps(dict(passed=True,entries=len(payloads),sha256=manifest['archiveSha256'])))


if __name__=='__main__':main()
