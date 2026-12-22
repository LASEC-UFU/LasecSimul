"""Check logical-vs-allocated F401 storage budget using the actual Core loader.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import subprocess
from pathlib import Path
def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--campaign',type=Path,required=True);p.add_argument('--dist',type=Path,required=True);a=p.parse_args()
    dist=a.dist.resolve();dist.mkdir(parents=True,exist_ok=False)
    exe=a.campaign/'checked_firmware_loader_test.exe';descriptor=a.campaign/'stm32f401re.lqchip';firmware=a.campaign/'f401-fixtures/firmware.bin'
    # Independent literal totals for 512KiB flash, 96KiB SRAM, 0x7a10 ROM,
    # eight option bytes, page rounding and four alignment allocations.
    cases=[dict(file=str(firmware),valid=valid,memoryLimit=limit) for limit,valid in ((653848,False),(675835,False),(675836,True))]
    manifest=dist/'cases.json';manifest.write_text(json.dumps(dict(descriptor=str(descriptor),cases=cases),indent=2)+'\n')
    bindings={str(path.resolve()):sha(path) for path in (Path(__file__),exe,descriptor,firmware,manifest)}
    cmd=[str(exe),str(manifest)];log=dist/'command.log'
    with log.open('wb') as out:r=subprocess.run(cmd,stdout=out,stderr=subprocess.STDOUT,timeout=45)
    passed=r.returncode==0 and b'valid=1 refused=2' in log.read_bytes()
    assert all(sha(path)==digest for path,digest in bindings.items())
    (dist/'report.json').write_text(json.dumps(dict(passed=passed,sourceBindings=bindings,command=cmd,returncode=r.returncode,logSha256=sha(log),cases=cases),indent=2)+'\n')
    print(json.dumps(dict(passed=passed,cases=3)));return 0 if passed else 1
if __name__=='__main__':raise SystemExit(main())
