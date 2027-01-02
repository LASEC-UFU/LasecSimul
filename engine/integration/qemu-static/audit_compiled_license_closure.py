# SPDX-License-Identifier: GPL-3.0-or-later
"""Classify notices in an exact native provider compiler-dependency closure."""
import argparse
from collections import Counter
import importlib.util
import json
from pathlib import Path
from test_context_retirement import verify
from test_service_api import sha, save

ROOT = Path(__file__).resolve().parents[3]
CLASSIFIER = ROOT / 'engine/integration/inproc/license_notices.py'


def load_classifier():
    spec = importlib.util.spec_from_file_location('lqemu_license_notices', CLASSIFIER)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--native', type=Path, required=True)
    parser.add_argument('--parent-native', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    native = json.loads(args.native.read_text(encoding='utf-8'))
    parent = json.loads(args.parent_native.read_text(encoding='utf-8'))
    verify(native)
    verify(parent)
    if native.get('parentNativeReportSha256') != sha(args.parent_native):
        raise SystemExit('parent native report hash does not match the rebuilt provider lineage')
    module = load_classifier()
    dependencies = native.get('dependencyHashes', {})
    sources = native.get('sourceHashes', {})
    classes = Counter()
    rows = []
    for name, digest in sorted(dependencies.items()):
        path = Path(name)
        if sha(path) != digest:
            raise SystemExit(f'dependency hash changed: {path}')
        classification = module.classify(path.read_bytes()[:12000].decode('utf-8', errors='replace'))
        license_name = classification['license']
        attention = classification['attention']
        classes[(license_name, attention)] += 1
        rows.append(dict(path=str(path.resolve()), sha256=digest, license=license_name, attention=attention))
    strict = [row for row in rows if row['license'] == 'GPL-2.0-only']
    dual = [row for row in rows if row['license'] == '(GPL-2.0-only OR GPL-3.0-only)']
    unresolved = [row for row in rows if row['attention'] in ('review', 'inheritance-review', 'review-expression')]
    compiled = []
    for command in parent.get('commands', []):
        argv = command.get('command', [])
        if '-c' not in argv:
            continue
        source = Path(argv[argv.index('-c') + 1])
        if not source.is_absolute():
            source = Path(command.get('cwd', args.parent_native.parent)) / source
        if not source.is_file():
            raise SystemExit(f'compiled source is missing: {source}')
        classification = module.classify(source.read_bytes()[:12000].decode('utf-8', errors='replace'))
        compiled.append(dict(path=str(source.resolve()), sha256=sha(source),
                             license=classification['license'], attention=classification['attention']))
    compiled_classes = Counter((row['license'], row['attention']) for row in compiled)
    output = args.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    report = dict(
        passed=True,
        scope='SPDX/text notice classification of hashed compiler dependency closure; not legal distribution approval',
        nativeReport=str(args.native.resolve()),
        nativeReportSha256=sha(args.native),
        parentNativeReport=str(args.parent_native.resolve()),
        parentNativeReportSha256=sha(args.parent_native),
        providerSha256=native['providerSha256'],
        sourceSnapshotFiles=len(sources),
        compiledSourceUnits=len(compiled),
        compiledSourceClasses={f'{license_name} [{attention}]': count
                               for (license_name, attention), count in sorted(compiled_classes.items())},
        strictGpl20OnlyCompiledSources=[row for row in compiled if row['license'] == 'GPL-2.0-only'],
        dualGpl20OrGpl30CompiledSources=[row for row in compiled
                                         if row['license'] == '(GPL-2.0-only OR GPL-3.0-only)'],
        compiledSources=compiled,
        compilerDependencyFiles=len(rows),
        compilerDependencyClasses={f'{license_name} [{attention}]': count
                                   for (license_name, attention), count in sorted(classes.items())},
        strictGpl20Only=strict,
        dualGpl20OrGpl30=dual,
        unresolvedNoticeCount=len(unresolved),
        unresolvedNotices=unresolved,
        classifier=str(CLASSIFIER.resolve()),
        classifierSha256=sha(CLASSIFIER),
        dependencyRows=rows,
    )
    save(output, report)
    print(json.dumps(dict(passed=True, compiledSourceUnits=len(compiled), compilerDependencyFiles=len(rows),
                          strictGpl20Only=len(strict), dualGpl20OrGpl30=len(dual),
                          unresolvedNoticeCount=len(unresolved), report=str(output))))


if __name__ == '__main__':
    main()
