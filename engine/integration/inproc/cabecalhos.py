# cabecalhos.py <out-lib> <src>: os cabecalhos do QEMU incluidos pelos objetos que entraram na biblioteca, com a licenca efetiva
import os, re, sys, collections, importlib.util
out, src = sys.argv[1], sys.argv[2]
spec = importlib.util.spec_from_file_location('l2', os.path.join(os.path.dirname(__file__), 'licencas2.py'))
text = open(os.path.join(out, 'lqemu.map'), encoding='utf-8', errors='replace').read()
rsp = open(os.path.join(out, 'lqemu.rsp'), encoding='utf-8').read().split()
linked = {i.replace('\\', '/') for i in rsp if i.endswith(('.obj', '.o'))}
for line in text.split('Discarded input sections')[0].split('\n')[1:]:
    if line and not line.startswith(' ') and '(' not in line:
        linked.add(line.strip().replace('\\', '/'))
headers = collections.defaultdict(set)
current = None
for line in open(os.path.join(out, 'deps.txt'), encoding='utf-8', errors='replace'):
    if not line.startswith(' '):
        current = line.split(':')[0].strip()
        continue
    h = line.strip().replace('\\', '/')
    marker = os.path.abspath(src).replace('\\', '/').rstrip('/') + '/'
    rel = h[len('../src/'):] if h.startswith('../src/') else h[len(marker):] if h.lower().startswith(marker.lower()) else None
    if current in linked and rel and rel.endswith('.h'):
        headers[rel].add(current)
# o mesmo classificador do licencas2.py
src_code = open(os.path.join(os.path.dirname(__file__), 'licencas2.py'), encoding='utf-8').read()
classify_src = src_code[src_code.index('def classify(path):'):src_code.index('result = collections.defaultdict(list)')]
ns = {'os': os, 're': re, 'src': src}
exec(classify_src, ns)
by = collections.defaultdict(list)
for h in sorted(headers):
    kind, why = ns['classify'](h)
    by[kind].append((h, len(headers[h])))
print(len(headers), 'cabecalhos do QEMU usados pelos objetos ligados')
for kind in sorted(by, key=lambda k: -len(by[k])):
    print(f'{len(by[kind]):5d}  {kind}')
for kind in by:
    if 'only' in kind:
        print(f'\n== {kind}')
        for h, n in sorted(by[kind], key=lambda x: -x[1]):
            print(f'   {h} (incluido por {n} objetos)')
