"""Run native idle regressions against the immutable real Core smoke hosts.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,subprocess
from pathlib import Path
from test_service_api import sha,save

def main():
    if not __debug__:raise SystemExit('Service idle verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--hosts',type=Path,required=True);p.add_argument('--native',type=Path,action='append',required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    a.hosts=a.hosts.resolve();a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False);host=json.loads((a.hosts/'report.json').read_text());epoch=json.loads((a.hosts/'epoch.json').read_text())
    assert host['passed'] and host['smoke'] and len(host['runs'])==24
    for path,digest in {**epoch['inputs'],**host['executables']}.items():assert sha(path)==digest,path
    descriptors={chip:Path(next(r['command'][2] for r in host['runs'] if '-'+chip+'-' in r['label'])) for chip in ('integer','fractional')}
    runs=[];providers={};env=dict(os.environ);env['LASECSIMUL_LQEMU_CLOCK']='rational'
    for directory in a.native:
        native=json.loads((directory/'report.json').read_text());name=native['timeControl'];assert name in ('idle-charge','epoch-noop','dormant-live') and name not in providers
        assert native['abiOnly'] and not native['full'] and native['nativeObjectReuse'] and sha(native['provider'])==native['providerSha256']
        providers[name]=dict(directory=str(directory.resolve()),reportSha256=sha(directory/'report.json'),providerSha256=native['providerSha256'])
        mode='peer-systick' if name=='epoch-noop' else 'systick'
        for compiler in ('gcc','msvc'):
            exe=a.hosts/('build-'+compiler)/'idle.exe';assert sha(exe)==host['executables'][str(exe)]
            for chip,descriptor in descriptors.items():
                command=[str(exe),native['provider'],str(descriptor),'0',mode]
                r=subprocess.run(command,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=35);label=name+'-'+compiler+'-'+chip;log=a.output/(label+'.log');log.write_bytes(r.stdout)
                expected={'idle-charge':b'checked CPU counter diverged','epoch-noop':b'prepared.own.now_ps==prepared.global.now_ps','dormant-live':b'service epoch frontier refused'}[name]
                row=dict(label=label,control=name,compiler=compiler,chip=chip,command=command,returncode=r.returncode,detected=r.returncode==1 and expected in r.stdout,expected=expected.decode(),log=log.name,logSha256=sha(log));runs.append(row);save(a.output/'runs.json',runs);assert row['detected'],label
    assert set(providers)=={'idle-charge','epoch-noop','dormant-live'}
    save(a.output/'report.json',dict(passed=True,hosts=str(a.hosts.resolve()),hostReportSha256=sha(a.hosts/'report.json'),hostEpochSha256=sha(a.hosts/'epoch.json'),hostExecutables=host['executables'],providers=providers,runs=runs,scope='Expected rejection of deliberately corrupted native copies, not functional or teardown approval of these processes.'))
    print(json.dumps(dict(passed=True,oracleRejections=len(runs))))
if __name__=='__main__':main()
