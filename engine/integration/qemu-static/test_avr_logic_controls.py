"""Compile and reject semantic defects in the finite AVR byte-logic slice.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,os,shutil,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    source=ROOT/'engine/cpu/avr/prototype.c';test=ROOT/'engine/tests/avr_logic_test.c'
    inputs={str(f):sha(f) for f in (source,test,source.with_suffix('.h'),Path(__file__).resolve())};text=source.read_text(encoding='utf-8')
    variants={
        'and-as-or':('?(uint8_t)(a&b):','?(uint8_t)(a|b):'),
        'immediate-low-only':('logical_immediate?(uint8_t)r:s->r[r]','logical_immediate?(uint8_t)(r&15):s->r[r]'),
        'logic-lost-carry':('(s->sreg&0xe1)|','(s->sreg&0xe0)|'),
        'com-lost-carry':('(s->sreg&0xe0)|1|','(s->sreg&0xe0)|0|'),
        'swap-flags':('next.r[d]=(uint8_t)((s->r[d]<<4)|(s->r[d]>>4));','next.r[d]=(uint8_t)((s->r[d]<<4)|(s->r[d]>>4));next.sreg=0;'),
        'logic-two-cycles':('else if(word_math)cost=2;','else if(logical || unary_bits)cost=2;\n    else if(word_math)cost=2;'),
    }
    commands=[];tools={};artifacts={};mutations=[]
    def run(name,cmd,env,expected=0):
        with (out/(name+'.log')).open('wb') as f:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected));save(out/'commands.json',commands);assert r.returncode==expected,name
        if expected:assert 'line ' in (out/(name+'.log')).read_text(errors='replace')
    for compiler in ('gcc','msvc'):
        env=vc_environment() if compiler=='msvc' else dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=env['PATH']);assert cc;tools[cc]=sha(cc);d=out/compiler;d.mkdir()
        for kind in ['positive',*variants]:
            variant=source
            if kind!='positive':
                anchor,replacement=variants[kind];assert text.count(anchor)==1,kind
                variant=d/(kind+'.c');variant.write_text(text.replace(anchor,replacement),encoding='utf-8',newline='\n');mutations.append(dict(compiler=compiler,kind=kind,sha256=sha(variant)))
            exe=d/(kind+'.exe');inc=str(source.parent)
            cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/I'+inc,str(variant),str(test),'/Fe'+str(exe),'/Fo'+str(d)+'/'] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+inc,str(variant),str(test),'-o',str(exe)]
            run(compiler+'-'+kind+'-build',cmd,env);run(compiler+'-'+kind,[str(exe)],env,0 if kind=='positive' else 1);artifacts[str(exe)]=sha(exe)
    for f,h in {**inputs,**tools,**artifacts}.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,tools=tools,artifacts=artifacts,commands=commands,mutations=mutations,negativeControls=len(mutations)))
    print('AVR logic controls passed: '+str(out))
if __name__=='__main__':main()
