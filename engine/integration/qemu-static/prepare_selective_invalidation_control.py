"""Reuse a verified private provider and recompile only its invalidation mutant.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import shutil
from test_context_retirement import verify
from test_service_api import sha,save


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('base','candidate','output'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--dirty-code',action='store_true',help='Also build the code-dirty bitmap fast path')
    args=parser.parse_args();base=json.loads(args.base.read_text());candidate=json.loads(args.candidate.read_text());verify(base)
    folder=args.candidate.resolve().parent;receipt=json.loads((folder/'fast'/'report.json').read_text());verify(receipt)
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    derived=copy.deepcopy(receipt);derived['commands']=copy.deepcopy(base['commands'])
    replacements=[]
    for row in candidate['commands']:
        if not row['name'].startswith('fast-') or not row['name'].endswith('-compile'):continue
        index=int(row['name'].split('-')[1]);scan=next(c for c in candidate['commands'] if c['name']==f'fast-{index}-dependencies')
        source=Path(row['command'][row['command'].index('-c')+1]).resolve()
        original=next(c for c in derived['commands'] if '-c' in c['command'] and Path(c['command'][c['command'].index('-c')+1]).name==source.name)
        original.update(command=row['command'],dependencies=scan['command'],output=row['command'][row['command'].index('-o')+1],cwd=row['cwd'])
        replacements.append(str(source))
    assert len(replacements)==6
    derived['linkCommand']=next(c['command'] for c in candidate['commands'] if c['name']=='fast-link')
    derived['sdkRoot']=base['sdkRoot'];derived['sourceUnits']=base['sourceUnits']
    verify(derived);save(out/'parent-native.json',derived)
    original=next(Path(file) for file in replacements if Path(file).name=='arm_map.c')
    source=out/'source';source.mkdir();files={}
    for file in original.parent.iterdir():
        if file.suffix in ('.inc','.h'):
            shutil.copy2(file,source/file.name);files[str(source/file.name)]=sha(source/file.name)
    target=source/original.name;shutil.copy2(original,target);files[str(target)]=sha(target)
    header=source/'arm_checkpoint_memory.inc';text=header.read_text(encoding='utf-8')
    variants={}
    if args.dirty_code:
        bitmap=out/'bitmap';shutil.copytree(source,bitmap)
        file=bitmap/'arm_checkpoint_memory.inc';body=file.read_text(encoding='utf-8')
        marker='            tb_invalidate_phys_range(backing,backing+view->size-1);';assert body.count(marker)==1
        body=body.replace(marker,'''            /* The TCG's existing code-dirty bit is clear for pages with
             * protected translated code. The ordinary not-dirty store path
             * uses this same predicate before invalidating a code page.
             * Keep every host alias; do not infer code identity from guest VA. */
            if(!cpu_physical_memory_all_dirty(backing,view->size,DIRTY_MEMORY_CODE)){
                const ram_addr_t end=backing+view->size;
                for(ram_addr_t page=backing;page<end;page+=TARGET_PAGE_SIZE)
                    if(!cpu_physical_memory_get_dirty_flag(page,DIRTY_MEMORY_CODE))
                        tb_invalidate_phys_range(page,MIN(page+TARGET_PAGE_SIZE,end)-1);
            }''')
        file.write_bytes(('#include "exec/ram_addr.h"\n'+body).encode('utf-8'))
        for file in bitmap.iterdir():files[str(file)]=sha(file)
        variants['fast']=[dict(original=str(original),source=str(bitmap/original.name))]
    marker='        if(restored){';assert text.count(marker)==1
    header.write_bytes(text.replace(marker,'        if(restored && 0){').encode('utf-8'));files[str(header)]=sha(header)
    variants['drop-selective']=[dict(original=str(original),source=str(target))]
    save(out/'plan.json',dict(files=files,variants=variants))
    save(out/'report.json',dict(passed=True,inputs={str(file.resolve()):sha(file) for file in (args.base,args.candidate,Path(__file__))},
        files=files,parentNative=str(out/'parent-native.json'),plan=str(out/'plan.json'),reusedNativeUnits=721,productionPromotion=False))
    print(json.dumps(dict(passed=True,parent=str(out/'parent-native.json'),plan=str(out/'plan.json'))))


if __name__=='__main__':main()
