"""Execute the official Windows Core from a verified full-build report.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--core-report',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);report=json.loads(a.core_report.read_text(encoding='utf-8'));assert report['passed']
    core=Path(report['build'])/'lasecsimul-core.exe';assert sha(core)==report['artifacts'][str(core)]
    source=ROOT/'engine/integration/qemu-static/windows_core_ipc.cjs';node=Path('C:/Program Files/nodejs/node.exe')
    inputs={str(a.core_report.resolve()):sha(a.core_report),str(core):sha(core),str(source):sha(source),str(node):sha(node),str(Path(__file__).resolve()):sha(__file__)}
    (out/'windows_core_ipc.cjs').write_bytes(source.read_bytes());(out/'replay.py').write_bytes(Path(__file__).read_bytes())
    env=dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];cmd=list(map(str,[node,source,core]))
    with (out/'ipc.log').open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=60)
    commands=[dict(name='official-core-ipc',command=cmd,returncode=r.returncode,log='ipc.log',logSha256=sha(out/'ipc.log'))];save(out/'commands.json',commands)
    assert r.returncode==0,(out/'ipc.log').read_text(errors='replace');assert 'shutdown=clean' in (out/'ipc.log').read_text()
    for path,digest in inputs.items():assert sha(path)==digest,path
    save(out/'report.json',dict(passed=True,compiler=report['compiler'],inputs=inputs,commands=commands,compilerJobs=0,testsSequential=True,
        automaticPacingBenchmarked=False,nativeCpuFirmwareExecuted=False,fullAuditComplete=False))
    print('WINDOWS OFFICIAL CORE IPC passed=1')


if __name__=='__main__':main()
