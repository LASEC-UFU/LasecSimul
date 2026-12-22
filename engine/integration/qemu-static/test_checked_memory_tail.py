"""Freeze and run direct/alias memory tails and existing bus regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import shutil
import subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--dist',type=Path,required=True);a=p.parse_args()
    dist=a.dist.resolve();dist.mkdir(parents=True,exist_ok=False)
    names=['engine/core/src/memory.c','engine/core/include/lqemu/memory.h','engine/cpu/include/lqemu/cpu.h','engine/cpu/include/lqemu/cpu_checked.h','engine/cpu/src/engines.c','engine/cpu/test/lqemu_test_cpu.c','engine/cpu/test/lqemu_test_cpu.h','engine/tests/memory_test.c','engine/tests/memory_tail_test.c',str(Path(__file__).relative_to(ROOT))]
    bindings={name:sha(ROOT/name) for name in names}
    for name in names:
        dst=dist/name;dst.parent.mkdir(parents=True,exist_ok=True);dst.write_bytes((ROOT/name).read_bytes())
    compiler=Path(shutil.which('gcc'));commands=[]
    for opt in ('O0','O2'):
        for mode in ('memory','memory_tail'):
            exe=dist/(mode+'-'+opt+'.exe')
            cmd=[str(compiler),'-std=c11','-'+opt,'-Wall','-Wextra','-Werror','-I'+str(dist/'engine/core/include'),'-I'+str(dist/'engine/cpu/include'),str(dist/'engine/core/src/memory.c'),str(dist/('engine/tests/'+mode+'_test.c'))]
            if mode=='memory':cmd+=['-DLQEMU_WITH_TEST_CPU',str(dist/'engine/cpu/test/lqemu_test_cpu.c'),str(dist/'engine/cpu/src/engines.c')]
            cmd+=['-o',str(exe)]
            for command in (cmd,[str(exe)]):
                log=dist/('command-'+str(len(commands))+'.log')
                with log.open('wb') as out:r=subprocess.run(command,stdout=out,stderr=subprocess.STDOUT)
                commands.append(dict(command=command,returncode=r.returncode,log=log.name,sha256=sha(log)))
                if r.returncode:break
    assert all(sha(ROOT/name)==digest for name,digest in bindings.items())
    passed=all(c['returncode']==0 for c in commands)
    (dist/'report.json').write_text(json.dumps(dict(passed=passed,sourceBindings=bindings,compiler=dict(path=str(compiler),sha256=sha(compiler)),commands=commands),indent=2)+'\n')
    print(json.dumps(dict(passed=passed,commands=len(commands))));return 0 if passed else 1
if __name__=='__main__':raise SystemExit(main())
