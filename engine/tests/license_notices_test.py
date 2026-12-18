"""Notice wording must preserve explicit versions, alternatives and exceptions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'integration/inproc'))
from license_notices import classify


class NoticeTest(unittest.TestCase):
    def test_explicit_version_three_alternative(self):
        text='''/* This program is free software; you can redistribute it and/or
         * modify it under the terms of the GNU General Public License as
         * published by the Free Software Foundation; either version 2 or
         * (at your option) version 3 of the License. */'''
        self.assertEqual(classify(text)['license'],'(GPL-2.0-only OR GPL-3.0-only)')
        self.assertEqual(classify(text)['attention'],'none')

    def test_version_two_only_and_later_are_distinct(self):
        for text,license in [('This code is licensed under the GNU GPL v2.','GPL-2.0-only'),
             ('This work is licensed under the terms of the GNU GPL, version 2.','GPL-2.0-only'),
             ('This work is licensed under the terms of the GNU GPL, version 2 or later.','GPL-2.0-or-later')]:
            with self.subTest(text=text): self.assertEqual(classify(text)['license'],license)

    def test_lesser_does_not_become_gpl_two_only(self):
        text='This work is licensed under the terms of the GNU LGPL, version 2.'
        self.assertEqual(classify(text)['license'],'LGPL-2.0-only')
        self.assertEqual(classify(text)['attention'],'none')

    def test_exception_is_preserved_for_review(self):
        for ident in ('GPL-2.0 WITH Linux-syscall-note','GPL-2.0-only WITH Linux-syscall-note'):
            result=classify('/* SPDX-License-Identifier: '+ident+' */')
            self.assertEqual(result['license'],ident)
            self.assertEqual(result['attention'],'review-expression')

    def test_spdx_and_historical_clause(self):
        self.assertEqual(classify('/* SPDX-License-Identifier: GPL-3.0-or-later */')['license'],'GPL-3.0-or-later')
        self.assertEqual(classify('/* SPDX-License-Identifier: GPL-v2-only */')['attention'],'gpl2-only')
        text='This code is licensed under the GNU GPL v2. Contributions after 2012-01-13 are licensed under version 2 or later.'
        self.assertEqual(classify(text)['attention'],'historical-gpl2')

    def test_missing_or_unclear_notice_does_not_approve_input(self):
        self.assertEqual(classify('int x;')['attention'],'inheritance-review')
        self.assertEqual(classify('/* Copyright Example */ int x;')['attention'],'review')


if __name__=='__main__': unittest.main()
