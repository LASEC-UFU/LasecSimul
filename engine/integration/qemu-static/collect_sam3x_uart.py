"""Archive owned UART sources and textual evidence, excluding SDK bodies/binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from test_service_api import ROOT, sha, save


def main():
    if not __debug__: raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('core', 'ip', 'firmware', 'output'): p.add_argument('--' + name, type=Path, required=True)
    p.add_argument('--portable', type=Path)
    p.add_argument('--failure', type=Path, action='append', default=[])
    a = p.parse_args(); out = a.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    entries = {}; encodings = []; reports = {}

    def add(path, name, source=False):
        path = Path(path); raw = path.read_bytes()
        try: raw.decode('utf-8')
        except UnicodeDecodeError:
            assert not source, path
            converted = raw.decode('cp1252').encode('utf-8')
            encodings.append(dict(entry=name, originalSha256=sha(path), originalEncoding='cp1252', archiveEncoding='utf-8'))
            raw = converted
        assert name not in entries, name; entries[name] = raw

    for label in (['core', 'ip', 'firmware'] + (['portable'] if a.portable else [])):
        report_path = getattr(a, label).resolve(); report = json.loads(report_path.read_text(encoding='utf-8')); reports[label] = report
        assert report['passed'] if label != 'firmware' else report['compiled']
        if label == 'core': assert not report['smoke']
        for group in ('inputs', 'protected', 'artifacts', 'upstream', 'linkedInputs', 'generated'):
            for path, digest in report.get(group, {}).items(): assert sha(path) == digest, path
        add(report_path, label + '/report.json')
        commands_path = report_path.parent / 'commands.json'; add(commands_path, label + '/commands.json')
        if label == 'portable': add(report_path.parent / 'replay.py', 'portable/replay.py', source=True)
        for command in report['commands']:
            log = report_path.parent / command['log']; assert sha(log) == command['logSha256']
            # SDK assembler output and source bodies are deliberately absent.
            if label == 'firmware' and command['name'] == 'disassembly': continue
            add(log, label + '/' + log.name)
        for path, digest in report['inputs'].items():
            source = Path(path)
            if source.is_relative_to(ROOT):
                name = 'source/' + source.relative_to(ROOT).as_posix()
                if name not in entries: add(source, name, source=True)
    for index, directory in enumerate(a.failure):
        directory = directory.resolve(); prefix = 'history/' + str(index) + '/'
        for name in ('commands.json', 'build-phase.json', 'report.json'):
            path = directory / name
            if path.is_file(): add(path, prefix + name)
        command_path = directory / 'commands.json'
        if command_path.is_file():
            for command in json.loads(command_path.read_text(encoding='utf-8')):
                log = directory / command['log']; assert sha(log) == command['logSha256']; add(log, prefix + log.name)
        for path in (directory / 'source').rglob('*'):
            if path.is_file() and ('uart' in path.name.lower() or path.name in ('CheckedSam3xAdapter.cpp', 'sam_pmc.c', 'sam_pmc.h')):
                add(path, prefix + 'source/' + path.relative_to(directory / 'source').as_posix(), source=True)
    for relative in ('composition.json', 'composition proof/report.json'):
        path = a.core.resolve().parent / relative
        if path.is_file():
            annex = json.loads(path.read_text(encoding='utf-8'))
            for name, digest in annex['inputs'].items(): assert sha(name) == digest, name
            add(path, 'core/' + relative)
            if 'commands' in annex:
                assert annex['passed'] and annex['commonNormalizedEqual'] == 80 and not annex['originalsModified'] and not annex['normalizedObjectsLinked']
                for command in annex['commands']:
                    log = path.parent / command['log']; assert sha(log) == command['logSha256']
                    add(log, 'core/composition proof/' + log.name)
                script = path.parent.parent / 'composition-proof.py'; add(script, 'core/composition-proof.py', source=True)
    add(__file__, 'source/engine/integration/qemu-static/collect_sam3x_uart.py', source=True)
    archive = out / 'evidencia-texto.zip'
    with zipfile.ZipFile(archive, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, raw in sorted(entries.items()):
            info = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0)); info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None
        assert all(z.read(name) == raw for name, raw in entries.items())
    core = reports['core']
    save(out / 'manifesto.json', dict(passed=True, archive=archive.name, archiveSha256=sha(archive), entries=len(entries),
        entrySha256={name:hashlib.sha256(raw).hexdigest() for name,raw in sorted(entries.items())}, transcodedLogs=encodings,
        reports={label:dict(path=str(getattr(a,label).resolve()), sha256=sha(getattr(a,label))) for label in reports},
        processes=len(core['runs'])+2, epochs=sum(r['epochs'] for r in core['runs']), compilerJobs=2, testsSequential=True,
        uartCases=sum(r['kind']=='uart' for r in core['runs']), negativeCases=sum(r['kind']=='negative' for r in core['runs']),
        regressionCases=sum(r['kind']=='regression' for r in core['runs']), binariesIncluded=False, sdkBodiesIncluded=False,
        privatePcLogsIncluded=False, physicalOracle=False, fullDueBoardAccepted=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, entries=len(entries), archiveSha256=sha(archive))))


if __name__ == '__main__': main()
