"""Publish the functional checked/Core IRQ baseline without binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,zipfile
from pathlib import Path
from test_service_api import ROOT,sha,save

def main():
    if not __debug__:raise SystemExit('Evidence verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('accepted','smoke','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();r=json.loads((a.accepted/'report.json').read_text(encoding='utf-8'))
    assert r['passed'] and not r['smoke'] and len(r['rows'])==21 and not r['historicalRegressionResolved']
    for rate in ('1000','10000','100000'):assert len(r['rates'][rate])==7
    for name,digest in json.loads((a.accepted/'inputs.json').read_text(encoding='utf-8')).items():assert sha(name)==digest,name
    assert all(not row['profileEnabled'] and row['affinityRestored'] for row in r['rows'])
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidence.zip';entries={}
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for label,folder in [('accepted',a.accepted),('smoke',a.smoke)]:
            for source in sorted(folder.glob('*')):
                if source.is_file() and source.suffix in ('.json','.log','.txt','.py'):
                    data=source.read_bytes();assert b'\x00' not in data
                    name=label+'/'+source.name;z.writestr(name,data);entries[name]=sha(source)
        z.writestr('collector.py',Path(__file__).read_bytes());entries['collector.py']=sha(__file__)
    published={name:sha(ROOT/name) for name in ('engine/tests/core_checked_irq_bench.cpp','engine/benchmarks/firmware/stm32/checked_irq.S',
              'engine/integration/qemu-static/benchmark_checked_irq.py','engine/integration/qemu-static/collect_checked_irq.py')}
    save(a.output/'manifesto.json',dict(passed=True,functionalOnly=True,historicalRegressionResolved=False,report=r,
         ranges={rate:dict(min=min(values),max=max(values)) for rate,values in r['rates'].items()},
         accepted=str(a.accepted.resolve()),smoke=str(a.smoke.resolve()),evidenceSha256=sha(archive),entries=entries,published=published))
    print(json.dumps(dict(passed=True,evidenceSha256=sha(archive))))
if __name__=='__main__':main()
