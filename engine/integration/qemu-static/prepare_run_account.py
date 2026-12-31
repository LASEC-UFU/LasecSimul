"""Prepare a one-unit minimal run/accounting entry over the complete v10 DLL.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
from prepare_compact_frame import compiled_source
from test_context_retirement import verify
from test_service_api import sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.native.read_text());verify(native);assert native['passed'] and native['sourceUnits']==722
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);own=Path(__file__).parent
    original=next(compiled_source(row) for row in native['commands'] if '-c' in row['command'] and compiled_source(row).name=='arm_engine.c')
    definition=next(Path(file) for file in native['linkInputHashes'] if file.endswith('.def'));ordinal=max(map(int,re.findall(r'@(\d+)',definition.read_text())))+1
    header=out/'checked-arm.def';header.write_bytes((definition.read_text()+' lq_test_run_account @'+str(ordinal)+'\n').encode())
    files={str(header):sha(header)};variants={}
    for name in ('fast','corrupt'):
        folder=out/name;folder.mkdir()
        for filename in ('run_account_receipt.h','run_account_receipt.inc'):
            file=folder/filename;file.write_bytes((own/filename).read_bytes());files[str(file)]=sha(file)
        target=folder/'arm_engine.c';target.write_bytes((('#define LQ_RUN_ACCOUNT_CORRUPT 1\n' if name=='corrupt' else '')+original.read_text()+'\n#include "run_account_receipt.inc"\n').encode());files[str(target)]=sha(target)
        variants[name]=[dict(original=str(original),source=str(target))]
    save(out/'plan.json',dict(files=files,variants=variants,linkDefinition=str(header),privateExtraExports=[dict(name='lq_test_run_account',ordinal=ordinal)]))
    save(out/'report.json',dict(passed=True,inputs={str(file.resolve()):sha(file) for file in (a.native,Path(__file__),own/'run_account_receipt.h',own/'run_account_receipt.inc')},files=files,productionPromotion=False))


if __name__=='__main__':main()
