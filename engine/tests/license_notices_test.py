"""Notice wording must preserve explicit versions, alternatives and exceptions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'integration/inproc'))
from license_notices import classify


class NoticeTest(unittest.TestCase):
    public_domain = '''/**
     * This file has no copyright assigned and is placed in the Public Domain.
     * This file is part of the mingw-w64 runtime package.
     * No warranty is given; refer to the file DISCLAIMER.PD within this package.
     */'''
    gcc_runtime = '''/* Copyright Owned fixture
       GCC is free software; you can redistribute it and/or modify
       it under the terms of the GNU General Public License as published by
       the Free Software Foundation; either version 3, or (at your option)
       any later version.
       Under Section 7 of GPL version 3, you are granted additional
       permissions described in the GCC Runtime Library Exception, version
       3.1, as published by the Free Software Foundation.
       See COPYING3 and COPYING.RUNTIME. */'''
    standard_grant = '''/*
     * This library is free software; you can redistribute it and/or
     * modify it under the terms of the GNU Lesser General Public
     * License as published by the Free Software Foundation; either
     * version 2.1 of the License, or (at your option) any later version.
     */'''

    def test_complete_standard_grant_ends_in_version(self):
        for name, text, expected in [
            ('lesser', self.standard_grant, 'LGPL-2.1-or-later'),
            ('library', self.standard_grant.replace('Lesser', 'Library').replace('2.1', '2'), 'LGPL-2.0-or-later'),
            ('gpl', self.standard_grant.replace('Lesser ', '').replace('2.1', '2'), 'GPL-2.0-or-later'),
            ('gpl3', self.standard_grant.replace('Lesser ', '').replace('2.1', '3'), 'GPL-3.0-or-later'),
            ('crlf', self.standard_grant.replace('\n', '\r\n'), 'LGPL-2.1-or-later')]:
            with self.subTest(name=name):
                result = classify(text)
                self.assertEqual(result['license'], expected)
                self.assertEqual(result['attention'], 'none')
                self.assertTrue(result['notices'])

    def test_incomplete_grant_does_not_borrow_later_from_other_paragraph(self):
        text = self.standard_grant.replace(', or (at your option) any later version.', ' only.')
        text += '\n/* Warranty details may change in any later version. */'
        self.assertEqual(classify(text)['attention'], 'review')
        self.assertNotIn('or-later', classify(text)['license'])
        self.assertEqual(classify(self.standard_grant.replace('GNU Lesser ', 'GNU '))['attention'], 'review')

    def test_standard_lgpl_grant_does_not_hide_second_gpl_two_only_grant(self):
        result = classify(self.standard_grant + '\nThis code is licensed under the GNU GPL v2.')
        self.assertEqual(result['attention'], 'review')
        self.assertEqual(result['license'], 'mixed-or-unresolved-text')

    def test_standard_grant_does_not_override_historical_contributions(self):
        result = classify(self.standard_grant + '\nContributions after 2012-01-13 follow different terms.')
        self.assertEqual(result['attention'], 'historical-gpl2')

    def test_complete_grant_does_not_replace_separate_permissive_notice(self):
        for notice in ('Permission is hereby granted, free of charge, to any person.',
                       'Redistribution and use in source and binary forms are permitted.'):
            with self.subTest(notice=notice):
                result = classify(self.standard_grant + '\n/* '+notice+' */')
                self.assertEqual(result['attention'], 'review')
                self.assertEqual(result['license'], 'mixed-GNU-permissive-notices')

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

    def test_explicit_mingw_declaration_retains_reference(self):
        for text in (self.public_domain,self.public_domain.replace('\n','\r\n')):
            result=classify(text+'\nint owned;')
            self.assertEqual(result['license'],'public-domain-declaration')
            self.assertEqual(result['referencedNotices'],['DISCLAIMER.PD'])
            self.assertEqual(result['attention'],'none')

    def test_public_domain_does_not_hide_other_grants(self):
        for extra in ('/* Copyright Another author */','/* SPDX-License-Identifier: GPL-2.0-only */',
            '/* This code is licensed under the GNU GPL v2. */'):
            self.assertEqual(classify(self.public_domain+'\n'+extra)['attention'],'review')

    def test_mingw_template_must_be_complete_and_leading(self):
        self.assertNotEqual(classify(self.public_domain.replace('No warranty is given;','Warranty;'))['license'],'public-domain-declaration')
        self.assertNotEqual(classify('int owned;\n'+self.public_domain)['license'],'public-domain-declaration')

    def test_gcc_additional_permission_is_not_dropped(self):
        result=classify(self.gcc_runtime)
        self.assertEqual(result['license'],'GPL-3.0-or-later WITH GCC-exception-3.1')
        self.assertEqual(result['attention'],'review-expression')
        self.assertEqual(result['referencedNotices'],['COPYING3','COPYING.RUNTIME'])

    def test_gcc_incomplete_or_different_exception_remains_review(self):
        for text in (self.gcc_runtime.replace('3.1,','3.2,'),self.gcc_runtime.replace('any later version.','only.'),
            self.gcc_runtime+'\n/* Copyright Another author */',
            self.gcc_runtime.replace('See COPYING3','This code is licensed under the GNU GPL v2. See COPYING3')):
            self.assertEqual(classify(text)['attention'],'review')

    def test_gcc_does_not_hide_spdx_or_historical_terms(self):
        self.assertEqual(classify(self.gcc_runtime+'\n/* SPDX-License-Identifier: GPL-2.0-only */')['attention'],'review')
        self.assertEqual(classify(self.gcc_runtime+'\n/* contributions after 2012-01-13 */')['attention'],'historical-gpl2')


if __name__=='__main__': unittest.main()
