"""Build an aggregate checkpoint entry on the verified compact-frame graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import sys
from prepare_compact_frame import compiled_source
from test_context_retirement import verify
from test_service_api import sha,save


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('compact','output'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--corrupt-register',action='store_true');parser.add_argument('--fault',choices=('run','sample'));args=parser.parse_args()
    compact=json.loads(args.compact.read_text());assert compact['passed'];parent_path=Path(compact['nativeReport'])
    full=json.loads(parent_path.read_text());verify(full)
    native=json.loads((args.compact.parent/'fast/report.json').read_text());verify(native);native=copy.deepcopy(native)
    native['commands']=copy.deepcopy(full['commands']);native['sourceUnits']=full['sourceUnits'];native['sdkRoot']=full['sdkRoot']
    count=0
    for row in compact['commands']:
        if not row['name'].startswith('fast-') or not row['name'].endswith('-compile'):continue
        index=row['name'].split('-')[1];scan=next(c for c in compact['commands'] if c['name']==f'fast-{index}-dependencies')
        source=compiled_source(row);original=next(c for c in native['commands'] if '-c' in c['command'] and compiled_source(c).name==source.name)
        original.update(command=row['command'],dependencies=scan['command'],output=row['command'][row['command'].index('-o')+1],cwd=row['cwd']);count+=1
    assert count==2
    native['linkCommand']=next(row['command'] for row in compact['commands'] if row['name']=='fast-link')
    verify(native);parent=args.output.resolve().with_name(args.output.name+'-parent.json');assert not parent.exists();save(parent,native)
    # Reuse the checked two-owner compiler/linker with a pinned private export.
    builder=Path(__file__).with_name('build_irq_run_receipt.py');code=builder.read_text()
    for old,new in [('irq_run_receipt.h','checkpoint_run_receipt.h'),('irq_run_receipt_instance.inc','checkpoint_run_instance.inc'),
                    ('irq_run_receipt_engine.inc','checkpoint_run_engine.inc'),('lq_test_irq_run_receipt','lq_test_checkpoint_run'),
                    ('irq-run-receipt-private-v1','checkpoint-run-receipt-private-v1')]:code=code.replace(old,new)
    code=code.replace("marker='    *out=next;return status;'","marker='    return 0;\\n}\\nint lq_test_checkpoint_run'")
    old="text.replace(marker,'    next.regs[7]^=1;\\n'+marker)";assert code.count(old)==1
    code=code.replace(old,"('#define LQ_CHECKPOINT_RECEIPT_CORRUPT 1\\n'+text)")
    if args.fault:
        old="    rows=[row for row in base['commands']";assert code.count(old)==1
        code=code.replace(old,"    file=source/'checkpoint_run_engine.inc';file.write_bytes(b'#define LQ_CHECKPOINT_RECEIPT_"+args.fault.upper()+"_FAILURE 1\\n'+file.read_bytes())\n"+old)
    old="        original=Path(row['command'][row['command'].index('-c')+1]);name=original.name";assert code.count(old)==1
    code=code.replace(old,"        original=compiled_source(row);name=original.name")
    # The aggregate header lives beside instance/engine copies; retain the
    # trusted native include that was originally found next to the instance.
    old="        newSources[str(target)]=sha(target);artifacts[str(target)]=sha(target)";assert code.count(old)==1
    code=code.replace(old,old+"\n        if name=='arm_instance.c':\n            api=next(Path(file) for file in base['dependencyHashes'] if Path(file).name=='arm_checkpoint_api.inc')\n            header=api.parent/'arm_checkpoint_api.h';inputs[str(header)]=sha(header)\n            source.joinpath(header.name).write_bytes(header.read_bytes())")
    sys.argv=[str(Path(__file__)), '--native',str(parent),'--output',str(args.output)] + (['--corrupt-register'] if args.corrupt_register else [])
    exec(compile(code,str(builder),'exec'),dict(__name__='__main__',__file__=__file__,compiled_source=compiled_source))


if __name__=='__main__':main()
