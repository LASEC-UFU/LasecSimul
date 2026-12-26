"""Freeze current declared-input checks and Main integration as text evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from test_service_api import ROOT, sha, save
from verify_input_domain_evidence import verify


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('campaign', 'main', 'editor', 'ctest', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    paths = {name: getattr(args, name).resolve() for name in ('campaign', 'main', 'editor', 'ctest')}
    reports = {name: json.loads(file.read_text(encoding='utf-8')) for name, file in paths.items()}
    payload, text_artifacts, campaign_logs = {}, {}, {}

    def add(name, file, expected=None):
        data = Path(file).read_bytes()
        assert expected is None or hashlib.sha256(data).hexdigest() == expected, file
        data.decode('utf-8')
        assert b'\0' not in data
        if name in payload:
            assert payload[name] == data
        payload[name] = data
        return name

    for name, report in reports.items():
        assert report['passed'], name
        for group in ('inputs', 'protected', 'closures', 'artifacts'):
            for file, digest in report.get(group, {}).items():
                assert sha(file) == digest, (name, group, file)
        add('reports/' + name + '.json', paths[name])
        text_artifacts[name] = {}
        for file, digest in report['artifacts'].items():
            path = Path(file)
            if path.suffix in ('.json', '.log', '.cpp', '.hpp'):
                entry = add('data/' + digest + path.suffix, path, digest)
                text_artifacts[name][file] = entry
        for row in report.get('commands', []):
            file = Path(row['log'])
            if not file.is_absolute():
                file = paths[name].parent / file
            expected = row.get('logSha256') or report['artifacts'][str(file)]
            entry = add('data/' + expected + '.log', file, expected)
            if name == 'campaign':
                campaign_logs[row['name']] = entry
    for group in ('inputs', 'closures'):
        for file, digest in reports['campaign'][group].items():
            path = Path(file)
            if path.is_relative_to(ROOT):
                add('source/' + path.relative_to(ROOT).as_posix(), path, digest)
    for name in ('build_avr_clock_editor.py', 'test_development_arm_editor.py', 'test_scheduler_commit_main.py',
                 'publish_input_domain.py', 'verify_input_domain_evidence.py', 'test_input_domain_evidence.py'):
        file = Path(__file__).parent / name
        add('source/engine/integration/qemu-static/' + name, file)
    args.output.mkdir(parents=True, exist_ok=False)
    archive = args.output / 'evidencia-texto.zip'
    with ZipFile(archive, 'x', ZIP_DEFLATED) as bundle:
        for name, data in sorted(payload.items()):
            bundle.writestr(name, data)
    save(args.output / 'manifesto.json', dict(passed=True, archive=archive.name,
        archiveSha256=sha(archive), textEntries=len(payload),
        entrySha256={name: hashlib.sha256(data).hexdigest() for name, data in sorted(payload.items())},
        campaignLogs=campaign_logs, textArtifacts=text_artifacts,
        futureTimeAccepted=False, fullAuditComplete=False, sdkBodiesPublished=False, pcTelemetryPublished=False))
    result = verify(args.output)
    save(args.output / 'verificacao-evidencia.json', result)
    print(json.dumps(result))


if __name__ == '__main__':
    main()
