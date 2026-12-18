"""Link-map parsing must not count arbitrary linker prose as objects.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import importlib.util
import unittest

path = Path(__file__).resolve().parents[1] / "integration/inproc/library_inventory.py"
spec = importlib.util.spec_from_file_location("library_inventory", path)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class InventoryTest(unittest.TestCase):
    def test_gcc_depfile(self):
        self.assertEqual(module.depfile_inputs("C:/build/a.obj: \\\n C:/src/a.c dir\\ with\\ spaces/b.h hash\\#name.h cash$$.h\nunused.h:\n"),
                         ["C:/src/a.c", "dir with spaces/b.h", "hash#name.h", "cash$.h"])
        with self.assertRaises(ValueError):
            module.depfile_inputs("missing-separator")
        with self.assertRaises(ValueError):
            module.depfile_inputs("")
        self.assertEqual(module.depfile_inputs("a.obj: a.c\\\nb.h\n"), ["a.c", "b.h"])

    def test_only_linked_inputs(self):
        response = 'a.c.obj "dir with spaces/b.c.obj" libx.a resource.o'
        link_map = '''Archive member included to satisfy reference by file (symbol)
util/x.c.obj
       caller.c.obj (symbol)
Allocating common symbols
Discarded input sections
discarded.c.obj
'''
        self.assertEqual(module.object_names(response, link_map),
                         {'a.c.obj', 'dir with spaces/b.c.obj', 'resource.o', 'util/x.c.obj'})


if __name__ == "__main__":
    unittest.main()
