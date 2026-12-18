# licencas2.py <out-lib> <src>: para cada fonte do QEMU que entrou em lqemu-arm.dll, a licenca efetiva pela frase do cabecalho.
# O classificador compartilhado distingue "version 2 or version 3", excecoes SPDX e a clausula historica de contribuicoes.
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
    # Shared classifier preserves explicit version-3 alternatives and exceptions.
    from license_notices import classify as classify_notice
    text = open(os.path.join(src, path), encoding='utf-8', errors='replace').read(12000)
    result = classify_notice(text)
    return result['license'], '; '.join(result.get('notices', result.get('identifiers', [])))[:160]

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
    if kind in ('GPL-2.0-only', 'GPL-v2-only', 'historical-contributions'):
        print(f'\n== {kind}')
        for path, why in sorted(result[kind]):
            print(f'   {path}: {why}')
gen = [m for m in missing if 'meson-generated' in m]
print(f'\ngerados pelo meson (qapi, trace; licenca do gerador e do esquema): {len(gen)}')
print('sem fonte achado:', [m for m in missing if 'meson-generated' not in m][:30])
