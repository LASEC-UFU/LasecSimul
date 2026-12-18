# mkdll.py <pasta do build> <alvo exe> <saida.dll> <fonte extra .c>: liga os objetos do executavel do QEMU como DLL, com um
# arquivo a mais compilado com as mesmas opcoes de system/main.c (LQEMU P5, docs/85).
import re, subprocess, sys, os, shlex
build, target, out, extra = sys.argv[1:5]
nj = open(os.path.join(build, 'build.ninja'), encoding='utf-8', errors='replace').read()
# a regra de compilacao de main.c do alvo
m = re.search(r'^build ([^\n]*system_main\.c\.obj): (\S+) ([^\n|]*system/main\.c)[^\n]*\n((?: [^\n]*\n)*)', nj, re.M)
obj_rule, var_block = m.group(2), m.group(4)
args = dict(re.findall(r'^ (\w+) = ([^\n]*)', var_block, re.M))
cmd = f'cc -m64 {args.get("ARGS","")} -MD -MF lqemu-dll.d -MT lqemu-dll.obj -c {shlex.quote(extra)} -o {shlex.quote(os.path.join(build, "lqemu-dll.obj"))}'
compiled = subprocess.call(cmd, shell=True, cwd=build)
print('compila:', compiled)
if compiled:
    sys.exit(compiled)
# a ligacao do executavel
m = re.search(r'^build ' + re.escape(target) + r': (\S+) ([^\n|]*)(?:\|[^\n]*)?\n((?: [^\n]*\n)*)', nj, re.M)
inputs = m.group(2).split()
largs = dict(re.findall(r'^ (\w+) = ([^\n]*)', m.group(3), re.M))
rsp = os.path.join(build, 'lqemu.rsp')
open(rsp, 'w').write(' '.join(inputs + ['lqemu-dll.obj']))
cmd = f'cc -m64 -shared -Wl,-Map,lqemu.map -o {shlex.quote(out)} @lqemu.rsp {largs.get("LINK_ARGS","")}'
linked = subprocess.call(cmd, shell=True, cwd=build)
print('liga:', linked)
sys.exit(linked)
