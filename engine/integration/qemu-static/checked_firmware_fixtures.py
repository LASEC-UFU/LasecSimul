"""Independent ELF32/ARM and raw-image fixtures for the cold loader.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json,struct
from pathlib import Path
def fixtures(dist,descriptor,stack_top=0x2001f000):
    dist.mkdir();cases=[]
    def u32(b,at,v):struct.pack_into('<I',b,at,v)
    raw=bytearray(512);u32(raw,0,stack_top);u32(raw,4,0x08000101);u32(raw,0x118,0x40000000)
    raw[0x100:0x10c]=bytes([1,0x20,5,0x49,8,0x60,0x4a,0x68,0x8a,0x60,0x30,0xbf])
    def elf(direct=False,empty=False):
        count=3 if empty else 2;b=bytearray(0x404)
        b[:16]=bytes([0x7f,69,76,70,1,1,1])+bytes(9)
        struct.pack_into('<HHIIIIIHHHHHH',b,16,2,40,1,0x08000101,52,0,0x05000000,52,32,count,0,0,0)
        struct.pack_into('<IIIIIIII',b,52,1,0x100,0x08000000,0x08000000,len(raw),len(raw),5,256)
        struct.pack_into('<IIIIIIII',b,84,1,0x400,0x20000000,0x20000000 if direct else 0x08000300,4,8,6,4)
        if empty:struct.pack_into('<IIIIIIII',b,116,1,0x404,0x20000100,0x20000100,0,0,6,4)
        b[0x100:0x300]=raw;b[0x400:0x404]=bytes.fromhex('deadbeef');return b
    base=elf()
    def add(name,data,valid=False,**fields):
        path=dist/name;path.write_bytes(data);cases.append(dict(file=str(path),valid=valid,**fields));return path
    raw_path=add('firmware.bin',raw,True)
    add('alias.bin',raw,True,format='bin',base=0)
    elf_path=add('firmware.elf',base,True,split=True)
    add('explicit.elf',base,True,format='elf',split=True)
    add('ram.elf',elf(direct=True),True,directRam=True)
    add('empty-load.elf',elf(empty=True),True,split=True)
    add('firmware.img',raw,True)
    unicode_descriptor=dist/'chip-\u00e1.lqchip';unicode_descriptor.write_bytes(Path(descriptor).read_bytes())
    unicode_raw=add('firmw\u00e1re-\u6d4b\u8bd5.bin',raw,True,descriptor=str(unicode_descriptor))
    mutations=[('machine',18,243,2),('type',16,3,2),('header-size',40,0,2),('ph-zero',44,0,2),
        ('ph-many',44,4097,2),('ph-overlap',28,0,4),('ph-size',42,64,2),('entry',24,0x20000001,4),
        ('filesz',52+16,513,4),('offset',52+4,0xfffffff0,4),('vma-overflow',52+8,0xfffffff0,4),
        ('lma-overflow',52+12,0xffffff00,4),('align',52+28,3,4),('flags',52+24,0x8000,4),
        ('dynamic',84,2,4),('tls',84,7,4),('alias-overlap',84+12,0,4)]
    for name,at,value,width in mutations:
        b=bytearray(base);struct.pack_into('<H' if width==2 else '<I',b,at,value);add(name+'.elf',b)
    for name,at,value in [('class',4,2),('endian',5,2),('version',6,2)]:
        b=bytearray(base);b[at]=value;add(name+'.elf',b)
    b=bytearray(base);u32(b,84+8,0x08000100);u32(b,84+20,4);u32(b,84+24,5);add('vma-overlap.elf',b)
    add('truncated.elf',base[:52]);add('wrong-magic.elf',raw)
    for name,at,value in [('stack',0,0x08000100),('alignment',0,0x20000003),('thumb',4,0x08000100),('unloaded',4,0x08000401)]:
        b=bytearray(raw);u32(b,at,value);add(name+'.bin',b)
    add('raw-to-ram.bin',raw,base=0x20000000);add('elf-with-base.elf',base,base=0)
    add('file-budget.bin',raw,fileLimit=16);add('memory-budget.bin',raw,memoryLimit=1024)
    bad=dist/'bad.lqchip';bad.write_bytes(b'not a descriptor');add('descriptor.bin',raw,descriptor=str(bad))
    writable=bytearray(Path(descriptor).read_bytes());off=stride=None
    for section in range(10):
        kind,step,start,count=struct.unpack_from('<IIII',writable,32+16*section)
        if kind==2:off,stride=start,step;break
    assert off is not None
    for i in range(count):
        at=off+i*stride;kind=struct.unpack_from('<I',writable,at+16)[0]
        if kind in (3,4):u32(writable,at+12,7)
    wd=dist/'writable-alias.lqchip';wd.write_bytes(writable);add('writable-alias.bin',raw,descriptor=str(wd))
    if stack_top!=0x2001f000:
        for label,sp,valid in (('top',0x20018000,True),('past-top',0x20018008,False),('f405-stack',0x2001f000,False),('ccm-stack',0x10001000,False)):
            b=bytearray(raw);u32(b,0,sp);add(label+'.bin',b,valid)
        add('past-flash.bin',raw,base=0x08080000)
    manifest=dist/'cases.json';manifest.write_text(json.dumps(dict(descriptor=str(descriptor),cases=cases),indent=2))
    return dict(manifest=manifest,raw=raw_path,elf=elf_path,unicodeRaw=unicode_raw,unicodeDescriptor=unicode_descriptor,
                valid=sum(c['valid'] for c in cases),refused=sum(not c['valid'] for c in cases))
