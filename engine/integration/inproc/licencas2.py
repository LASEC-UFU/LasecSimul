# licencas2.py <out-lib> <src>: para cada fonte do QEMU que entrou em lqemu-arm.dll, a licenca efetiva pela frase do cabecalho.
# GPL-2.0-only efetivo: "version 2" sem "or later", ou a clausula "Contributions after <data> ... or later" (o que veio antes e' so' v2).
import os, re, sys, collections
sys.path.insert(0, os.path.dirname(__file__))
out, src = sys.argv[1], sys.argv[2]
text = open(os.path.join(out, 'lqemu.map'), encoding='utf-8', errors='replace').read()
rsp = open(os.path.join(out, 'lqemu.rsp'), encoding='utf-8').read().split()
objects = {i.replace('\\', '/') for i in rsp if i.endswith(('.obj', '.o'))}
for line in text.split('Discarded input sections')[0].split('\n')[1:]:
    if line and not line.startswith(' ') and '(' not in line:
        objects.add(line.strip().replace('\\', '/'))

def source_of(obj):
    name = re.sub(r'\.(c|cc|cpp|S)\.obj$|\.obj$|\.o$', lambda m: '.' + m.group(1) if m.group(1) else '', os.path.basename(obj))
    if name.startswith('meson-generated_'):
        return None
    parts = name.split('_')
    def search(prefix, rest):
        for i in range(1, len(rest) + 1):
            piece = '_'.join(rest[:i])
            path = os.path.join(prefix, piece) if prefix else piece
            if i == len(rest):
                if os.path.isfile(os.path.join(src, path)):
                    return path
            elif os.path.isdir(os.path.join(src, path)):
                found = search(path, rest[i:])
                if found:
                    return found
        return None
    return search('', parts)

def classify(path):
    head = open(os.path.join(src, path), encoding='utf-8', errors='replace').read(8000)
    spdx = re.search(r'SPDX-License-Identifier:\s*([A-Za-z0-9.+\- ()]+)', head)
    flat = ' '.join(re.sub(r'[*/#]', ' ', head).split())
    low = flat.lower()
    if 'contributions after' in low:
        return 'GPL-2.0-only (contribuicoes antigas so v2)', re.search(r'[^.]*contributions after[^.]*\.', flat, re.I).group(0)[:160]
    if spdx:
        ident = spdx.group(1).strip()
        if re.search(r'GPL-2\.0(?!-or-later|\+)( |$|-only)', ident) and 'LGPL' not in ident and 'or-later' not in ident and ' OR ' not in ident:
            return 'GPL-2.0-only (SPDX)', ident
        return 'SPDX ' + ident, ''
    sentences = re.findall(r'[^.]*(?:general public license|gnu gpl|gnu lgpl|gplv2|gpl v2|gpl version|lgpl)[^.]*\.(?:[^.]*later[^.]*\.)?', flat, re.I)
    joined = ' '.join(sentences).lower()
    if not sentences:
        if 'permission is hereby granted' in low:
            return 'MIT', ''
        if 'redistribution and use in source and binary forms' in low:
            return 'BSD', ''
        return 'sem licenca no arquivo (LICENSE: GPL-2.0-or-later)', ''
    if 'lesser' in joined or 'lgpl' in joined or 'library general' in joined:
        return 'LGPL', sentences[0][:140]
    if 'later' in joined:
        return 'GPL-2.0-or-later', ''
    return 'GPL-2.0-only (texto)', ' '.join(sentences)[:160]

result = collections.defaultdict(list)
missing = []
for obj in sorted(objects):
    path = source_of(obj)
    if not path:
        missing.append(obj)
        continue
    kind, why = classify(path)
    result[kind].append((path.replace('\\', '/'), why))
for kind in sorted(result, key=lambda k: -len(result[k])):
    print(f'{len(result[kind]):5d}  {kind}')
for kind in result:
    if 'only' in kind:
        print(f'\n== {kind}')
        for path, why in sorted(result[kind]):
            print(f'   {path}: {why}')
gen = [m for m in missing if 'meson-generated' in m]
print(f'\ngerados pelo meson (qapi, trace; licenca do gerador e do esquema): {len(gen)}')
print('sem fonte achado:', [m for m in missing if 'meson-generated' not in m][:30])
