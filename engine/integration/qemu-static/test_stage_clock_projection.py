"""Compare the pure staging overlay to the previous CLI, without changing references.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,hashlib,json,subprocess
from pathlib import Path
import stage_clock
ROOT=Path(__file__).resolve().parents[3]
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser();p.add_argument('--reference',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);tree=out/'tree';tree.mkdir()
    names=('accel/tcg/icount-common.c','include/sysemu/cpu-timers.h','system/vnext_b.c')
    original={n:(a.reference/n).read_text() for n in names}
    protected={str(a.reference/n):sha(a.reference/n) for n in names}
    old=subprocess.check_output(['git','show','HEAD:engine/integration/qemu-static/stage_clock.py'],cwd=ROOT).decode()
    scope={'__name__':'old_stage_clock','__file__':str(ROOT/'engine/integration/qemu-static/stage_clock.py')};exec(compile(old,'previous-stage-clock','exec'),scope)
    def git(*args):subprocess.run(['git','-C',str(tree),'-c','core.autocrlf=false',*args],check=True,capture_output=True)
    git('init');
    for n,text in original.items():dest=tree/n;dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(text.encode())
    git('add','.');git('-c','user.name=LQEMU test','-c','user.email=lqemu-test@example.invalid','commit','-m','input fixture')
    payloads,sources=stage_clock.project_clock_files(original);scope['stage'](tree)
    for n,data in payloads.items():assert (tree/n).read_bytes()==data,n
    marker=tree/'.lqemu-rational-clock.json';before=sha(marker);stage_clock.stage(tree);assert sha(marker)==before
    changed=tree/names[0];changed.write_bytes(changed.read_bytes()+b'\n/* unrecorded edit */\n')
    refused=False
    try:stage_clock.stage(tree)
    except ValueError as error:refused='unrecorded changes' in str(error)
    assert refused
    for path,digest in protected.items():assert sha(path)==digest,path
    report=dict(passed=True,outputsIdentical=len(payloads),idempotent=True,unrecordedEditRefused=True,
        baselineStageSha256=hashlib.sha256(old.encode()).hexdigest(),inputs={str(Path(__file__).resolve()):sha(__file__),str(Path(stage_clock.__file__).resolve()):sha(stage_clock.__file__),**{str(path):sha(path) for path in sources}},protected=protected)
    (out/'report.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(dict(passed=True,outputs=len(payloads),output=str(out))))
if __name__=='__main__':main()
