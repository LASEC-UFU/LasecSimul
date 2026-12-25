# SPDX-License-Identifier: GPL-3.0-or-later
"""Seal logical-session results while keeping raw process samples private."""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile


def sha(data):return hashlib.sha256(data).hexdigest()


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--campaign',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    args=p.parse_args();root=args.campaign.resolve();report=json.loads((root/'report.json').read_text())
    assert report['passed'] and report['logicalSessions']==6006 and report['rebindings']==6000 and len(report['rows'])==6
    for group in ('inputs','artifacts'):
        for file,digest in report[group].items():assert sha(Path(file).read_bytes())==digest,file
    assert sha(Path(report['provider']).read_bytes())==report['providerSha256']
    payloads,filtered={},{}
    for name in ('report.json','runs.json','commands.json'):payloads['campaign/'+name]=(root/name).read_bytes()
    for command in report['commands']:
        log=root/command['log'];raw=log.read_bytes();assert sha(raw)==command['logSha256']
        if '-compile-' in command['name'] or command['name'].endswith('-link'):continue
        text=raw.decode('utf-8');assert 'cleanup quarantined' not in text
        clean='\n'.join(line for line in text.splitlines() if not line.startswith('SERVICE_RESOURCE_SAMPLE='))+'\n'
        payloads['logs/'+log.name]=clean.encode('utf-8')
        filtered[log.name]=dict(originalSha256=sha(raw),publishedSha256=sha(clean.encode('utf-8')),rawResourceSamplesRemoved=True)
    for file in (root/'source').iterdir():payloads['source/'+file.name]=file.read_bytes()
    payloads['source/publish_service_rebinding_1000.py']=Path(__file__).read_bytes()
    args.output.mkdir(parents=True,exist_ok=False)
    for name,data in payloads.items():
        assert b'\0' not in data,name
        data.decode('utf-8')
    archive=args.output/'evidencia-texto.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as target:
        for name,data in sorted(payloads.items()):target.writestr(name,data)
    manifest=dict(passed=True,entries={name:sha(data) for name,data in sorted(payloads.items())},archiveSha256=sha(archive.read_bytes()),
        rows=report['rows'],filteredLogs=filtered,logicalSessions=6006,rebindings=6000,defaultCompatibilitySessions=130,
        nativeRestartTested=False,unloadTested=False,providerSha256=report['providerSha256'],
        limitations=['Each process has one native service and two persistent emulated CPUs. 1,000 slot rebindings plus one peer session, not 1,000 native runtime restarts.',
                     'Low-level real Core host integration, not Scheduler/circuit/GUI lifecycle or full-system soak.',
                     'Resource aggregates begin at round 64 and end at 1,000; sampled maxima are not instantaneous peaks and memory growth is not a leak diagnosis.',
                     'Terminal service restart is refused; native restart/unload/rollback and other architectures remain open.',
                     'Same accepted native DLL, fresh GCC/MSVC clients; no native rebuild or SDK/distribution/license acceptance.',
                     'Raw resource rows and compiler logs remain private with SHA receipts; no binaries, third-party bodies or PC health telemetry.'])
    (args.output/'manifesto.json').write_text(json.dumps(manifest,indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
    print(json.dumps(dict(passed=True,entries=len(payloads),sha256=manifest['archiveSha256'])))


if __name__=='__main__':main()
