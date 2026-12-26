"""Reject changed input-domain claims even after their archive hashes renew.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from test_service_api import sha, save
from verify_input_domain_evidence import verify


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('evidence', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    assert verify(args.evidence)['passed']
    original = json.loads((args.evidence / 'manifesto.json').read_text(encoding='utf-8'))
    with ZipFile(args.evidence / original['archive']) as archive:
        source = {name: archive.read(name) for name in archive.namelist()}
    args.output.mkdir(parents=True, exist_ok=False)
    results = []
    controls = [
        ('denied-native-ran', 'gcc-native-domain-12000000-unknown', b'privateRuns=0', b'privateRuns=1'),
        ('lost-source-race', 'msvc-input-domain', b'sourceRaces=200', b'sourceRaces=199')]
    if json.loads(source['reports/campaign.json']).get('borrowedMemoryBarrierImplemented'):
        controls.append(('exposed-private-ram','gcc-native-borrowed-12000000-read',b'privateReadsExposed=0',b'privateReadsExposed=1'))
    if json.loads(source['reports/campaign.json']).get('cpuAccessBarrierImplemented'):
        controls.extend([
            ('cpu-access-not-refused','gcc-native-cpu-access-12000000-guard',b'denied=32',b'denied=31'),
            ('cpu-restore-not-retried','msvc-native-cpu-access-16000000-restore-fail',b'restoreAttempts=2',b'restoreAttempts=1')])
    if json.loads(source['reports/campaign.json']).get('commandInputImplemented'):
        controls.extend([
            ('command-applied-twice','gcc-native-command-12000000-queued',b'acceptedWrites=1',b'acceptedWrites=2'),
            ('lost-command-publication-race','msvc-command-input',b'publicationRaces=100',b'publicationRaces=99')])
    if json.loads(source['reports/campaign.json']).get('peripheralInputsPrepared'):
        controls.extend([
            ('late-preparation-claim','gcc-prepared-inputs',b'preparationBeforeFence=1',b'preparationBeforeFence=0'),
            ('peripheral-deadline-expanded','peripheral-session:raw',b'deadlineNs=10000',b'deadlineNs=1000000'),
            ('peripheral-refusal-latched','peripheral-session:runtime',b'peripheralRuntime=1,denied=1,noFaultLatched=1',b'peripheralRuntime=1,denied=1,noFaultLatched=0')])
    if json.loads(source['reports/campaign.json']).get('memoryControllerInputsPrepared'):
        controls.extend([
            ('lost-pending-write-check','gcc-memory-inputs',b'pendingWritesRefused=1',b'pendingWritesRefused=0'),
            ('untracked-storage-declared-safe','peripheral-session:runtime',b'memoryControllerCovered=1,otherOwnersUnknown=1',b'memoryControllerCovered=1,otherOwnersUnknown=0')])
    for name, command, before, after in controls:
        payload = dict(source)
        manifest = json.loads(json.dumps(original))
        report_name,command=command.split(':',1) if ':' in command else ('campaign',command)
        campaign = json.loads(payload['reports/'+report_name+'.json'])
        if report_name=='campaign':entry = manifest['campaignLogs'][command]
        else:
            row=next(row for row in campaign['commands'] if row['name']==command)
            entry=manifest['textArtifacts'][report_name][row['log']]
        assert payload[entry].count(before) == 1
        payload[entry] = payload[entry].replace(before, after)
        row = next(row for row in campaign['commands'] if row['name'] == command)
        campaign['artifacts'][row['log']] = hashlib.sha256(payload[entry]).hexdigest()
        payload['reports/'+report_name+'.json'] = (json.dumps(campaign, indent=2) + '\n').encode()
        directory = args.output / name
        directory.mkdir()
        archive = directory / manifest['archive']
        with ZipFile(archive, 'x', ZIP_DEFLATED) as bundle:
            for key, data in sorted(payload.items()):
                bundle.writestr(key, data)
        manifest['entrySha256'] = {key: hashlib.sha256(data).hexdigest() for key, data in payload.items()}
        manifest['archiveSha256'] = sha(archive)
        save(directory / 'manifesto.json', manifest)
        rejected = False
        try:
            verify(directory)
        except AssertionError:
            rejected = True
        assert rejected, name
        results.append(dict(name=name, rejected=True, hashesRenewed=True))
    save(args.output / 'report.json', dict(passed=True, controls=results))
    print(json.dumps(dict(passed=True, rejectedControls=len(results))))


if __name__ == '__main__':
    main()
