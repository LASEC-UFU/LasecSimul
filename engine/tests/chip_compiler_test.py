"""Descriptor rejection and reproducibility tests. SPDX-License-Identifier: GPL-3.0-or-later"""
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from compile_chip import compile_descriptor, DescriptorError, resolve_xml
from snapshot_stm32f405 import snapshot

BASE = '''<chip version="1" name="test">
<cpu model="test" architecture="test" reset-hz="1000000" irq-lines="16"/>
<clocks><clock name="SYS" reset-hz="1000000"/></clocks>
<memories><memory name="RAM" kind="ram" base="0x20000000" size="4096" access="rw"/></memories>
<peripherals><peripheral name="UART" ip="uart" version="v1" base="0x40000000" size="256" clock="SYS">
<irq name="rx" line="5"/><register name="SR" offset="0" width="32" reset="0" access="rw"/>
</peripheral></peripherals></chip>'''


class DescriptorTest(unittest.TestCase):
    def test_cpu_storage_v3(self):
        text = BASE[:BASE.index('<peripherals>')] + '</chip>'
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'cpu.xml'
            path.write_text(text, encoding='utf-8')
            _, rows = compile_descriptor(path, 3)
            self.assertEqual(rows['peripheral'], [])
            for version in (1, 2):
                with self.assertRaises(DescriptorError):
                    compile_descriptor(path, version)

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path = Path(self.tmp.name) / "test.xml"

    def compile(self, text):
        self.path.write_text(text, encoding="utf-8")
        return compile_descriptor(self.path)

    def rejects(self, text):
        with self.assertRaises(DescriptorError):
            self.compile(text)

    def test_reference_and_reproducible_bytes(self):
        path = ROOT / "chips/stm32f405.xml"
        image, rows = compile_descriptor(path)
        self.assertEqual(image, compile_descriptor(path)[0])
        self.assertEqual(image[:8], b"LQCHIP2\0")
        self.assertEqual(struct.unpack_from("<I", image, 8)[0], 2)
        self.assertEqual(struct.unpack_from("<I", image, 12)[0], len(image))
        self.assertEqual(len(rows["peripheral"]), 47)
        self.assertEqual(len(rows["dma"]), 92)
        self.assertEqual(len(rows["irq"]), 61)
        # All package pins survive compilation, including NRST and oscillator pads.
        self.assertEqual(sum(row[1] == 0xffffffff for row in rows["pin"]), 52)
        self.assertEqual(len(rows["pin"]), 215)  # 52 pads, 114 AF routes, 48 ADC routes, reset

    def test_snapshot_matches_existing_machine(self):
        qemu = ROOT.parent / "build/qemu/windows/src"
        if not qemu.is_dir():
            self.skipTest("prepared QEMU source not present")
        self.assertEqual(snapshot(qemu), (ROOT / "chips/stm32f405.xml").read_bytes())

    def test_cpu_priority_format3_and_old_layouts(self):
        text=BASE.replace('irq-lines="16"','irq-lines="16" priority-bits="4"')
        self.path.write_text(text,encoding='utf8')
        for version in (1,2,3):
            image,rows=compile_descriptor(self.path,version)
            self.assertEqual(image[:8],f'LQCHIP{version}\0'.encode())
            self.assertEqual(struct.unpack_from('<I',image,36)[0],20 if version==3 else 16)
            cpu=struct.unpack_from('<I',image,40)[0]
            if version==3:self.assertEqual(struct.unpack_from('<I',image,cpu+16)[0],4)
            self.assertEqual(rows['cpu'][0][4],4)
        for value in ('-1','9','wrong'):
            self.rejects(text.replace('priority-bits="4"',f'priority-bits="{value}"'))

    def test_unknown_and_missing_fields(self):
        self.rejects(BASE.replace('clock="SYS"', 'clock="SYS" typo="x"'))
        self.rejects(BASE.replace('reset-hz="1000000" irq-lines="16"', 'irq-lines="16"'))
        self.rejects(BASE.replace('<irq name="rx" line="5"/>', '<function code="evil"/>'))
        self.rejects(BASE.replace('</clocks>', '<clock name="SYS" reset-hz="1"/></clocks>'))

    def test_bad_ranges_and_registers(self):
        for old, new in [('line="5"', 'line="16"'), ('size="256"', 'size="0"'),
                         ('offset="0"', 'offset="1"'), ('offset="0"', 'offset="256"'),
                         ('width="32"', 'width="64"'), ('reset="0"', 'reset="0x100000000"'),
                         ('clock="SYS"', 'clock="TYPO"'), ('base="0x40000000"', 'base="0x20000000"'),
                         ('base="0x40000000"', 'base="0xfffffff0"')]:
            with self.subTest(new=new):
                self.rejects(BASE.replace(old, new))
        self.rejects(BASE.replace('</peripheral>', '<register name="other" offset="0" width="8" reset="0" access="r"/></peripheral>'))

    def test_clock_and_alias_cycles(self):
        self.rejects(BASE.replace('<clock name="SYS"', '<clock parent="SYS" name="SYS"'))
        self.rejects(BASE.replace('kind="ram"', 'kind="alias" alias-of="RAM"'))
        self.rejects(BASE.replace('kind="ram"', 'kind="ram" alias-of="RAM"'))

    def test_inheritance_override_remove_and_cycles(self):
        (self.path.parent / "base.xml").write_text(BASE, encoding="utf-8")
        child = '<chip version="1" name="child" extends="base.xml"><pins><pin name="P1"/></pins></chip>'
        self.assertEqual(len(self.compile(child)[1]["pin"]), 1)
        override = '<chip version="1" name="child" extends="base.xml"><memories><memory name="RAM" base="0x20000000" size="8192" access="rw" kind="ram"/></memories></chip>'
        self.assertEqual(self.compile(override)[1]["memory"][0][2], 8192)
        self.rejects(child.replace('extends="base.xml"', 'extends="test.xml"'))
        self.rejects(child.replace('extends="base.xml"', 'extends="../outside.xml"'))
        self.rejects(child.replace('<pins><pin name="P1"/></pins>', '<memories><memory name="MISSING" remove="true"/></memories>'))
        # Removing an inherited owner leaves references invalid, never silently dangling.
        self.rejects(child.replace('<pins><pin name="P1"/></pins>', '<clocks><clock name="SYS" remove="true"/></clocks>'))

    def test_dtd_and_entities(self):
        self.rejects('<!DOCTYPE chip [<!ENTITY x "test">]>' + BASE)

    def test_register_side_effects_and_format1_rejection(self):
        text = BASE.replace('reset="0" access="rw"/>', 'reset="0" access="rw" write-mask="15" w1c="3" w1s="12" read-clear="128"/>')
        image, rows = self.compile(text)
        self.assertEqual(rows['register'][0][7:], (3, 12, 128))
        self.assertEqual(image[:8], b'LQCHIP2\0')
        with self.assertRaises(DescriptorError):
            compile_descriptor(self.path, 1)
        self.rejects(text.replace('w1s="12"', 'w1s="3"'))
        self.rejects(text.replace('write-mask="15"', 'write-mask="1"'))
        self.rejects(text.replace('access="rw" write-mask', 'access="r" write-mask'))
        self.rejects(text.replace('access="rw" write-mask', 'access="w" write-mask').replace('w1c="3" w1s="12"', 'w1c="0" w1s="0"'))
        self.rejects(text.replace('width="32"', 'width="8"').replace('read-clear="128"', 'read-clear="256"'))
        self.path.write_text(BASE, encoding='utf-8')
        old, _ = compile_descriptor(self.path, 1)
        self.assertEqual(old[:8], b'LQCHIP1\0')

    def test_valid_register_pin_and_dma(self):
        text = BASE.replace('<irq name="rx" line="5"/>', '<irq name="rx" line="5"/><dma request="rx" controller="UART" stream="1" channel="2"/>')
        text = text.replace('</chip>', '<pins><pin name="PA0"><route peripheral="UART" signal="rx" af="7"/></pin></pins></chip>')
        _, rows = self.compile(text)
        self.assertEqual(len(rows["register"]), 1)
        self.assertEqual(len(rows["pin"]), 2)
        self.assertEqual(len(rows["dma"]), 1)
        self.rejects(text.replace('peripheral="UART"', 'peripheral="NONE"'))


if __name__ == "__main__":
    unittest.main()
