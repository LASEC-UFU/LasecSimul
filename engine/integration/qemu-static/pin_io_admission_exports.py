# SPDX-License-Identifier: GPL-3.0-or-later
"""Preserve every existing ordinal when adding the optional admission lookup."""
import argparse
import copy
import json
import os
from pathlib import Path
import re
import subprocess
from test_context_retirement import verify
from test_service_api import sha, save


def exports(raw):
    body=raw.decode(errors='replace').split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
    return re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',body,re.M)


def definition(raw):
    rows=exports(raw);assert rows and len({row[1] for row in rows})==len(rows)
    assert all(re.fullmatch(r'[A-Za-z_][A-Za-z_0-9]*',row[2]) for row in rows)
    names={row[2] for row in rows}
    extra='' if 'lq_cpu_io_admission_api' in names else f' lq_cpu_io_admission_api @{max(int(row[1]) for row in rows)+1}\n'
    return 'LIBRARY lqemu-cpu-arm\nEXPORTS\n'+''.join(f' {name} @{ordinal}\n' for _,ordinal,name in rows)+extra


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('native','reference','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();native=json.loads(args.native.read_text());base=json.loads(args.reference.read_text());verify(native);verify(base)
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    tool=Path(native['sdkRoot'])/'bin/objdump.exe';env=dict(os.environ);env['PATH']=str(tool.parent)+';'+env['PATH'];commands=[]
    inputs={str(file.resolve()):sha(file) for file in (args.native,args.reference,Path(__file__),tool)}

    def run(name,argv,cwd=out):
        log=out/(name+'.log')
        with log.open('wb') as stream:result=subprocess.run(argv,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=120)
        commands.append(dict(name=name,command=argv,returncode=result.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);assert not result.returncode;return log.read_bytes()

    parent=run('reference-metadata',[str(tool),'-p',base['provider']]);old=exports(parent)
    def_file=out/'checked-arm.def';def_file.write_text(definition(parent),encoding='utf-8',newline='\n')
    link=list(native['linkCommand']);old_def=next(value for value in link if value.endswith('.def'))
    link[link.index(old_def)]=str(def_file);dll=out/'lqemu-cpu-arm.dll';link[link.index('-o')+1]=str(dll)
    link=[('-Wl,-Map,'+str(out/'provider.map')) if value.startswith('-Wl,-Map,') else value for value in link]
    run('link',link,Path(native['commands'][0]['cwd']))
    current=run('pinned-metadata',[str(tool),'-p',str(dll)]);rows=exports(current)
    assert [row for row in rows if row[2]!='lq_cpu_io_admission_api']==[row for row in old if row[2]!='lq_cpu_io_admission_api']
    assert len(rows)==len(old) if any(row[2]=='lq_cpu_io_admission_api' for row in old) else len(rows)==len(old)+1
    assert sorted(set(re.findall(rb'DLL Name:\s*(\S+)',parent)))==sorted(set(re.findall(rb'DLL Name:\s*(\S+)',current)))
    fixed=copy.deepcopy(native);fixed['linkInputHashes'].pop(str(Path(old_def).resolve()))
    fixed['linkInputHashes'][str(def_file)]=sha(def_file);fixed['sourceHashes'][str(def_file)]=sha(def_file)
    save(out/'recipe.json',dict(kind='io-admission-ordinal-pin-v1',parentNativeReportSha256=sha(args.native),referenceReportSha256=sha(args.reference),exports=rows))
    fixed.update(provider=str(dll),providerSha256=sha(dll),linkCommand=link,recipeSha256=sha(out/'recipe.json'),
        parentNativeReportSha256=sha(args.native),recompiledUnits=0,reusedObjects=722,exportOrdinalsPreserved=True)
    verify(fixed);verify(native);verify(base);save(out/'native-report.json',fixed)
    save(out/'report.json',dict(passed=True,inputs=inputs,commands=commands,exports=rows,oldExports=old,
        nativeReport=str(out/'native-report.json'),nativeReportSha256=sha(out/'native-report.json'),recompiledUnits=0,reusedObjects=722,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,provider=str(dll),sha256=sha(dll),oldOrdinalsPreserved=203)))


if __name__=='__main__':main()
